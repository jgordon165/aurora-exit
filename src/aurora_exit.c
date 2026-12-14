// Aurora Exit: a DashLaunch plugin that sends every title that exits to the dashboard back to Aurora instead.
//
// A title leaves in one of two ways, both xam exports: XamLoaderLaunchTitle(path, flags), where a missing path or
// dash.xex means the dashboard, and XamLoaderTerminateTitle(), which always means the dashboard. The plugin patches a
// jump to its own hook over the start of each (ae_patch.h); the hook asks ae_decide (ae_core.h) and either launches
// Aurora through the original function or lets the call through untouched.
//
// What it can't catch: a title that hangs or crashes never calls either, and xam may reach the dashboard by another
// route for the Guide's "Xbox Home" (the log shows every call it sees; README.md, "Checking it on the console").

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ae_core.h"
#include "ae_patch.h"
#include "xsdk/kernel.h"
#include "xsdk/plugin.h"

enum {
	// xam's ordinals (xsdk imports/imports.txt).
	ORDINAL_XAM_LOADER_LAUNCH_TITLE = 0x1A4,
	ORDINAL_XAM_LOADER_TERMINATE_TITLE = 0x1A9,
	CONFIG_BYTES_MAX = 4096,
	// USB sticks enumerate a few seconds into boot, so the config is looked for this many times, this far apart.
	CONFIG_TRIES = 20,
	CONFIG_RETRY_MS = 500,
	CACHE_LINE_BYTES = 128,
	IDLE_MS = 10000,
};

static const char CONFIG_NAME[] = "aurora_exit.ini";
static const char LOG_NAME[] = "aurora_exit.log";
// Where the config is looked for, in this order; the log goes beside the one found, else on the first.
static const char *const roots[] = {
	"\\Device\\Mass0",
	"\\Device\\Mass1",
	"\\Device\\Mass2",
	"\\Device\\Harddisk0\\Partition1",
};
// XAM takes a drive, not a device path (xsdk docs/GUIDE.md, "Launching"), so Aurora's folder gets one of its own.
static const char LINK_NAME[] = "\\??\\AuroraExit:";
static const char LINK_DRIVE[] = "AuroraExit:\\";

typedef void (*LaunchTitle)(const char *path, uint32_t flags);
typedef void (*TerminateTitle)(void);

// The trampolines run as code, so they live in .text (src/xsdk_plugin.ld gathers .text.*). Writing them needs the
// memory protection that XeUnshackle's and FreeMyXe's hypervisor patches turn off, as DashLaunch's own hooks do.
// Declared in assembly so the section is code ("ax"), which a C array can't be; AE_TRAMPOLINE_WORDS * 4 bytes each.
__asm__(".section .text.aurora_exit_trampolines, \"ax\", @progbits\n"
		"\t.balign 128\n"
		"launch_trampoline:\n\t.space 80\n"
		"\t.balign 128\n"
		"terminate_trampoline:\n\t.space 80\n"
		"\t.previous\n");
extern uint32_t launch_trampoline[AE_TRAMPOLINE_WORDS];
extern uint32_t terminate_trampoline[AE_TRAMPOLINE_WORDS];
_Static_assert(AE_TRAMPOLINE_WORDS * 4 == 80, "the .space above");

static AeConfig config;
static char log_path[AE_PATH_MAX];
static char target_folder[AE_PATH_MAX];
// "AuroraExit:\" and Aurora's file name: what the hooks launch.
static char target_launch[AE_PATH_MAX];

static size_t text_length(const char *text)
{
	size_t n = 0;
	while (text[n])
		n++;
	return n;
}

// a, then b, into out; false if it doesn't fit.
static bool join(char *out, size_t out_size, const char *a, const char *b)
{
	const size_t la = text_length(a);
	const size_t lb = text_length(b);
	if (la + lb + 1 > out_size)
		return false;
	for (size_t i = 0; i < la; i++)
		out[i] = a[i];
	for (size_t i = 0; i <= lb; i++)
		out[la + i] = b[i];
	return true;
}

