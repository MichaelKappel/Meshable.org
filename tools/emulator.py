"""Run parts of the firmware on ESP-IDF in Espressif's ESP32-S3 emulator (QEMU).

    python tools/emulator.py --sdk IDF --build DIR [--qemu QEMU] [--only app-stack,new-version-kept]
    python tools/emulator.py --build DIR --programs DIR    images for the installer's checks
    python tools/emulator.py --build DIR --no-build --starts DIR

Builds tools/emulator with the firmware's own sources and runs each check of
tools/emulator/main/main.cpp from a fresh flash image: the main task's stack,
a device that faults again and again, saved data in a newer format, what older
versions saved, and the time over a restart. The real bootloader then tries
new versions that run well, crash, are damaged or are interrupted. The emulator
has no LoRa chip, no Bluetooth and no screen, so a pass here says nothing about
those parts of a device.

`--starts` takes the flash images that `check_installer.py --keep` left of
updates with a pulled cable, and tells which version each one starts.
"""

import argparse
import gzip
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import time
from pathlib import Path

from check_installer import CALLED_OFF, FLASH as FLASH_SIZE, GOOD, NAMES, NEW, PLACES, RECORD, row
from version import project_version

ROOT = Path(__file__).resolve().parents[1]
PROJECT = ROOT / "tools" / "emulator"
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
# An update is tried by the real bootloader: name, how the program in the second
# place behaves (update_places in main.cpp), what is done to the flash before,
# and the starts that follow, each as version, place and the firmware's words.
UPDATES = (
    ("new-version-kept", "g", None, ("new 2 start 1", "new 2")),
    ("new-version-reset-once", "r", None, ("new 2 start 1", "new 2 start 2", "new 2")),
    ("new-version-crashes", "c", None,
     ("new 2 start 1", "new 2 start 2", "new 2 start 3", "old 1 did not run well", "old 1")),
    ("new-version-dead", "d", None, ("old 1 did not run well", "old 1")),
    ("new-version-damaged", "g", "bit", ("old 1 did not run well", "old 1")),
    ("new-version-incomplete", "g", "cut", ("old 1 did not start", "old 1")),
    ("no-row-for-the-old-one", "c", "no row",
     ("new 2 start 1", "new 2 start 2", "new 2 start 3", "old 1 did not run well", "old 1")),
    ("called-off-before", "g", "off", ("old 1 did not run well", "old 1")),
    ("only-one-version", "g", "one", ("old 1",)),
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


def named(image, version, name="meshable_native_probe"):
    """The same program under another name and version, as ESP-IDF writes them."""
    image = bytearray(image)
    image[48:80], image[80:112] = version.encode().ljust(32, b"\0"), name.encode().ljust(32, b"\0")
    cursor, check = 24, 0xEF
    for _ in range(image[1]):
        size = struct.unpack_from("<I", image, cursor + 4)[0]
        for value in image[cursor + 8:cursor + 8 + size]:
            check ^= value
        cursor += 8 + size
    end = (cursor | 15) + 1
    image[end - 1] = check
    if image[23]:
        image[end:end + 32] = hashlib.sha256(image[:end]).digest()
    return bytes(image)


def versions():
    """How the two programs call themselves: before the update, and the new one."""
    now = project_version()
    return now.rsplit(".", 1)[0] + ".200-pager", now + "-pager"


def programs(build, target):
    """The images the installer's checks need, made of the emulator's program."""
    build, target = Path(build), Path(target)
    target.mkdir(parents=True, exist_ok=True)
    app = (build / "meshable_emulator.bin").read_bytes()
    old, new = (named(app, v) for v in versions())
    for name, data in zip(NAMES, ((build / "bootloader/bootloader.bin").read_bytes(),
                                  (build / "partition_table/partition-table.bin").read_bytes(), new)):
        (target / name).write_bytes(data)
    (target / "old.bin").write_bytes(old)


def update_image(build, act, change):
    """The flash of a device after an update by the installer."""
    image = bytearray(flash_image(build, 7))
    image[SCENE_OFFSET + 1] = ord(act)
    app = (Path(build) / "meshable_emulator.bin").read_bytes()
    old, new = (named(app, v) for v in versions())
    image[PLACES[0]:PLACES[0] + len(old)] = old
    if change == "one":
        return bytes(image)
    image[PLACES[1]:PLACES[1] + len(new)] = new
    if change == "bit":
        image[PLACES[1] + len(new) // 2] ^= 1
    if change == "cut":
        image[PLACES[1]:PLACES[1] + 4096] = b"\xff" * 4096
    if change != "no row":
        image[RECORD:RECORD + 32] = row(1, GOOD)
    image[RECORD + 0x1000:RECORD + 0x1020] = row(2, CALLED_OFF if change == "off" else NEW)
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


def watch(qemu, image, seconds, answer, out=print):
    """Runs one image until `answer(line)` is something; that, or why it ended."""
    command = [str(qemu), "-nographic", "-machine", "esp32s3", "-drive",
               f"file={image},if=mtd,format=raw", "-m", "8M", "-serial", "mon:stdio"]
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
                    found = answer(line)
                    if found is not None:
                        return found, ""
            elif process.poll() is not None:
                return None, f"the emulator ended with {process.returncode}"
            else:
                time.sleep(0.05)
        return None, f"no result in {seconds} s"
    finally:
        process.kill()
        process.wait()
        process.stdout.close()


def run(qemu, image, seconds, out=print):
    """Runs one image until it reports. Returns (passed, why)."""
    found, why = watch(qemu, image, seconds, lambda line: outcome([line]), out)
    return found or (False, why)


def steady(image, data, attempt, out=print):
    """Runs `attempt` from a fresh image. When the emulator itself crashes (a
    signal, not the program in it), that says nothing about the firmware: it
    starts from the beginning, twice at most."""
    for left in (2, 1, 0):
        image.write_bytes(data)
        good, why = attempt()
        if good or not left or "the emulator ended with -" not in why:
            return good, why
        out(f"  {why}. The emulator itself crashed; from the beginning.")


def start_line(line):
    """"new 2: words" from what update_places prints; "" at its end; else None."""
    if line.strip() == "START ends":
        return ""
    found = re.match(r"START (\S+) at ([0-9a-f]+): (.*)$", line.strip())
    if not found:
        return None
    place = PLACES.index(int(found.group(2), 16)) + 1
    return f"{('old', 'new')[found.group(1) == versions()[1]]} {place}: {found.group(3)}"


def try_update(qemu, image, wanted, seconds, out=print):
    """Follows the restarts of an update. Returns (passed, why)."""
    seen = []

    def answer(line):
        said = start_line(line)
        if said:
            seen.append(said)
        return True if said == "" else None

    ended, why = watch(qemu, image, seconds, answer, out)
    good = ended and len(seen) == len(wanted) and all(
        s.startswith(w[:5]) and w[6:] in s for s, w in zip(seen, wanted))
    return good, "" if good else f"{why or 'other starts'}: " + " / ".join(seen)


def first_start(qemu, image, seconds, out=print):
    """Which version the device starts: "old", "new" or "nothing". ESP-IDF says
    it for every program, so a build for a device will do as well."""
    def answer(line):
        said = re.search(r"\bapp_init: App version:\s+(\S+)", line)
        return said and ("new" if said.group(1) == versions()[1] else "old")
    return watch(qemu, image, seconds, answer, out)[0] or "nothing"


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
    parser.add_argument("--programs", type=Path, help="writes the images for check_installer.py and ends")
    parser.add_argument("--starts", type=Path, help="flash images of interrupted updates; only these run")
    args = parser.parse_args(argv)
    names = [name for name, *_ in (*CHECKS, *UPDATES)]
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
    if args.programs:
        programs(args.build, args.programs)
        return 0
    failed, image = 0, args.build / "flash.bin"

    def report(name, started, passed, why):
        print(f"{'PASS' if passed else 'FAIL'} {name} ({time.monotonic() - started:.0f} s)"
              + (f": {why}" if why else ""), flush=True)
        return not passed

    if args.starts:
        found = sorted(args.starts.glob("*.bin.gz"))
        for file in found:
            flash = bytearray(gzip.decompress(file.read_bytes()))
            flash[SCENE_OFFSET:SCENE_OFFSET + 2] = b"\x07g"
            image.write_bytes(flash)
            name, started = file.name.split(".")[0], time.monotonic()
            wanted = name.split("-")[1]
            got = first_start(qemu, image, 8 if wanted == "nothing" else 30, lambda line: None)
            failed += report(name, started, got == wanted, "" if got == wanted else "starts " + got)
        print(f"Emulator: {len(found) - failed} of {len(found)} interrupted updates start as expected.")
        return 1 if failed or not found else 0
    for name, scene, seconds in CHECKS:
        if name in chosen:
            started = time.monotonic()
            failed += report(name, started, *steady(image, flash_image(args.build, scene),
                                                    lambda: run(qemu, image, seconds)))
    for name, act, change, wanted in UPDATES:
        if name in chosen:
            started = time.monotonic()
            failed += report(name, started, *steady(image, update_image(args.build, act, change),
                                                    lambda: try_update(qemu, image, wanted, 120)))
    print(f"Emulator: {len(chosen) - failed} of {len(chosen)} checks passed. "
          "No LoRa chip, Bluetooth or screen was involved.")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
