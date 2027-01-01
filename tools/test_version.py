"""tools/version.py: one version, every literal copy kept equal, a safe bump."""
import re
import shutil
import tempfile
import unittest
from pathlib import Path

import version as v


class VersionTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        paths = [p for p, _, _ in v.COPIES] + [v.TUPLE[0]] + [f".uai/{n}.uai" for n in v.MEMORY]
        for rel in set(paths):
            (self.root / rel).parent.mkdir(parents=True, exist_ok=True)
            shutil.copy(v.ROOT / rel, self.root / rel)
        (self.root / v.TRANSITION).parent.mkdir(parents=True, exist_ok=True)

    def tearDown(self):
        self.temp.cleanup()

    def test_the_tree_agrees(self):
        self.assertEqual(v.mismatches(), [])
        self.assertRegex(v.project_version(), r"^\d+\.\d+\.\d+$")
        self.assertEqual(v.revision("0.1.239"), "v239")

    def test_set_changes_every_copy(self):
        old = v.project_version(self.root)
        major, minor, patch = map(int, old.split("."))
        new = f"{major}.{minor}.{patch + 1}"
        self.assertEqual(v.set_version(new, "a" * 64, self.root), old)
        self.assertEqual(v.project_version(self.root), new)
        self.assertEqual(v.mismatches(self.root), [])
        header = (self.root / v.TUPLE[0]).read_text()
        self.assertIn(f"firmware_version{{{major}, {minor}, {patch + 1}}}", header)
        for name in v.MEMORY:
            self.assertNotIn(old, (self.root / f".uai/{name}.uai").read_text())
        self.assertEqual((self.root / v.TRANSITION).read_text(),
                         f"previous_version: {old}\nprevious_archive_sha256: {'a' * 64}\n")

    def test_the_past_stays_with_its_version(self):
        text = ("Source 0.1.9; portal 0.1.9.\n- **v0.1.9** (2026-12-30, x): what it did.\n"
                "v0.1.9 (2026-12-30) was delivered.\nsource_identity: v0.1.9 workspace\nnot 0.1.90\n")
        self.assertEqual(v.quoted(text, "0.1.9", "0.1.10"),
                         "Source 0.1.10; portal 0.1.10.\n- **v9** (2026-12-30, x): what it did.\n"
                         "v9 (2026-12-30) was delivered.\nsource_identity: v9 workspace\nnot 0.1.90\n")

    def test_set_refuses_unsafe_bumps(self):
        old = v.project_version(self.root)
        with self.assertRaises(ValueError):
            v.set_version(old, "a" * 64, self.root)  # not newer
        with self.assertRaises(ValueError):
            v.set_version("9.9.9", "not-a-digest", self.root)
        http = self.root / "backend/app/interfaces/http.py"
        http.write_text(re.sub(r'^SOURCE_VERSION = ".*"$', 'SOURCE_VERSION = "0.0.1"', http.read_text(), flags=re.M))
        self.assertTrue(any("http.py" in line for line in v.mismatches(self.root)))
        with self.assertRaises(ValueError):
            v.set_version("9.9.9", "a" * 64, self.root)  # copies already disagree
        self.assertEqual(v.project_version(self.root), old)  # nothing written


if __name__ == "__main__":
    unittest.main()
