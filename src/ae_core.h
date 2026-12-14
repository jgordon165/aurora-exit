#ifndef AE_CORE_H
#define AE_CORE_H

// The plugin's decisions, with no console calls in them: path rules, the config file and when to redirect an exit.
// The plugin (aurora_exit.c) and the host tests (tests/test_ae.c) both compile this file.

#include <stddef.h>
#include <stdint.h>

enum {
	// A device path with its terminator, such as \Device\Mass0\BadUpdatePayload\Aurora.xex.
	AE_PATH_MAX = 260,
};

typedef struct {
	// Aurora's .xex as a device path (ae_resolve_path's output).
	char target[AE_PATH_MAX];
	// Off: the plugin loads and logs, and every exit goes where it would have gone.
	int enabled;
	// On: the plugin logs what it would patch and patches nothing. Use it for the first boot.
	int dry_run;
	// On: Aurora's own exits (its "launch dashboard" item, say) still reach the official dashboard, which is the way
	// out to System Settings. Off: nothing leaves Aurora but a launch or a power-off.
	int aurora_can_exit;
} AeConfig;

// Aurora as Aurora.xex in BadUpdatePayload on the first USB stick, where it goes once XeUnshackle takes default.xex
// (README.md, "Setting up the stick"); enabled, not a dry run, Aurora allowed to exit.
void ae_config_defaults(AeConfig *config);

// Reads aurora_exit.ini's text: "key = value" lines, ';' or '#' comments. Returns 0, or the number of the first line
// it couldn't take (an unknown key, a bad value, a path that doesn't resolve); config keeps what came before it.
int ae_config_parse(AeConfig *config, const char *text, size_t length);

// A path as launch.ini writes them ("Usb:\Aurora\Aurora.xex", "Hdd:\...", "Usb1:\...") or a device path
// ("\Device\Mass0\..."), to a device path with '\' separators. Returns 0, or -1 for an unknown drive, a relative path
// or one too long.
int ae_resolve_path(const char *path, char *out, size_t out_size);

// A device path's folder, into folder, and where its file name starts. Returns 0, or -1 without a folder.
int ae_split_path(const char *path, char *folder, size_t folder_size, const char **file_name);

// Whether a launch of path goes to the dashboard: no path, an empty one, or one whose file is dash.xex.
int ae_is_dashboard(const char *path);

// The same path, ignoring case and '/' against '\'.
int ae_same_path(const char *a, const char *b);

typedef enum {
	AE_PASS,
	AE_REDIRECT,
} AeDecision;

// What to do with an exit. running is the title that's ending (ExLoadedImageName); requested is the path it launches,
// NULL for XamLoaderTerminateTitle; target_exists whether Aurora's .xex is there now (a stick pulled out means pass,
// not a launch of nothing).
AeDecision ae_decide(const AeConfig *config, const char *running, const char *requested, int target_exists);

#endif
