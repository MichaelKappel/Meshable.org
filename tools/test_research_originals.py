import unittest

from package import ROOT, check_file
from research_originals import verify_originals


class ResearchOriginalTests(unittest.TestCase):
    def test_the_packager_takes_the_exact_originals(self):
        for path in verify_originals(ROOT):
            self.assertEqual(check_file(path), path.read_bytes())