static ANSI_STRING ansi(const char *text)
{
	const uint16_t n = (uint16_t)text_length(text);
	return (ANSI_STRING){ .length = n, .maximum_length = (uint16_t)(n + 1), .pointer = text };
}

static void sleep_ms(uint32_t ms)
{
	// Negative: relative, in 100 ns units.
	const int64_t interval = -(int64_t)ms * 10000;
	(void)KeDelayExecutionThread(0, 0, &interval);
}

static bool file_exists(const char *path)
{
	const ANSI_STRING name = ansi(path);
	const OBJECT_ATTRIBUTES attributes = { .name = &name };
	FILE_NETWORK_OPEN_INFORMATION information;
	return NT_SUCCESS(NtQueryFullAttributesFile(&attributes, &information));
}

// The file's first bytes, up to size - 1, terminated; the count, or -1 if it can't be read.
static int32_t read_file(const char *path, char *buffer, uint32_t size)
{
	const ANSI_STRING name = ansi(path);
	const OBJECT_ATTRIBUTES attributes = { .name = &name };
	IO_STATUS_BLOCK io_status;
	HANDLE file;
	NTSTATUS status = NtCreateFile(&file, GENERIC_READ | SYNCHRONIZE, &attributes, &io_status, NULL,
		FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ, FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE);
	if (!NT_SUCCESS(status))
		return -1;
	const uint64_t offset = 0;
	status = NtReadFile(file, 0, NULL, NULL, &io_status, buffer, size - 1, &offset);
	(void)NtClose(file);
	if (!NT_SUCCESS(status))
		return -1;
	const uint32_t count = io_status.information < size - 1 ? io_status.information : size - 1;
	buffer[count] = '\0';
	return (int32_t)count;
}

// Points AuroraExit: at Aurora's folder, in place of a link left from before; again at every redirect, in case a
// title took the name.
static bool link_target_folder(void)
{
	const ANSI_STRING link = ansi(LINK_NAME);
	const ANSI_STRING folder = ansi(target_folder);
	(void)ObDeleteSymbolicLink(&link);
	const NTSTATUS status = ObCreateSymbolicLink(&link, &folder);
	if (!NT_SUCCESS(status)) {
		xsdk_plugin_log("link: ObCreateSymbolicLink(%s, %s) failed: 0x%08X", LINK_NAME, target_folder,
			(unsigned)status);
		return false;
	}
	return true;
}

static const char *running_image(void)
{
	return ExLoadedImageName ? ExLoadedImageName : "";
}

static bool should_redirect(const char *requested)
{
	const AeDecision decision = ae_decide(&config, running_image(), requested, file_exists(config.target));
	xsdk_plugin_log("%s: from %s, %s -> %s", requested ? "launch" : "terminate", running_image(),
		requested ? (requested[0] ? requested : "(empty: dashboard)") : "(dashboard)",
		decision == AE_REDIRECT ? "Aurora" : "unchanged");
	return decision == AE_REDIRECT && link_target_folder();
}

static void hook_launch_title(const char *path, uint32_t flags)
{
	const LaunchTitle original = (LaunchTitle)(uintptr_t)launch_trampoline;
	if (should_redirect(path ? path : ""))
		original(target_launch, 0);
	else
		original(path, flags);
}

static void hook_terminate_title(void)
{
	if (should_redirect(NULL))
		((LaunchTitle)(uintptr_t)launch_trampoline)(target_launch, 0);
	else
		((TerminateTitle)(uintptr_t)terminate_trampoline)();
}

