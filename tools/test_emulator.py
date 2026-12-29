"""The emulator runner: flash images, results, and an emulator that hangs or ends."""

import contextlib
import gzip
import io
import json
import re
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import check_installer
import emulator
from test_native_flash_plan import named_image

from app.domain.flash_validation import program_name, validate_image


class EmulatorTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.base = Path(self.temporary.name)

    def build(self, files):
        for name, data in files.values():
            (self.base / name).write_bytes(data)
        (self.base / "flasher_args.json").write_text(
            json.dumps({"flash_files": {o: name for o, (name, _) in files.items()}}))

    def qemu(self, script):
        path = self.base / "qemu"
        path.write_text(f"#!{sys.executable}\nimport sys, time\n{script}\n")
        path.chmod(0o755)
        return path

    def test_flash_image(self):
        self.build({"0x0": ("boot", b"BOOT"), "0x10000": ("app", b"APP")})
        image = emulator.flash_image(self.base, 3)
        self.assertEqual(len(image), emulator.FLASH_SIZE)
        self.assertEqual((image[:4], image[0x10000:0x10003], image[emulator.SCENE_OFFSET], image[5]),
                         (b"BOOT", b"APP", 3, 0xFF))
        for bad in ({"0x0": ("boot", b"x" * 0x10000)},  # over the scene
                    {"0x0": ("boot", b"xx"), "0x1": ("app", b"y")},
                    {hex(emulator.FLASH_SIZE - 1): ("app", b"yy")}):
            self.build(bad)
            with self.assertRaisesRegex(ValueError, "does not fit"):
                emulator.flash_image(self.base, 1)

    def test_every_check_has_its_own_scene_in_the_program(self):
        program = (emulator.PROJECT / "main" / "main.cpp").read_text()
        scenes = [scene for _, scene, _ in emulator.CHECKS]
        self.assertEqual(sorted(set(scenes)), scenes)
        for scene in scenes:
            self.assertIn(f"case {scene}:", program)
        self.assertIn("case 7:", program)
        self.assertNotIn(7, scenes)
        self.assertIn(f"esp_flash_read(nullptr, scene, {emulator.SCENE_OFFSET:#x},", program)
        # The devices' own memory layout and bootloader setting.
        settings = (emulator.PROJECT / "sdkconfig.txt").read_text()
        device = emulator.ROOT / "firmware/native-idf"
        name = re.search(r'^CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="(.+)"$', settings, re.M).group(1)
        self.assertEqual((emulator.PROJECT / name).resolve(), device / "partitions.txt")
        rollback = "CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y"
        for text in (settings, *((device / f).read_text() for f in ("sdkconfig.defaults", "sdkconfig.deck"))):
            self.assertIn(rollback, text.splitlines())

    def test_results(self):
        said = []
        good = self.qemu("print('I (12) boot'); print('Main task stack: 9'); print('CHECK x PASS'); sys.stdout.flush(); time.sleep(60)")
        self.assertEqual(emulator.run(good, "image", 20, said.append), (True, ""))
        self.assertEqual(said, ["  Main task stack: 9", "  CHECK x PASS"])
        bad = self.qemu("print('CHECK x FAIL too little')")
        self.assertEqual(emulator.run(bad, "image", 20, said.append), (False, "too little"))
        ended = self.qemu("sys.exit(3)")
        self.assertEqual(emulator.run(ended, "image", 20, said.append),
                         (False, "the emulator ended with 3"))
        hangs = self.qemu("time.sleep(60)")
        self.assertEqual(emulator.run(hangs, "image", 1, said.append), (False, "no result in 1 s"))
        # A result in the middle of a line is something else.
        self.assertIsNone(emulator.outcome(["say CHECK x PASS", "CHECK x PASSED"]))

    def test_updates(self):
        app = named_image("1", "meshable_emulator")
        self.build({"0x0": ("boot", b"BOOT"), "0x8000": ("table", b"TABLE"), "0x10000": ("meshable_emulator.bin", app)})
        for path, data in (("bootloader/bootloader.bin", b"BOOT"), ("partition_table/partition-table.bin", b"TABLE")):
            (self.base / path).parent.mkdir()
            (self.base / path).write_bytes(data)
        old, new = emulator.versions()
        for version in (old, new):
            image = emulator.named(app, version)
            self.assertTrue(validate_image(image))
            self.assertEqual(program_name(image), (version, "meshable_native_probe"))
        first, second = emulator.PLACES
        flash = emulator.update_image(self.base, "g", None)
        self.assertEqual(program_name(flash[first:first + 300])[0], old)
        self.assertEqual(program_name(flash[second:second + 300])[0], new)
        self.assertEqual(check_installer.rows(flash), [(1, 2), (2, 0)])
        self.assertEqual(flash[emulator.SCENE_OFFSET:emulator.SCENE_OFFSET + 2], b"\x07g")
        images, boots = {"old": emulator.named(app, old), "new": emulator.named(app, new)}, (b"BOOT",)
        self.assertEqual({c: check_installer.rows(emulator.update_image(self.base, "g", c)) for c in ("no row", "off", "one")},
                         {"no row": [None, (2, 0)], "off": [(1, 2), (2, 4)], "one": [None, None]})
        for change in ("bit", "cut"):
            self.assertFalse(emulator.update_image(self.base, "g", change).startswith(images["new"], second))
        # What the installer's checks get.
        emulator.programs(self.base, self.base / "out/images")
        self.assertEqual({f.name: program_name(f.read_bytes())[0] for f in (self.base / "out/images").iterdir()},
                         {"bootloader.bin": "", "partition-table.bin": "", "meshable_native_probe.bin": new, "old.bin": old})
        # Their idea of what starts: as the emulator showed it of the real bootloader.
        table = check_installer.CURRENT
        for rows, wanted in (((1, 2), None), "old"), ((None, None), "old"), (((1, 2), (2, 0)), "new"), (((1, 2), (2, 1)), "old"), \
                            ((None, (2, 0)), "new"), (((1, 2), (2, 4)), "old"), (((3, 2), (2, 2)), "old"), (((1, 2), (2, 2)), "new"):
            record = b"".join((check_installer.row(*r) if r else b"").ljust(4096, b"\xff") for r in rows)
            whole = check_installer.written(flash, (0x8000, table), (emulator.RECORD, record))
            self.assertEqual(check_installer.starts(whole, images, boots), wanted, rows)
            half = check_installer.written(whole, (second, images["new"][:40]))
            self.assertEqual(check_installer.starts(half, images, boots), "old")
            self.assertEqual(check_installer.starts(whole[:0x8000] + bytes(64) + whole[0x8040:], images, boots), "")
            self.assertEqual(check_installer.starts(b"BOOX" + whole[4:], images, boots), "")

    def test_the_starts_of_an_update(self):
        old, new = emulator.versions()
        self.assertEqual(emulator.start_line(f"START {new} at 310000: x on trial"), "new 2: x on trial")
        self.assertEqual(emulator.start_line(f"START {old} at 10000: y"), "old 1: y")
        self.assertEqual((emulator.start_line("START ends"), emulator.start_line("restart ends")), ("", None))
        says = lambda *lines: self.qemu("\n".join(f"print({line!r})" for line in lines))
        whole = (f"START {new} at 310000: x on trial, start 1 of 3", f"START {new} at 310000: x", "START ends")
        wanted = ("new 2 start 1", "new 2")
        quiet = lambda line: None
        self.assertEqual(emulator.try_update(says(*whole), "image", wanted, 20, quiet), (True, ""))
        for lines in (whole[1:], whole[:1] + whole[2:], (whole[0].replace("310000", "10000"), *whole[1:]), whole[:2],
                      (whole[0].replace("start 1", "start 2"), *whole[1:]), ()):
            good, why = emulator.try_update(says(*lines), "image", wanted, 20, quiet)
            self.assertFalse(good)
            self.assertIn("other starts" if lines and lines[-1] == "START ends" else "ended with 0", why)
        for line, wanted in ((f"I (27) app_init: App version:      {new}", "new"),
                             ("I (27) app_init: App version:      0.1.255-pager", "old"), ("E boot: no", "nothing")):
            self.assertEqual(emulator.first_start(says("ESP-ROM", line), "image", 20, quiet), wanted)

    def test_flash_images_of_interrupted_updates(self):
        self.build({"0x0": ("boot", b"BOOT")})
        old, new = emulator.versions()
        tool = self.qemu("image = open([a for a in sys.argv if a.startswith('file=')][0][5:].split(',')[0], 'rb').read()\n"
                         f"assert image[{emulator.SCENE_OFFSET}] == 7\n"
                         f"print('I (9) app_init: App version: ' + {{1: {old!r}, 2: {new!r}}}[image[0]]) if image[0] else None")
        kept = self.base / "kept"
        kept.mkdir()
        words = ["--build", str(self.base), "--no-build", "--qemu", str(tool), "--starts", str(kept)]

        def starts(*files):
            for name, first in files:
                (kept / name).write_bytes(gzip.compress(bytes([first]) + bytes(0x10000)))
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                return emulator.main(words), out.getvalue()
        self.assertEqual(starts()[0], 1)  # nothing to look at is no pass
        code, said = starts(("001-old.bin.gz", 1), ("002-new.bin.gz", 2), ("003-nothing.bin.gz", 0))
        self.assertEqual(code, 0, said)
        self.assertIn("3 of 3 interrupted updates start as expected", said)
        code, said = starts(("004-old.bin.gz", 2))
        self.assertEqual(code, 1)
        self.assertIn("FAIL 004-old", said)
        self.assertIn("starts new", said)

    def test_the_whole_command(self):
        self.build({"0x0": ("boot", b"BOOT")})
        tool = self.qemu("image = [a for a in sys.argv if a.startswith('file=')][0][5:].split(',')[0]\n"
                         f"scene = open(image, 'rb').read()[{emulator.SCENE_OFFSET}]\n"
                         "print('CHECK', scene, 'PASS' if scene != 2 else 'FAIL because')")
        out = io.StringIO()
        words = ["--build", str(self.base), "--no-build", "--qemu", str(tool)]
        with contextlib.redirect_stdout(out):
            self.assertEqual(emulator.main([*words, "--only", "app-stack,newer-storage"]), 0)
            names = ",".join(name for name, *_ in emulator.CHECKS)
            self.assertEqual(emulator.main([*words, "--only", names]), 1)
        self.assertIn("FAIL restart-loop", out.getvalue())
        self.assertIn(f"{len(emulator.CHECKS) - 1} of {len(emulator.CHECKS)} checks passed", out.getvalue())
        for wrong in ([*words, "--only", "nothing"], ["--build", str(self.base), "--qemu", "/no/qemu"],
                      ["--build", str(self.base), "--qemu", str(tool)]):
            with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                emulator.main(wrong)
        with self.assertRaisesRegex(ValueError, "outside the source"):
            emulator.build(self.base, emulator.ROOT / "x", self.base / "log")

    def test_an_emulator_that_crashes_itself(self):
        image, tries = self.base / "flash.bin", []
        crashed = "the emulator ended with -11: new 2"

        def attempt(*answers):
            def once():
                self.assertEqual(image.read_bytes(), b"FLASH")  # as before the last try
                image.write_bytes(b"used")
                tries.append(1)
                return answers[len(tries) - 1]
            return once
        for answers, wanted, count in (
                ([(False, crashed), (True, "")], (True, ""), 2),
                ([(False, crashed)] * 3, (False, crashed), 3),
                ([(False, "no result in 60 s")], (False, "no result in 60 s"), 1),
                ([(False, "the emulator ended with 1")], (False, "the emulator ended with 1"), 1)):
            tries.clear()
            self.assertEqual(emulator.steady(image, b"FLASH", attempt(*answers), lambda line: None), wanted)
            self.assertEqual(len(tries), count)

    def test_finding_qemu(self):
        folder = self.base / "tools/qemu-xtensa/v2/qemu/bin"
        folder.mkdir(parents=True)
        (folder / "qemu-system-xtensa").write_text("")
        self.assertEqual(emulator.find_qemu("/given"), Path("/given"))
        found = emulator.find_qemu(tools=self.base)
        self.assertEqual(found.name, "qemu-system-xtensa")


if __name__ == "__main__":
    unittest.main()
