# Aurora Exit

A DashLaunch plugin for the Xbox 360: when a game or app exits to the dashboard, it relaunches Aurora instead, so you
never land on the official dashboard (and never lose a BadUpdate session by accident).

## How it works

A title leaves through one of two xam exports:

| Export | Ordinal | Goes to the dashboard when |
|---|---|---|
| `XamLoaderLaunchTitle(path, flags)` | 0x1A4 | `path` is NULL, empty, or names `dash.xex` |
| `XamLoaderTerminateTitle()` | 0x1A9 | always |

At boot, DashLaunch loads `aurora_exit.xex` as a system DLL that stays loaded across titles. The plugin:

1. reads `aurora_exit.ini` from the first of `Usb:`, `Usb1:`, `Usb2:` or `Hdd:` that has one (waiting up to 10 s for
   the sticks), and logs to `aurora_exit.log` beside it;
2. finds both exports with `XexGetProcedureAddress` and patches a 4-word jump to its own hook over the start of each,
   keeping the replaced words in a trampoline so the original still runs (`src/ae_patch.c`);
3. on each call, asks `ae_decide` (`src/ae_core.c`): a title heading for the dashboard is sent to Aurora through the
   original `XamLoaderLaunchTitle`, via a drive `AuroraExit:` linked to Aurora's folder (XAM takes drives, not device
   paths); anything else passes through untouched.

Things it lets through on purpose:
- **Launches of other titles:** Aurora launching a game, or a game launching its own second `.xex`.
- **Aurora's own exits**, while `aurora_can_exit = yes`: this is your way to System Settings, and it stops a loop if
  Aurora ever quits by itself.
- **Every exit while Aurora's `.xex` is missing** (the stick pulled out), rather than a launch of nothing.

What it can't catch: a title that hangs or crashes never calls either export. xam may also reach the dashboard by an
internal route for the Guide's "Xbox Home"; the log lists every call the hooks see, so that's the first thing to check.

## Layout

- `src/aurora_exit.c`: the plugin, the only console-only code: config, xam lookup, patching, the hooks.
- `src/ae_core.c`: path rules, `aurora_exit.ini` parsing, the redirect decision. No libc (a plugin links
  `libxsdk_plugin.a` alone).
- `src/ae_patch.c`: the PowerPC words of the entry patch and the trampoline, including rewriting a relative `bl`
  (MSVC prologues start `mflr r12 ; bl __savegprlr_NN`) as an absolute call.
- `tests/test_ae.c`: host tests for both, run little-endian and big-endian (qemu) in CI.
- `config/`: the example `aurora_exit.ini` and the `README.txt` shipped in the release zip.

## Building

Linux or WSL, with the same xsdk pin as daytona-arcade-recomp, so one `~/xsdk-gcc` serves both:

```
python3 scripts/setup_xsdk.py          # once: xsdk into extern/, its toolchain into ~/xsdk-gcc (about an hour)
python3 scripts/build.py --package     # build/xbox360/aurora_exit.xex and package/aurora-exit-0.0.0.zip
```

Host tests only, with any compiler:

```
cmake -S . -B build/host && cmake --build build/host && ctest --test-dir build/host
```

The plugin loads at `0x91500000`, inside the range kernel 17559 leaves free and below xsdk's exFAT module;
`build.py` fails an image that grows into `0x91580000`.

## CI

- `xbox360.yml`: host tests on both byte orders, then the plugin built with the cached toolchain and uploaded as an
  artifact.
- `xbox360-release.yml`: tag `xbox360-v1.2.3` (or run it by hand) for a release of this repository with the zip.
  The plugin is all original code, so unlike the game ports it needs no private release repository.

## Setting up the stick

On BadUpdate, the plugin needs XeUnshackle as the payload: its DashLaunch is what loads plugins. With Aurora as the
payload's `default.xex` and nothing else, the plugin never runs. `config/README.txt` has the steps, which come down
to:

- XeUnshackle as `BadUpdatePayload\default.xex`, and Aurora beside it as `BadUpdatePayload\Aurora.xex`, its `Data`,
  `Skins`, `Plugins` and `User` folders left where they are. That is the plugin's default `target`.
- `aurora_exit.xex` and `aurora_exit.ini` at the root of the stick.
- In XeUnshackle's `launch.ini`, `Default = Usb:\BadUpdatePayload\Aurora.xex` under `[Paths]` and the plugin in an
  empty `pluginN` slot under `[Plugins]` (`config/launch.ini.example`). XeUnshackle's own file already uses
  `plugin1` for Xbdm and `plugin3` for JRPC2. A line above the first section is outside every section and
  DashLaunch ignores it.

## Checking it on the console

1. **First boot with `dry_run = yes`.** Leave XeUnshackle with Back. The log should show both exports found, their
   page protection, original words, the trampoline and the patch, then `dry run: nothing patched`.
   - `can't hook it: ...` means a function's first words are of a kind the trampoline can't move: send the
     `original` lines.
   - No log at all means DashLaunch didn't load the plugin: check its `pluginN` line is under `[Plugins]`.
   - A black screen on leaving XeUnshackle: blank the plugin's line and try again, to tell the plugin from the
     `Default` path.
2. **Then `dry_run = no`.** Each hook logs `hooked`, then `ready`. Quit a game: `terminate: from <game> ... -> Aurora`,
   and you're back in Aurora.
3. Try the Guide's "Xbox Home" from inside a game. If you land on the official dashboard and the log shows no line
   for it, xam used an internal route, which gets its own hook next.

What only the console settles: patching xam's code needs memory protection off, which DashLaunch's own hooks rely on
under XeUnshackle and RGH; the plugin reads back every word it writes and logs a failure rather than carrying on.
xsdk marks its plugin support unverified on the console until its milestone 69 step 4.

## On the console so far

2026-12-13, retail console, kernel 17559, BadUpdate with XeUnshackle BETA v1.03, dry run:

- DashLaunch loaded the plugin and it read its config from `\Device\Mass0`.
- `XamLoaderLaunchTitle` at `816A1820` starts `60860004 38A00000 38800000 4BFFF544`: three words copied and a tail
  jump, rewritten as an absolute jump to `816A0D70`.
- `XamLoaderTerminateTitle` at `816A1458` starts `7D8802A6 9181FFF8 9421FFA0 483D1681`: an MSVC prologue whose
  `bl` to `81A72AE4` became an absolute call, then a jump back to `816A1468`.
- Both pages report protection `0x00000020`, execute and read; whether writes take is the first thing the first
  live run shows.
- Leaving XeUnshackle then gave a black screen. Two causes were in play: the plugin unloaded itself after the dry
  run while DashLaunch was handing over to the next title, which it no longer does (it stays loaded and idle on
  every path), and `Default` sat above `[Paths]`, so DashLaunch had no dashboard to go to.

## Next steps

- Hook the Guide's "Xbox Home" route if step 4 shows one.
- A held button (say, RB at exit) to let one exit through to the official dashboard.
