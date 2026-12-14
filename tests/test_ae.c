// Host tests for the plugin's decisions and its PowerPC words, run on the PC and on big-endian PowerPC under qemu
// (.github/workflows/xbox360.yml). Nothing here touches a console.

#include <stdio.h>
#include <string.h>

#include "../src/ae_core.h"
#include "../src/ae_patch.h"

static int failures;

#define CHECK(condition)                                                     \
	do {                                                                     \
		if (!(condition)) {                                                  \
			printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);       \
			failures++;                                                      \
		}                                                                    \
	} while (0)

static const char AURORA[] = "\\Device\\Mass0\\BadUpdatePayload\\Aurora.xex";

static void test_resolve(void)
{
	char out[AE_PATH_MAX];
	CHECK(ae_resolve_path("Usb:\\Aurora\\Aurora.xex", out, sizeof out) == 0);
	CHECK(strcmp(out, "\\Device\\Mass0\\Aurora\\Aurora.xex") == 0);
	CHECK(ae_resolve_path("usb1:/Apps/Aurora/Aurora.xex", out, sizeof out) == 0);
	CHECK(strcmp(out, "\\Device\\Mass1\\Apps\\Aurora\\Aurora.xex") == 0);
	CHECK(ae_resolve_path("HDD:\\Aurora\\Aurora.xex", out, sizeof out) == 0);
	CHECK(strcmp(out, "\\Device\\Harddisk0\\Partition1\\Aurora\\Aurora.xex") == 0);
	CHECK(ae_resolve_path(AURORA, out, sizeof out) == 0);
	CHECK(strcmp(out, AURORA) == 0);
	CHECK(ae_resolve_path("Game:\\default.xex", out, sizeof out) == -1);
	CHECK(ae_resolve_path("Usb:Aurora.xex", out, sizeof out) == -1);
	CHECK(ae_resolve_path("Usb:\\", out, sizeof out) == -1);
	CHECK(ae_resolve_path("Usb:\\Aurora\\Aurora.xex", out, 10) == -1);
}

static void test_split(void)
{
	char folder[AE_PATH_MAX];
	const char *name = NULL;
	CHECK(ae_split_path(AURORA, folder, sizeof folder, &name) == 0);
	CHECK(strcmp(folder, "\\Device\\Mass0\\BadUpdatePayload") == 0);
	CHECK(strcmp(name, "Aurora.xex") == 0);
	CHECK(ae_split_path("default.xex", folder, sizeof folder, &name) == -1);
	CHECK(ae_split_path("\\Device\\Mass0\\", folder, sizeof folder, &name) == -1);
}

static void test_dashboard(void)
{
	CHECK(ae_is_dashboard(NULL));
	CHECK(ae_is_dashboard(""));
	CHECK(ae_is_dashboard("\\SystemRoot\\dash.xex"));
	CHECK(ae_is_dashboard("\\Device\\Flash\\DASH.XEX"));
	CHECK(ae_is_dashboard("sfc:dash.xex"));
	CHECK(!ae_is_dashboard("game:\\default.xex"));
	CHECK(!ae_is_dashboard("\\Device\\Mass0\\games\\dash.xex.bak"));
}

static void test_config(void)
{
	AeConfig config;
	ae_config_defaults(&config);
	CHECK(strcmp(config.target, AURORA) == 0);
	CHECK(config.enabled && !config.dry_run && config.aurora_can_exit);

	static const char good[] = "; comment\r\n# another\n\n  target = \"Usb:\\Aurora\\Aurora.xex\"  \r\n"
							   "dry_run=yes\nAurora_Can_Exit = off\nenabled = 1";
	CHECK(ae_config_parse(&config, good, sizeof good - 1) == 0);
	CHECK(strcmp(config.target, "\\Device\\Mass0\\Aurora\\Aurora.xex") == 0);
	CHECK(config.dry_run && !config.aurora_can_exit && config.enabled);

	ae_config_defaults(&config);
	static const char unknown[] = "enabled = yes\ncolour = blue\n";
	CHECK(ae_config_parse(&config, unknown, sizeof unknown - 1) == 2);
	static const char bad_bool[] = "dry_run = maybe";
	CHECK(ae_config_parse(&config, bad_bool, sizeof bad_bool - 1) == 1);
	static const char bad_path[] = "target = Game:\\x.xex";
	CHECK(ae_config_parse(&config, bad_path, sizeof bad_path - 1) == 1);
	CHECK(strcmp(config.target, AURORA) == 0);
}

