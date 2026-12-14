#!/usr/bin/env python3
"""Build aurora_exit.xex, check where its image ends, and optionally package it.

  python3 scripts/build.py [--toolchain DIR] [--package] [--version 1.2.3] [--jobs N]

Needs scripts/setup_xsdk.py run first. The plugin lands in build/xbox360/aurora_exit.xex; --package also writes
build/xbox360/package/aurora-exit-<version>.zip with the plugin, the example config, the launch.ini lines and the setup notes.
"""
import argparse
import os
from pathlib import Path
import re
import subprocess
import sys
import zipfile

ROOT = Path(__file__).resolve().parents[1]
XSDK = ROOT / "extern" / "xsdk"
BUILD = ROOT / "build" / "xbox360"
# The image must end below the next module's base: xsdk's exFAT module (CMakeLists.txt).
IMAGE_LIMIT = 0x91580000
TARGET = "powerpc-xsdk-elf"


def run(command, **kwargs):
    print("+ " + " ".join(map(str, command)), flush=True)
    subprocess.run(list(map(str, command)), check=True, **kwargs)


def image_end(objdump, elf):
    """The highest address any allocated section reaches."""
    out = subprocess.run([objdump, "-h", elf], check=True, capture_output=True, text=True).stdout
    end = 0
    for line in out.splitlines():
        # Idx Name Size VMA LMA File-off Algn
        fields = line.split()
        if len(fields) >= 4 and re.fullmatch(r"\d+", fields[0]) and not fields[1].startswith(".xsdk.imports"):
            size, vma = int(fields[2], 16), int(fields[3], 16)
            if vma:
                end = max(end, vma + size)
    return end


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--toolchain", type=Path,
                    default=Path(os.environ.get("XSDK_TOOLCHAIN") or Path.home() / "xsdk-gcc"))
    ap.add_argument("--package", action="store_true")
    ap.add_argument("--version", default="0.0.0")
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 2)
    args = ap.parse_args(argv)
    if not (XSDK / "build" / "libxsdk_plugin.a").is_file():
        sys.exit("build: no extern/xsdk/build/libxsdk_plugin.a; run python3 scripts/setup_xsdk.py first")
    if not re.fullmatch(r"\d+\.\d+\.\d+", args.version):
        sys.exit(f"build: the version must be three numbers, as 1.2.3 (got {args.version!r})")
    prefix = args.toolchain.expanduser().resolve()

    run(["cmake", "-S", ROOT, "-B", BUILD, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
         f"-DCMAKE_TOOLCHAIN_FILE={XSDK / 'cmake' / 'xsdk.cmake'}", f"-DXSDK_TOOLCHAIN={prefix}"])
    run(["cmake", "--build", BUILD, "--parallel", str(args.jobs)])

    xex = BUILD / "aurora_exit.xex"
    elf = BUILD / "aurora_exit.elf"
    end = image_end(prefix / "bin" / f"{TARGET}-objdump", elf)
    print(f"aurora_exit.elf: image ends at 0x{end:08X}, below 0x{IMAGE_LIMIT:08X}")
    if not end or end > IMAGE_LIMIT:
        sys.exit("build: the image reaches the next module's base; move AURORA_EXIT_BASE in CMakeLists.txt")

    if args.package:
        package = BUILD / "package"
        package.mkdir(parents=True, exist_ok=True)
        archive = package / f"aurora-exit-{args.version}.zip"
        with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED) as z:
            z.write(xex, "aurora_exit.xex")
            z.write(ROOT / "config" / "aurora_exit.ini", "aurora_exit.ini")
            z.write(ROOT / "config" / "launch.ini.example", "launch.ini.example")
            z.write(ROOT / "config" / "README.txt", "README.txt")
        print(f"packaged {archive}")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, subprocess.CalledProcessError) as error:
        print(f"build: {error}", file=sys.stderr)
        sys.exit(1)
