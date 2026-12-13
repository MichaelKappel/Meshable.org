import re
import shutil
import tempfile
import unittest
from pathlib import Path
from research_routes import verify_routes, REQUIRED
from verify_handoff import ROOT, heading_slugs

class ResearchRoutesTests(unittest.TestCase):
    def test_complete(self):
        self.assertEqual(verify_routes(ROOT, heading_slugs), (sum(map(len, REQUIRED.values())), len(REQUIRED)))

    def test_reject_removed_duplicate_wrong_report_or_disposition(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            shutil.copytree(ROOT/'.uai', root/'.uai')
            research = root/'docs/long-term-memory/research'
            shutil.copytree(ROOT/'docs/long-term-memory/research', research)
            p = root/'.uai/style.uai'
            source = p.read_text()
            line = next(l for l in source.splitlines() if l.startswith('- **R01-HUB**'))
            wrong_state = re.sub(r'\*\*R01-HUB\*\* \([^)]+\)', '**R01-HUB** (open)', line)
            if wrong_state == line:
                wrong_state = line.replace('**R01-HUB** (open)', '**R01-HUB** (proposal)')
            for edited in (source.replace(line, ''), source+'\n'+line+'\n', source.replace('Meshable%20OS%20Handheld%20UI%20Design.md','Meshable%20OS%20Security%20Architecture.md'), source.replace('recommended-meshable-os-information-architecture','not-a-section'), source.replace(line, wrong_state)):
                self.assertNotEqual(edited, source, 'Fixture mutation must change source')
                p.write_text(edited)
                with self.assertRaises(ValueError):
                    verify_routes(root, heading_slugs)
            p.write_text(source)
            verify_routes(root, heading_slugs)
