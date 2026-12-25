import shutil
import tempfile
import unittest
from pathlib import Path
from ui_research import BASE, RAW, ORIGINALS, ROUTES, MANIFEST, SECTIONS, FIGURES, OWNER_HEADING
from ui_research import verify_ui_research, reviewed_ui_image_collision
from research_originals import reviewed_image_false_positive
from package import SECRET_PATTERN
from verify_handoff import heading_slugs

ROOT = Path(__file__).resolve().parents[1]
OWNERS = sorted({owner for _, owner, _, _ in ROUTES})


def copy_corpus(root):
    (root / BASE).mkdir(parents=True)
    shutil.copytree(ROOT / RAW, root / RAW)
    for name in (MANIFEST, SECTIONS, FIGURES):
        shutil.copyfile(ROOT / BASE / name, root / BASE / name)
    (root / '.uai').mkdir()
    for owner in OWNERS:
        shutil.copyfile(ROOT / '.uai' / f'{owner}.uai', root / '.uai' / f'{owner}.uai')


class UiResearchTests(unittest.TestCase):
    def test_complete_inventory_ledgers_and_routes(self):
        paths, spans, figures, routes, owners = verify_ui_research(ROOT, heading_slugs)
        self.assertEqual((len(paths), spans, figures, routes, owners), (3, 79, 33, 31, 6))

    def test_reject_original_ledger_or_manifest_change(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            copy_corpus(root)
            original = root / RAW / ORIGINALS[0][1]
            body = original.read_bytes()
            original.write_bytes(body + b'changed')
            with self.assertRaisesRegex(ValueError, 'original bytes changed'):
                verify_ui_research(root, heading_slugs)
            original.write_bytes(body)
            (root / RAW / 'extra.md').write_text('x')
            with self.assertRaisesRegex(ValueError, 'inventory mismatch'):
                verify_ui_research(root, heading_slugs)
            (root / RAW / 'extra.md').unlink()
            ledger = root / BASE / FIGURES
            ledger.write_bytes(ledger.read_bytes() + b'changed')
            with self.assertRaisesRegex(ValueError, 'ledger mismatch'):
                verify_ui_research(root, heading_slugs)

    def test_reject_route_drift(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            copy_corpus(root)
            verify_ui_research(root, heading_slugs)
            style = root / '.uai' / 'style.uai'
            text = style.read_text(encoding='utf-8')
            # A changed status in the owning record disagrees with the registry.
            style.write_text(text.replace('- **U03-MENU** (proposal)', '- **U03-MENU** (accepted-direction)'), encoding='utf-8')
            with self.assertRaisesRegex(ValueError, 'disagrees with registry'):
                verify_ui_research(root, heading_slugs)
            # A route moved outside its section is rejected.
            line = next(l for l in text.splitlines() if l.startswith('- **U03-MENU** '))
            moved = text.replace(line + '\n', '').replace(OWNER_HEADING + '\n', line + '\n' + OWNER_HEADING + '\n')
            style.write_text(moved, encoding='utf-8')
            with self.assertRaisesRegex(ValueError, 'outside its section'):
                verify_ui_research(root, heading_slugs)
            # A deleted route is missing.
            style.write_text(text.replace(line + '\n', ''), encoding='utf-8')
            with self.assertRaisesRegex(ValueError, 'missing from owning record'):
                verify_ui_research(root, heading_slugs)
            style.write_text(text, encoding='utf-8')
            manifest = root / BASE / MANIFEST
            body = manifest.read_text(encoding='utf-8')
            manifest.write_text(body.replace('| U03-TEAR | [architecture]', '| U03-TEAR | [style]'), encoding='utf-8')
            with self.assertRaisesRegex(ValueError, 'route table mismatch'):
                verify_ui_research(root, heading_slugs)

    def test_collision_exception_is_exact_digest_bound(self):
        hits = 0
        for _, name, *_ in ORIGINALS:
            rel = RAW / name
            body = (ROOT / rel).read_bytes()
            for match in SECRET_PATTERN.finditer(body):
                hits += 1
                self.assertTrue(reviewed_ui_image_collision(rel, body, match))
                self.assertTrue(reviewed_image_false_positive(rel, body, match))
                self.assertFalse(reviewed_ui_image_collision(rel, body + b'changed', match))
                self.assertFalse(reviewed_ui_image_collision(Path('docs') / name, body, match))
        self.assertEqual(hits, 1)


if __name__ == '__main__':
    unittest.main()
