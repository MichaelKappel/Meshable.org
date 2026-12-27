import shutil
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from package import SECRET_PATTERN  # noqa: E402
from places_research import INTAKE, RAW, verify_places  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]


class PlacesResearchTest(unittest.TestCase):
    def copy(self):
        folder = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, folder)
        shutil.copytree(ROOT/RAW, folder/RAW)
        shutil.copy(ROOT/INTAKE, folder/INTAKE)
        return folder

    def test_the_three_reports_are_the_received_bytes(self):
        self.assertEqual(len(verify_places(ROOT)), 3)

    def test_a_changed_an_extra_and_an_unlisted_report_are_refused(self):
        folder = self.copy()
        report = min((folder/RAW).iterdir())
        report.write_bytes(report.read_bytes()+b'\n')
        with self.assertRaisesRegex(ValueError, 'changed'):
            verify_places(folder)
        folder = self.copy()
        (folder/RAW/'extra.md').write_text('x')
        with self.assertRaisesRegex(ValueError, 'differ'):
            verify_places(folder)
        folder = self.copy()
        text = (folder/INTAKE).read_text()
        (folder/INTAKE).write_text(text.replace('| P02 |', '| P9 |'))
        with self.assertRaisesRegex(ValueError, 'table'):
            verify_places(folder)

    def test_nothing_in_them_looks_like_a_key(self):
        for report in (ROOT/RAW).iterdir():
            self.assertIsNone(SECRET_PATTERN.search(report.read_bytes()), report.name)


if __name__ == '__main__':
    unittest.main()
