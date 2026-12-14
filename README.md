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

## Checking it on the console

1. Copy `aurora_exit.xex` and `aurora_exit.ini` to the stick's root, and add `plugin1 = Usb:\aurora_exit.xex` (or
   the next free `pluginN`) under `[Plugins]` in `launch.ini`.
2. **First boot with `dry_run = yes`.** The log should show both exports found, their page protection, original
   words, the trampoline and the patch, then `dry run: nothing patched`. Two things to look for:
   - `can't hook it: ...` means the function's first words are of a kind the trampoline can't move. Send me the
     `original` lines.
   - If the plugin never logs at all, check that XeUnshackle's DashLaunch is reading your `launch.ini`.
3. **Then `dry_run = no`.** Each hook logs `hooked` and then `ready`. Quit a game: you should see
   `terminate: from <game> ... -> Aurora` and be back in Aurora.
4. Try the Guide's "Xbox Home" from inside a game. If you land on the official dashboard and the log shows no line
   for it, xam used an internal route, which gets its own hook next.

Two assumptions only the console can confirm:
- Patching xam's code needs memory protection off. DashLaunch's own hooks rely on that under XeUnshackle and RGH;
  the plugin reads back every word it writes and logs a failure rather than carrying on.
- xsdk marks its plugin support as unverified on the console until its milestone 69, step 4.

## Next steps

- Hook the Guide's "Xbox Home" route if step 4 shows one.
- A held button (say, RB at exit) to let one exit through to the official dashboard.