// Makes words just written at address visible to instruction fetch, every 128-byte line they touch.
static void flush_code(volatile uint32_t *address, size_t words)
{
	const uintptr_t start = (uintptr_t)address & ~(uintptr_t)(CACHE_LINE_BYTES - 1);
	const uintptr_t end = (uintptr_t)(address + words);
	for (uintptr_t line = start; line < end; line += CACHE_LINE_BYTES)
		__asm__ volatile("dcbst 0, %0" : : "r"(line) : "memory");
	__asm__ volatile("sync" : : : "memory");
	for (uintptr_t line = start; line < end; line += CACHE_LINE_BYTES)
		__asm__ volatile("icbi 0, %0" : : "r"(line) : "memory");
	__asm__ volatile("sync\n\tisync" : : : "memory");
}

static bool write_code(volatile uint32_t *address, const uint32_t *words, size_t count)
{
	// The first word last: until it changes, a caller still runs the original from its first word.
	for (size_t i = count; i-- > 0;)
		address[i] = words[i];
	flush_code(address, count);
	for (size_t i = 0; i < count; i++)
		if (address[i] != words[i])
			return false;
	return true;
}

static void log_words(const char *what, uint32_t address, const uint32_t *words, size_t count)
{
	for (size_t i = 0; i < count; i += 4) {
		uint32_t w[4] = { 0, 0, 0, 0 };
		for (size_t j = 0; j < 4 && i + j < count; j++)
			w[j] = words[i + j];
		xsdk_plugin_log("  %s %08X: %08X %08X %08X %08X", what, (unsigned)(address + i * 4), (unsigned)w[0],
			(unsigned)w[1], (unsigned)w[2], (unsigned)w[3]);
	}
}

static const char *patch_error(int error)
{
	switch (error) {
	case AE_PATCH_CONDITIONAL_BRANCH:
		return "a relative conditional branch in its first words";
	case AE_PATCH_USES_CTR:
		return "its first words set CTR";
	case AE_PATCH_NO_SCRATCH:
		return "no free register for the jump back";
	default:
		return "the trampoline doesn't fit";
	}
}

// Builds the trampoline for the function at target and, unless this is a dry run, patches target to jump to hook.
static bool hook_function(const char *name, uint32_t target, uint32_t *trampoline, void (*hook)(void))
{
	volatile uint32_t *const code = (volatile uint32_t *)(uintptr_t)target;
	uint32_t saved[AE_PATCH_WORDS];
	for (size_t i = 0; i < AE_PATCH_WORDS; i++)
		saved[i] = code[i];
	xsdk_plugin_log("%s at %08X, page protection 0x%08X", name, (unsigned)target,
		(unsigned)MmQueryAddressProtect(target & ~0xFFFu));
	log_words("original", target, saved, AE_PATCH_WORDS);

	uint32_t built[AE_TRAMPOLINE_WORDS];
	unsigned scratch = 0;
	const int words = ae_build_trampoline(built, AE_TRAMPOLINE_WORDS, saved, target, &scratch);
	if (words < 0) {
		xsdk_plugin_log("%s: can't hook it: %s", name, patch_error(words));
		return false;
	}
	uint32_t patch[AE_PATCH_WORDS];
	ae_patch_entry(patch, (uint32_t)(uintptr_t)hook);
	log_words("trampoline", (uint32_t)(uintptr_t)trampoline, built, (size_t)words);
	log_words("patch", target, patch, AE_PATCH_WORDS);
	xsdk_plugin_log("  jumps back through r%u", scratch);
	if (config.dry_run)
		return true;

	if (!write_code(trampoline, built, (size_t)words)) {
		xsdk_plugin_log("%s: the trampoline didn't take; is memory protection on?", name);
		return false;
	}
	if (!write_code(code, patch, AE_PATCH_WORDS)) {
		xsdk_plugin_log("%s: the patch didn't take; is memory protection on?", name);
		return false;
	}
	xsdk_plugin_log("%s: hooked", name);
	return true;
}

static uint32_t xam_export(HANDLE xam, uint32_t ordinal)
{
	void *address = NULL;
	if (!NT_SUCCESS(XexGetProcedureAddress(xam, ordinal, &address)))
		return 0;
	return (uint32_t)(uintptr_t)address;
}

