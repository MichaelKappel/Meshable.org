"""The owner's research reports stay the received bytes, whichever batch they came with."""
import shutil
import tempfile
import unittest
from pathlib import Path

import batch_research
import hardware_research
import native_research
import places_research
import research_originals
import returned_research
import ui_research
import variant_research
from package import ROOT, SECRET_PATTERN
from research_originals import reviewed_image_false_positive

# What checks it, its reports, and an ID of its table that must not get lost.
TABLES = ((batch_research, batch_research.verify_batch, 10, 'A10'),
          (places_research, places_research.verify_places, 3, 'P02'),
          (variant_research, variant_research.verify_variants, 2, 'V02'),
          (research_originals, research_originals.verify_originals, 8, 'R04'))
# Findings of the secret scan inside pictures of each corpus.
FINDINGS = ((batch_research, 7), (hardware_research, 5), (native_research, 4), (places_research, 0),
            (research_originals, 1), (returned_research, 3), (ui_research, 1), (variant_research, 4))


class KeptReportsTests(unittest.TestCase):
    def corpus(self, module):
        intake = getattr(module, 'INTAKE', None) or module.MANIFEST
        folder = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, folder)
        shutil.copytree(ROOT/module.RAW, folder/module.RAW, copy_function=shutil.copyfile)
        shutil.copyfile(ROOT/intake, folder/intake)
        return folder, folder/intake

    def test_the_reports_are_the_received_bytes(self):
        for module, verify, count, _ in TABLES:
            with self.subTest(module.__name__):
                self.assertEqual(len(verify(ROOT)), count)

    def test_a_changed_an_extra_and_an_unlisted_report_are_refused(self):
        for module, verify, _, ident in TABLES:
            with self.subTest(module.__name__):
                folder, intake = self.corpus(module)
                verify(folder)
                report = min((folder/module.RAW).iterdir())
                data = report.read_bytes()
                report.write_bytes(data.replace(b'\n', b'\r\n', 1))
                with self.assertRaisesRegex(ValueError, 'bytes changed'):
                    verify(folder)
                report.write_bytes(data)
                extra = folder/module.RAW/'extra.md'
                extra.write_text('x')
                with self.assertRaisesRegex(ValueError, 'inventory'):
                    verify(folder)
                extra.unlink()
                text = intake.read_text(encoding='utf-8')
                intake.write_text(text.replace(f'| {ident} |', '| X9 |'), encoding='utf-8')
                with self.assertRaises(ValueError):
                    verify(folder)

    def test_only_reviewed_pictures_pass_the_secret_scan(self):
        # A real-looking key in text stays blocked wherever it stands.
        fake = b'tok' + b'en = "abcdefghijk"\n'  # split so the source itself is not a match
        key = SECRET_PATTERN.search(fake)
        for module, expected in FINDINGS:
            with self.subTest(module.__name__):
                found = 0
                for path in sorted((ROOT/module.RAW).iterdir()):
                    where, data = path.relative_to(ROOT), path.read_bytes()
                    for match in SECRET_PATTERN.finditer(data):
                        found += 1
                        self.assertTrue(reviewed_image_false_positive(where, data, match), path.name)
                        self.assertFalse(reviewed_image_false_positive(where, data+b'x', match))
                        self.assertFalse(reviewed_image_false_positive(Path('docs')/path.name, data, match))
                    self.assertFalse(reviewed_image_false_positive(where, fake, key))
                self.assertEqual(found, expected)


if __name__ == '__main__':
    unittest.main()
