import shutil
import tempfile
import unittest
from pathlib import Path
from native_research import BASE, RAW, ORIGINALS, verify_native_research

ROOT = Path(__file__).resolve().parents[1]


class NativeResearchTests(unittest.TestCase):
    def test_complete_original_and_index_inventory(self):
        paths, spans, figures = verify_native_research(ROOT)
        self.assertEqual((len(paths), spans, figures), (12, 451, 29))

    def test_reject_original_or_ledger_modification(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            (root / BASE).mkdir(parents=True)
            shutil.copytree(ROOT / RAW, root / RAW)
            for name in ('native-research-intake.md', 'native-research-sections.txt', 'native-research-figures.txt'):
                shutil.copyfile(ROOT / BASE / name, root / BASE / name)
            original = root / RAW / ORIGINALS[0][1]
            body = original.read_bytes()
            original.write_bytes(body + b'changed')
            with self.assertRaisesRegex(ValueError, 'original bytes changed'):
                verify_native_research(root)
            original.write_bytes(body)
            ledger = root / BASE / 'native-research-sections.txt'
            ledger.write_bytes(ledger.read_bytes() + b'changed')
            with self.assertRaisesRegex(ValueError, 'ledger mismatch'):
                verify_native_research(root)
