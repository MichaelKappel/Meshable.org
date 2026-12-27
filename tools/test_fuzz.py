"""The search for bad input: that it finds a planted fault, keeps the input and repeats it."""
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import fuzz

# Four checks in a row: a random change passes all of them once in four billion.
PLANTED = '''#include "targets.hpp"
static void hidden(const std::uint8_t* d, std::size_t n) {
    if (n < 4 || d[0] != 'M') return;
    if (d[1] != 0xc3) return;
    if (d[2] != 0x5e) return;
    if (d[3] == 0x91) HOLDS(n > 60);
}
static void fine(const std::uint8_t* d, std::size_t n) { HOLDS(n == 0 || d); }
static void beyond(const std::uint8_t* d, std::size_t n) {
    if (n > 5 && d[0] == 7) HOLDS(d[n] != 1);
}
static std::vector<fuzz::Bytes> seeds() { return {{'M', 1, 2, 3, 4, 5}}; }
const std::vector<fuzz::Target>& fuzz::targets() {
    static const std::vector<Target> all{{"hidden", hidden, seeds, 40}, {"fine", fine, seeds, 40},
                                         {"beyond", beyond, seeds, 40}};
    return all;
}
'''


@unittest.skipIf(sys.platform != "linux" or not shutil.which("g++"), "needs GCC on Linux")
class Search(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.folder = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.folder.cleanup)
        root = Path(cls.folder.name)
        for name in ("engine.cpp", "targets.hpp"):
            shutil.copy(fuzz.SOURCES / name, root / name)
        (root / "targets.cpp").write_text(PLANTED)
        before, fuzz.SOURCES = fuzz.SOURCES, root
        cls.addClassCleanup(setattr, fuzz, "SOURCES", before)
        cls.program = fuzz.build(root, "g++")
        cls.keep = root / "found"
        cls.keep.mkdir()

    def search(self, target, runs=200000, seed=1):
        lines = []
        good = fuzz.search(self.program, target, runs, seed, self.keep, lines.append)
        return good, "\n".join(lines)

    def test_names(self):
        self.assertEqual(fuzz.names(self.program), ["hidden", "fine", "beyond"])

    def test_it_follows_the_code_to_the_fault_and_repeats_it(self):
        good, text = self.search("hidden")
        self.assertFalse(good, text)
        self.assertIn("must hold for any input: n > 60", text)
        found = self.keep / "hidden-1.bin"
        self.assertEqual(found.read_bytes()[4:8], b"M\xc3\x5e\x91")
        self.assertIn(f"--replay {found}", text)
        again = subprocess.run([self.program, "hidden", "--replay", found], capture_output=True)
        self.assertNotEqual(again.returncode, 0)
        self.assertIn(b"must hold for any input: n > 60", again.stderr)

    def test_a_read_past_the_end_is_seen(self):
        good, text = self.search("beyond")
        self.assertFalse(good)
        self.assertIn("heap-buffer-overflow", text)

    def test_nothing_wrong(self):
        good, text = self.search("fine", runs=2000)
        self.assertTrue(good)
        self.assertIn("fine: 2000 inputs", text)
        self.assertFalse((self.keep / "fine-1.bin").exists())
        self.assertEqual(self.search("fine", runs=2000), (good, text))  # the same every time


if __name__ == "__main__":
    unittest.main()
