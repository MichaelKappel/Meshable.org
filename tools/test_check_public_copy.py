"""The comparison of the public repository with a ZIP, on repositories made here."""
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from zipfile import ZipFile

sys.path.insert(0, str(Path(__file__).resolve().parent))
import check_public_copy as tool
from verify_handoff import SWITCHED_OFF

CMAKE = "project(Meshable VERSION 0.1.300 LANGUAGES CXX)\n"
FILES = {"CMakeLists.txt": CMAKE, "a/b.txt": "one\r\ntwo\n",
         ".github/workflows/ci.yml": SWITCHED_OFF}


@unittest.skipIf(not tool.subprocess.run(["git", "--version"], capture_output=True).returncode == 0,
                 "needs Git")
class PublicCopy(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)
        self.root = Path(self.folder.name)
        self.zip = self.root / "new.zip"
        with ZipFile(self.zip, "w") as z:
            for name, text in FILES.items():
                z.writestr(name, text)
        self.repository = self.root / "repository"
        self.repository.mkdir()
        self.git("init", "-q", "-b", "main")

    def git(self, *words):
        env = {**os.environ, "GIT_CONFIG_GLOBAL": os.devnull, "GIT_CONFIG_SYSTEM": os.devnull,
               **{f"GIT_{who}_{what}": "test@localhost" for who in ("AUTHOR", "COMMITTER")
                  for what in ("NAME", "EMAIL")}}
        subprocess.run(["git", *words], cwd=self.repository, env=env, check=True)

    def check_in(self, files):
        for name, text in files.items():
            path = self.repository / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(text.encode())
        self.git("add", "-A")
        self.git("commit", "-q", "-m", "a check-in")

    def said(self):
        lines = []
        result = tool.check(self.zip, self.repository, lines.append)
        return result, "\n".join(lines)

    def test_the_same(self):
        self.check_in(FILES)
        good, text = self.said()
        self.assertTrue(good, text)
        self.assertIn("Repository: v0.1.300", text)
        self.assertIn("a check-in", text)
        self.assertIn("3 delivered files: all there, unchanged.", text)

    def test_leftovers_are_named_but_no_fault(self):
        self.check_in({**FILES, "old/audio.txt": "gone since long"})
        good, text = self.said()
        self.assertTrue(good)
        self.assertIn("Left behind by older versions: 1\n  old/audio.txt", text)

    def test_what_is_missing_or_different(self):
        self.check_in({"CMakeLists.txt": CMAKE, "a/b.txt": "one\ntwo\n"})
        good, text = self.said()
        self.assertFalse(good)
        self.assertIn("Missing in the repository: 1\n  .github/workflows/ci.yml", text)
        self.assertIn("Different from the ZIP: 1\n  a/b.txt", text)  # line ends count
        self.assertIn("not the same", text)

    def test_nothing_may_start_on_github(self):
        self.check_in({**FILES, ".github/workflows/old.yml": "on: push\n"})
        good, text = self.said()
        self.assertFalse(good)
        self.assertIn("Could start a run on GitHub: 1\n  old.yml", text)

    def test_long_lists_are_cut(self):
        lines = []
        tool.named("Missing", [f"f{i}" for i in range(30)], lines.append)
        self.assertEqual(lines[0], "Missing: 30")
        self.assertEqual(lines[-1], "  and 10 more")
        self.assertEqual(len(lines), 22)

    def test_no_repository(self):
        with self.assertRaisesRegex(tool.Failed, "could not be read"):
            tool.check(self.zip, self.root / "nowhere", lambda line: None)


if __name__ == "__main__":
    unittest.main()