// Finds the config on the first root that has one, waiting for the sticks to come up. Sets the log beside it.
static void load_config(void)
{
	ae_config_defaults(&config);
	static char text[CONFIG_BYTES_MAX];
	char path[AE_PATH_MAX];
	for (int attempt = 0; attempt < CONFIG_TRIES; attempt++) {
		for (size_t r = 0; r < sizeof roots / sizeof roots[0]; r++) {
			if (!join(path, sizeof path, roots[r], "\\") || !join(path, sizeof path, path, CONFIG_NAME))
				continue;
			const int32_t length = read_file(path, text, sizeof text);
			if (length < 0)
				continue;
			(void)join(log_path, sizeof log_path, roots[r], "\\");
			(void)join(log_path, sizeof log_path, log_path, LOG_NAME);
			xsdk_plugin_log_open(log_path);
			xsdk_plugin_log("---- Aurora Exit: config %s", path);
			const int bad_line = ae_config_parse(&config, text, (size_t)length);
			if (bad_line) {
				xsdk_plugin_log("config: line %d isn't a setting I know or has a bad value; plugin off", bad_line);
				config.enabled = 0;
			}
			return;
		}
		sleep_ms(CONFIG_RETRY_MS);
	}
	(void)join(log_path, sizeof log_path, roots[0], "\\");
	(void)join(log_path, sizeof log_path, log_path, LOG_NAME);
	xsdk_plugin_log_open(log_path);
	xsdk_plugin_log("---- Aurora Exit: no %s found; defaults", CONFIG_NAME);
}

// Everything but the idling: returns when the plugin is off, a dry run is done, or the hooks are in.
static void start(void)
{
	load_config();
	xsdk_plugin_log("target %s, enabled %d, dry_run %d, aurora_can_exit %d; running %s", config.target,
		config.enabled, config.dry_run, config.aurora_can_exit, running_image());

	const char *file_name = NULL;
	if (ae_split_path(config.target, target_folder, sizeof target_folder, &file_name) ||
		!join(target_launch, sizeof target_launch, LINK_DRIVE, file_name)) {
		xsdk_plugin_log("target %s has no folder; plugin off", config.target);
		return;
	}
	if (!file_exists(config.target))
		xsdk_plugin_log("warning: %s isn't there now; exits pass through until it is", config.target);

	HANDLE xam = 0;
	if (!NT_SUCCESS(XexGetModuleHandle("xam.xex", &xam))) {
		xsdk_plugin_log("xam.xex isn't loaded; plugin off");
		return;
	}
	const uint32_t launch = xam_export(xam, ORDINAL_XAM_LOADER_LAUNCH_TITLE);
	const uint32_t terminate = xam_export(xam, ORDINAL_XAM_LOADER_TERMINATE_TITLE);
	if (!launch || !terminate) {
		xsdk_plugin_log("xam's loader exports not found (%08X, %08X); plugin off", (unsigned)launch,
			(unsigned)terminate);
		return;
	}

	// Launch first: the terminate hook redirects through the launch trampoline.
	if (!hook_function("XamLoaderLaunchTitle", launch, launch_trampoline, (void (*)(void))hook_launch_title))
		return;
	if (!hook_function("XamLoaderTerminateTitle", terminate, terminate_trampoline, hook_terminate_title))
		xsdk_plugin_log("XamLoaderTerminateTitle unhooked: titles that end that way still reach the dashboard");
	if (config.dry_run) {
		xsdk_plugin_log("dry run: nothing patched; set dry_run = no once this log looks right");
		return;
	}
	(void)link_target_folder();
	xsdk_plugin_log("ready");
}

void plugin_main(HANDLE module)
{
	(void)module;
	start();
	// Never return, whatever start did. With hooks in, returning would unload the code xam's patched entries jump
	// into; without them, a plugin unloading itself while DashLaunch hands over to the next title is the likeliest
	// cause of the black screen seen after the first dry run, so the plugin stays loaded and idle either way.
	for (;;)
		sleep_ms(IDLE_MS);
}
