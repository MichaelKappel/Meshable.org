"""Run parts of the firmware on ESP-IDF in Espressif's ESP32-S3 emulator (QEMU).

    python tools/emulator.py --sdk IDF --build DIR [--qemu QEMU] [--only app-stack,update-from-243]

Builds tools/emulator with the firmware's own sources and runs each check of
tools/emulator/main/main.cpp from a fresh flash image: the main task's stack,
a device that faults again and again, saved data in a newer format, what older
versions saved, and the time over a restart. The emulator has no LoRa chip, no Bluetooth and no
screen, so a pass here says nothing about those parts of a device.
"""

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PROJECT = ROOT / "tools" / "emulator"
FLASH_SIZE = 4 * 1024 * 1024
SCENE_OFFSET = 0xF000
# Name shown, scene byte (main.cpp), and seconds after which it has hung.
CHECKS = (
    ("app-stack", 1, 60),
    ("restart-loop", 2, 90),
    ("newer-storage", 3, 60),
    ("update-from-237", 4, 60),
    ("update-from-243", 5, 60),
    ("clock-restart", 6, 60),
)
RESULT = re.compile(r"^CHECK (\S+) (PASS|FAIL)(?: (.*))?$")


def flash_image(build, scene):
    """The flash of a device that was just installed, with `scene` chosen."""
    build = Path(build)
    files = json.loads((build / "flasher_args.json").read_text())["flash_files"]
    image = bytearray(b"\xff" * FLASH_SIZE)
    taken = [(SCENE_OFFSET, SCENE_OFFSET + 1)]
    for offset, name in files.items():
        data = (build / name).read_bytes()
        start = int(offset, 16)
        end = start + len(data)
        if end > FLASH_SIZE or any(start < b and a < end for a, b in taken):
            raise ValueError(f"{name} does not fit at {offset}")
        taken.append((start, end))
        image[start:end] = data
    image[SCENE_OFFSET] = scene
    return bytes(image)


def find_qemu(given=None, tools=None):
    if given:
        return Path(given)
    found = shutil.which("qemu-system-xtensa")
    if found:
        return Path(found)
    base = Path(tools or os.environ.get("IDF_TOOLS_PATH") or Path.home() / ".espressif")
    candidates = sorted(base.glob("tools/qemu-xtensa/*/qemu/bin/qemu-system-xtensa"))
    return candidates[-1] if candidates else None


def outcome(lines):
    """(passed, why) from the serial output; None while no result has come."""
    for line in lines:
        found = RESULT.match(line.strip())
        if found:
            return found.group(2) == "PASS", found.group(3) or ""
    return None


def run(qemu, image, seconds, out=print):
    """Runs one image until it reports. Returns (passed, why)."""
    command = [str(qemu), "-nographic", "-machine", "esp32s3", "-drive",
               f"file={image},if=mtd,format=raw", "-serial", "mon:stdio"]
    process = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                               stderr=subprocess.STDOUT)
    os.set_blocking(process.stdout.fileno(), False)
    pending, end = b"", time.monotonic() + seconds
    try:
        while time.monotonic() < end:
            data = process.stdout.read()
            if data:
                *lines, pending = (pending + data).split(b"\n")
                for raw in lines:
                    line = raw.decode("utf-8", "replace").rstrip("\r")
                    if not re.match(r"I \(\d+\)|ESP-ROM|load:|entry|$", line):
                        out("  " + line)
                    result = outcome([line])
                    if result:
                        return result
            elif process.poll() is not None:
                return False, f"the emulator ended with {process.returncode}"
            else:
                time.sleep(0.05)
        return False, f"no result in {seconds} s"
    finally:
        process.kill()
        process.wait()
        process.stdout.close()


def build(sdk, target, log):
    """Builds the project with the SDK's own environment; the log keeps all of it."""
    sdk, target = Path(sdk).resolve(), Path(target).resolve()
    if target.is_relative_to(ROOT):
        raise ValueError("Build outside the source tree")
    target.mkdir(parents=True, exist_ok=True)
    script = '. "$1/export.sh" >/dev/null && idf.py -C "$2" -B "$3" -DSDKCONFIG="$3/sdkconfig" build'
    with open(log, "wb") as stream:
        return subprocess.run(["bash", "-c", script, "emulator", str(sdk), str(PROJECT), str(target)],
                              stdout=stream, stderr=subprocess.STDOUT,
                              stdin=subprocess.DEVNULL).returncode


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n", 1)[0])
    parser.add_argument("--sdk", type=Path, help="ESP-IDF checkout with installed tools")
    parser.add_argument("--build", type=Path, required=True, help="build directory outside the source")
    parser.add_argument("--qemu", type=Path, help="qemu-system-xtensa (else PATH or IDF_TOOLS_PATH)")
    parser.add_argument("--no-build", action="store_true", help="use what is in the build directory")
    parser.add_argument("--only", help="names, separated by commas")
    args = parser.parse_args(argv)
    names = [name for name, *_ in CHECKS]
    chosen = args.only.split(",") if args.only else names
    unknown = [name for name in chosen if name not in names]
    if unknown:
        parser.error("Unknown check: " + ", ".join(unknown) + "; there are " + ", ".join(names))
    qemu = find_qemu(args.qemu)
    if not qemu or not qemu.is_file():
        parser.error("qemu-system-xtensa not found; install it with idf_tools.py install qemu-xtensa")
    if not args.no_build:
        if not args.sdk:
            parser.error("--sdk or --no-build is needed")
        log = args.build.with_suffix(".log")
        code = build(args.sdk, args.build, log)
        if code:
            print(f"Build failed ({code}), see {log}")
            return 1
    failed = 0
    for name, scene, seconds in CHECKS:
        if name not in chosen:
            continue
        image = args.build / "flash.bin"
        image.write_bytes(flash_image(args.build, scene))
        started = time.monotonic()
        passed, why = run(qemu, image, seconds)
        failed += not passed
        print(f"{'PASS' if passed else 'FAIL'} {name} ({time.monotonic() - started:.0f} s)"
              + (f": {why}" if why else ""), flush=True)
    print(f"Emulator: {len(chosen) - failed} of {len(chosen)} checks passed. "
          "No LoRa chip, Bluetooth or screen was involved.")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
