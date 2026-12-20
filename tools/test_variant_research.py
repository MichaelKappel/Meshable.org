import shutil
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from variant_research import INTAKE, ORIGINALS, RAW, verify_variants  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]


class VariantResearchTest(unittest.TestCase):
    def copy(self):
        tmp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, tmp)
        shutil.copytree(ROOT/RAW, tmp/RAW)
        shutil.copy(ROOT/INTAKE, tmp/INTAKE)
        return tmp

    def test_current_intake(self):
        self.assertEqual(len(verify_variants(ROOT)), len(ORIGINALS))

    def test_changed_extra_or_unlisted_original_fails(self):
        tmp = self.copy()
        p = tmp/RAW/ORIGINALS[0][1]
        p.write_bytes(p.read_bytes().replace(b'\n', b'\r\n', 1))
        with self.assertRaisesRegex(ValueError, 'changed'):
            verify_variants(tmp)
        tmp = self.copy()
        (tmp/RAW/'extra.md').write_text('x')
        with self.assertRaisesRegex(ValueError, 'inventory'):
            verify_variants(tmp)
        tmp = self.copy()
        text = (tmp/INTAKE).read_text()
        (tmp/INTAKE).write_text(text.replace('| V02 |', '| V0X |'))
        with self.assertRaisesRegex(ValueError, 'V02'):
            verify_variants(tmp)


    def test_image_collisions_are_exact(self):
        import re
        from package import SECRET_PATTERN
        from variant_research import reviewed_variant_image_collision
        for _, name, *_ in ORIGINALS:
            rel = RAW/name
            data = (ROOT/rel).read_bytes()
            for m in SECRET_PATTERN.finditer(data):
                self.assertTrue(reviewed_variant_image_collision(rel, data, m))
        # A real-looking key in text, or the same bytes elsewhere, stays blocked.
        fake = b'tok' + b'en = "abcdefghijk"\n'  # split so the source itself is not a match
        m = SECRET_PATTERN.search(fake)
        self.assertFalse(reviewed_variant_image_collision(RAW/ORIGINALS[0][1], fake, m))
        self.assertFalse(reviewed_variant_image_collision(Path('docs/x.md'), fake, m))

if __name__ == '__main__':
    unittest.main()