static void test_decide(void)
{
	AeConfig config;
	ae_config_defaults(&config);
	const char *game = "\\Device\\Mass0\\Games\\Daytona\\default.xex";
	// A game quitting to the dashboard either way goes to Aurora.
	CHECK(ae_decide(&config, game, NULL, 1) == AE_REDIRECT);
	CHECK(ae_decide(&config, game, "", 1) == AE_REDIRECT);
	CHECK(ae_decide(&config, game, "\\SystemRoot\\dash.xex", 1) == AE_REDIRECT);
	// A game launching another title, or Aurora, is left alone.
	CHECK(ae_decide(&config, game, "game:\\disc2.xex", 1) == AE_PASS);
	CHECK(ae_decide(&config, game, "AuroraExit:\\default.xex", 1) == AE_PASS);
	CHECK(ae_decide(&config, game, AURORA, 1) == AE_PASS);
	// XeUnshackle, now the payload's default.xex, exiting goes to Aurora too.
	CHECK(ae_decide(&config, "\\Device\\Mass0\\BadUpdatePayload\\default.xex", NULL, 1) == AE_REDIRECT);
	// Aurora itself may exit to the official dashboard, unless told not to.
	CHECK(ae_decide(&config, "\\device\\mass0\\badupdatepayload\\AURORA.XEX", NULL, 1) == AE_PASS);
	config.aurora_can_exit = 0;
	CHECK(ae_decide(&config, AURORA, NULL, 1) == AE_REDIRECT);
	// Aurora gone (the stick pulled), or the plugin off: everything passes.
	CHECK(ae_decide(&config, game, NULL, 0) == AE_PASS);
	config.enabled = 0;
	CHECK(ae_decide(&config, game, NULL, 1) == AE_PASS);
}

static void test_patch_entry(void)
{
	uint32_t out[AE_PATCH_WORDS];
	ae_patch_entry(out, 0x91501234);
	CHECK(out[0] == 0x3D609150); // lis r11, 0x9150
	CHECK(out[1] == 0x616B1234); // ori r11, r11, 0x1234
	CHECK(out[2] == 0x7D6903A6); // mtctr r11
	CHECK(out[3] == 0x4E800420); // bctr
}

static void test_trampoline(void)
{
	uint32_t out[AE_TRAMPOLINE_WORDS];
	unsigned scratch = 99;
	const uint32_t target = 0x816A0000;

	// mflr r12 ; bl -0x1000 (a __savegprlr) ; stwu r1,-0x80(r1) ; mr r31,r3
	const uint32_t prologue[AE_PATCH_WORDS] = { 0x7D8802A6, 0x4BFFF001, 0x9421FF80, 0x7C7F1B78 };
	int n = ae_build_trampoline(out, AE_TRAMPOLINE_WORDS, prologue, target, &scratch);
	CHECK(n == 1 + 4 + 2 + 4);
	CHECK(scratch == 11);
	CHECK(out[0] == 0x7D8802A6);
	// The bl, absolute: to 0x816A0004 - 0x1000 = 0x8169F004, with link.
	CHECK(out[1] == 0x3D608169 && out[2] == 0x616BF004 && out[3] == 0x7D6903A6 && out[4] == 0x4E800421);
	CHECK(out[5] == 0x9421FF80 && out[6] == 0x7C7F1B78);
	// Back to target + 16.
	CHECK(out[7] == 0x3D60816A && out[8] == 0x616B0010 && out[9] == 0x7D6903A6 && out[10] == 0x4E800420);

	// r11 in use (mr r11,r1): it jumps back through r12.
	const uint32_t uses_r11[AE_PATCH_WORDS] = { 0x7C2B0B78, 0x60000000, 0x60000000, 0x60000000 };
	n = ae_build_trampoline(out, AE_TRAMPOLINE_WORDS, uses_r11, target, &scratch);
	CHECK(n == 8 && scratch == 12);
	CHECK(out[4] == 0x3D80816A && out[6] == 0x7D8903A6);

	// A tail jump (b +0x20) ends the trampoline: no jump back.
	const uint32_t tail[AE_PATCH_WORDS] = { 0x60000000, 0x48000020, 0x60000000, 0x60000000 };
	n = ae_build_trampoline(out, AE_TRAMPOLINE_WORDS, tail, target, &scratch);
	CHECK(n == 5);
	CHECK(out[1] == 0x3D60816A && out[2] == 0x616B0024 && out[4] == 0x4E800420);

	const uint32_t conditional[AE_PATCH_WORDS] = { 0x60000000, 0x41820010, 0x60000000, 0x60000000 };
	CHECK(ae_build_trampoline(out, AE_TRAMPOLINE_WORDS, conditional, target, &scratch) ==
		AE_PATCH_CONDITIONAL_BRANCH);
	const uint32_t sets_ctr[AE_PATCH_WORDS] = { 0x7C6903A6, 0x60000000, 0x60000000, 0x60000000 };
	CHECK(ae_build_trampoline(out, AE_TRAMPOLINE_WORDS, sets_ctr, target, &scratch) == AE_PATCH_USES_CTR);
	// mr r11,r12 ; mr r0,r1 (or r0,r1,r1): every candidate mentioned.
	const uint32_t no_scratch[AE_PATCH_WORDS] = { 0x7D8B6378, 0x7C200B78, 0x60000000, 0x60000000 };
	CHECK(ae_build_trampoline(out, AE_TRAMPOLINE_WORDS, no_scratch, target, &scratch) == AE_PATCH_NO_SCRATCH);
	CHECK(ae_build_trampoline(out, 4, prologue, target, &scratch) == AE_PATCH_TOO_SMALL);
}

int main(void)
{
	test_resolve();
	test_split();
	test_dashboard();
	test_config();
	test_decide();
	test_patch_entry();
	test_trampoline();
	if (failures) {
		printf("%d failed\n", failures);
		return 1;
	}
	printf("test_ae: all passed\n");
	return 0;
}
