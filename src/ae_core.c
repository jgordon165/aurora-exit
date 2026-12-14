#include "ae_core.h"

// No libc: the plugin links libxsdk_plugin.a alone (xsdk docs/GUIDE.md, "Plugins"), so the few string calls are here.

static char lower(char c)
{
	return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

static char fold(char c)
{
	return c == '/' ? '\\' : lower(c);
}

static size_t length_of(const char *text)
{
	size_t n = 0;
	while (text[n])
		n++;
	return n;
}

// Copies text into out, 0, or -1 if it doesn't fit with its terminator.
static int copy(char *out, size_t out_size, const char *text, size_t length)
{
	if (length + 1 > out_size)
		return -1;
	for (size_t i = 0; i < length; i++)
		out[i] = text[i];
	out[length] = '\0';
	return 0;
}

// How many characters of text match prefix, ignoring case; prefix's length if it all matches, else 0.
static size_t starts_with(const char *text, const char *prefix)
{
	size_t i = 0;
	for (; prefix[i]; i++)
		if (fold(text[i]) != fold(prefix[i]))
			return 0;
	return i;
}

int ae_same_path(const char *a, const char *b)
{
	if (!a || !b)
		return 0;
	size_t i = 0;
	for (; a[i] && b[i]; i++)
		if (fold(a[i]) != fold(b[i]))
			return 0;
	return a[i] == b[i];
}

// launch.ini's drives (DashLaunch's names) and the devices they stand for.
static const struct {
	const char *drive;
	const char *device;
} drives[] = {
	{ "usb:", "\\Device\\Mass0" },
	{ "usb0:", "\\Device\\Mass0" },
	{ "usb1:", "\\Device\\Mass1" },
	{ "usb2:", "\\Device\\Mass2" },
	{ "hdd:", "\\Device\\Harddisk0\\Partition1" },
};

int ae_resolve_path(const char *path, char *out, size_t out_size)
{
	if (!path)
		return -1;
	const char *device = NULL;
	const char *rest = NULL;
	if (starts_with(path, "\\device\\")) {
		device = "";
		rest = path;
	} else {
		for (size_t i = 0; i < sizeof drives / sizeof drives[0]; i++) {
			const size_t n = starts_with(path, drives[i].drive);
			if (n) {
				device = drives[i].device;
				rest = path + n;
				break;
			}
		}
	}
	if (!device || (rest[0] != '\\' && rest[0] != '/') || !rest[1])
		return -1;
	const size_t device_length = length_of(device);
	const size_t rest_length = length_of(rest);
	if (device_length + rest_length + 1 > out_size)
		return -1;
	(void)copy(out, out_size, device, device_length);
	for (size_t i = 0; i <= rest_length; i++)
		out[device_length + i] = rest[i] == '/' ? '\\' : rest[i];
	return 0;
}

int ae_split_path(const char *path, char *folder, size_t folder_size, const char **file_name)
{
	size_t last = 0;
	int found = 0;
	for (size_t i = 0; path[i]; i++)
		if (path[i] == '\\') {
			last = i;
			found = 1;
		}
	if (!found || last == 0 || !path[last + 1])
		return -1;
	if (copy(folder, folder_size, path, last))
		return -1;
	*file_name = path + last + 1;
	return 0;
}

int ae_is_dashboard(const char *path)
{
	if (!path || !path[0])
		return 1;
	const char *name = path;
	for (const char *p = path; *p; p++)
		if (*p == '\\' || *p == '/' || *p == ':')
			name = p + 1;
	return ae_same_path(name, "dash.xex");
}

AeDecision ae_decide(const AeConfig *config, const char *running, const char *requested, int target_exists)
{
	if (!config->enabled || !target_exists)
		return AE_PASS;
	if (config->aurora_can_exit && ae_same_path(running, config->target))
		return AE_PASS;
	// XamLoaderTerminateTitle: the title ends with nothing to launch, which is the dashboard.
	if (!requested)
		return AE_REDIRECT;
	if (ae_same_path(requested, config->target))
		return AE_PASS;
	return ae_is_dashboard(requested) ? AE_REDIRECT : AE_PASS;
}

void ae_config_defaults(AeConfig *config)
{
	(void)copy(config->target, sizeof config->target, "\\Device\\Mass0\\BadUpdatePayload\\default.xex",
		length_of("\\Device\\Mass0\\BadUpdatePayload\\default.xex"));
	config->enabled = 1;
	config->dry_run = 0;
	config->aurora_can_exit = 1;
}

static int is_space(char c)
{
	return c == ' ' || c == '\t' || c == '\r';
}

// A yes or no, into *value; 0, or -1 for anything else.
static int parse_bool(const char *text, int *value)
{
	static const char *const yes[] = { "yes", "true", "on", "1" };
	static const char *const no[] = { "no", "false", "off", "0" };
	for (size_t i = 0; i < 4; i++) {
		if (ae_same_path(text, yes[i])) {
			*value = 1;
			return 0;
		}
		if (ae_same_path(text, no[i])) {
			*value = 0;
			return 0;
		}
	}
	return -1;
}

// One line, without its newline, in a buffer of its own: 0, or -1 if it can't be taken.
static int parse_line(AeConfig *config, char *line)
{
	while (is_space(*line))
		line++;
	if (!*line || *line == ';' || *line == '#')
		return 0;
	char *equals = line;
	while (*equals && *equals != '=')
		equals++;
	if (!*equals)
		return -1;
	char *key_end = equals;
	while (key_end > line && is_space(key_end[-1]))
		key_end--;
	*key_end = '\0';
	char *value = equals + 1;
	while (is_space(*value))
		value++;
	size_t value_length = length_of(value);
	while (value_length && is_space(value[value_length - 1]))
		value_length--;
	value[value_length] = '\0';
	// A value may be quoted, as some launch.ini editors write paths.
	if (value_length >= 2 && value[0] == '"' && value[value_length - 1] == '"') {
		value[value_length - 1] = '\0';
		value++;
	}

	if (ae_same_path(line, "target")) {
		char resolved[AE_PATH_MAX];
		if (ae_resolve_path(value, resolved, sizeof resolved))
			return -1;
		return copy(config->target, sizeof config->target, resolved, length_of(resolved));
	}
	if (ae_same_path(line, "enabled"))
		return parse_bool(value, &config->enabled);
	if (ae_same_path(line, "dry_run"))
		return parse_bool(value, &config->dry_run);
	if (ae_same_path(line, "aurora_can_exit"))
		return parse_bool(value, &config->aurora_can_exit);
	return -1;
}

int ae_config_parse(AeConfig *config, const char *text, size_t length)
{
	char line[AE_PATH_MAX + 64];
	int number = 0;
	size_t start = 0;
	while (start < length) {
		size_t end = start;
		while (end < length && text[end] != '\n')
			end++;
		number++;
		if (end - start >= sizeof line)
			return number;
		for (size_t i = start; i < end; i++)
			line[i - start] = text[i];
		line[end - start] = '\0';
		if (parse_line(config, line))
			return number;
		start = end + 1;
	}
	return 0;
}
