"""The emulator runner: flash images, results, and an emulator that hangs or ends."""

import contextlib
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import emulator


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
        table = (emulator.PROJECT / "partitions.txt").read_text()
        self.assertIn(f"scene, data, 0x40, {emulator.SCENE_OFFSET:#x}", table)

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

    def test_the_whole_command(self):
        self.build({"0x0": ("boot", b"BOOT")})
        tool = self.qemu("image = [a for a in sys.argv if a.startswith('file=')][0][5:].split(',')[0]\n"
                         f"scene = open(image, 'rb').read()[{emulator.SCENE_OFFSET}]\n"
                         "print('CHECK', scene, 'PASS' if scene != 2 else 'FAIL because')")
        out = io.StringIO()
        words = ["--build", str(self.base), "--no-build", "--qemu", str(tool)]
        with contextlib.redirect_stdout(out):
            self.assertEqual(emulator.main([*words, "--only", "app-stack,newer-storage"]), 0)
            self.assertEqual(emulator.main(words), 1)
        self.assertIn("FAIL restart-loop", out.getvalue())
        self.assertIn(f"{len(emulator.CHECKS) - 1} of {len(emulator.CHECKS)} checks passed", out.getvalue())
        for wrong in ([*words, "--only", "nothing"], ["--build", str(self.base), "--qemu", "/no/qemu"],
                      ["--build", str(self.base), "--qemu", str(tool)]):
            with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                emulator.main(wrong)
        with self.assertRaisesRegex(ValueError, "outside the source"):
            emulator.build(self.base, emulator.ROOT / "x", self.base / "log")

    def test_finding_qemu(self):
        folder = self.base / "tools/qemu-xtensa/v2/qemu/bin"
        folder.mkdir(parents=True)
        (folder / "qemu-system-xtensa").write_text("")
        self.assertEqual(emulator.find_qemu("/given"), Path("/given"))
        found = emulator.find_qemu(tools=self.base)
        self.assertEqual(found.name, "qemu-system-xtensa")


if __name__ == "__main__":
    unittest.main()
