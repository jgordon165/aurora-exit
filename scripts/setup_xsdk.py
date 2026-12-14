#!/usr/bin/env python3
"""Fetch and build xsdk for the plugin: pinned, inside the project.

  python3 scripts/setup_xsdk.py [--toolchain DIR] [--no-toolchain] [--jobs N]

xsdk (github.com/xenosworks/xsdk, MIT) is cloned at the commit pinned below into extern/xsdk/, which is
git-ignored, and its libraries are built there: libxsdk_plugin.a, all a plugin links, and libxsdk.a, which CMake's
compiler check links.

Its cross toolchain (GCC 15, binutils and newlib for powerpc-xsdk-elf) is xsdk's own tools/toolchain/build.sh, run
once into --toolchain (default $XSDK_TOOLCHAIN, else ~/xsdk-gcc). It takes about an hour on four cores; once the
compiler is there it isn't built again. Linux only (Debian, Ubuntu or WSL). The same pin as daytona-arcade-recomp,
so one toolchain serves both.
"""
import argparse
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
EXTERN = ROOT / "extern"
XSDK = ("https://github.com/xenosworks/xsdk.git", "9e6de98f6b5d737bce0fecd2864edae94bdd2637")
TARGET = "powerpc-xsdk-elf"


def default_toolchain():
    return Path(os.environ.get("XSDK_TOOLCHAIN") or Path.home() / "xsdk-gcc")


def run(command, **kwargs):
    print("+ " + " ".join(map(str, command)), flush=True)
    subprocess.run(list(map(str, command)), check=True, **kwargs)


def fetch(url, commit, name):
    """Clones url into extern/name at commit, or moves an existing clone there."""
    path = EXTERN / name
    if not (path / ".git").is_dir():
        run(["git", "clone", "--quiet", url, path])
    current = subprocess.run(["git", "-C", path, "rev-parse", "HEAD"], capture_output=True, text=True).stdout.strip()
    if current != commit:
        run(["git", "-C", path, "fetch", "--quiet", "origin", commit])
        run(["git", "-C", path, "checkout", "--quiet", commit])
    return path


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--toolchain", type=Path, default=default_toolchain(),
                    help="where the powerpc-xsdk-elf toolchain is, or goes (default $XSDK_TOOLCHAIN or ~/xsdk-gcc)")
    ap.add_argument("--no-toolchain", action="store_true", help="never build the toolchain; fail if it is missing")
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 2)
    args = ap.parse_args(argv)
    if os.name == "nt":
        sys.exit("setup_xsdk: xsdk builds on Linux (or WSL): run this there")
    prefix = args.toolchain.expanduser().resolve()
    gcc = prefix / "bin" / f"{TARGET}-gcc"

    EXTERN.mkdir(exist_ok=True)
    xsdk = fetch(*XSDK, "xsdk")
    if not gcc.is_file():
        if args.no_toolchain:
            sys.exit(f"setup_xsdk: no {gcc}; run without --no-toolchain to build it")
        print(f"Building the {TARGET} toolchain into {prefix} (once; about an hour)", flush=True)
        run(["bash", xsdk / "tools/toolchain/build.sh"], env=dict(os.environ, PREFIX=str(prefix), JOBS=str(args.jobs)))
    if not gcc.is_file():
        sys.exit(f"setup_xsdk: the toolchain build left no {gcc}")
    run(["make", "-C", xsdk, f"-j{args.jobs}", f"TOOLCHAIN={prefix}/bin/{TARGET}-",
         "build/libxsdk.a", "build/libxsdk_plugin.a"])
    print(f"\nxsdk is ready: {xsdk}\ntoolchain: {prefix}\nNext: python3 scripts/build.py")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, subprocess.CalledProcessError) as error:
        print(f"setup_xsdk: {error}", file=sys.stderr)
        sys.exit(1)
