import hashlib
import tempfile
import unittest
from pathlib import Path

import sync_memory
import verify_handoff


class SyncMemoryTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        (self.root/'.uai').mkdir()
        (self.root/'docs').mkdir()
        (self.root/'docs/a.md').write_text('a')
        (self.root/'docs/b.md').write_text('b')
        self.ledger = self.root/'.uai/long-term-memory.uai'
        self.ledger.write_text(f'# ledger\n\nstable_id: x.a\npath: docs/a.md\nsha256: {"0" * 64}\nlabel: a\n\n'
                               f'stable_id: x.b\npath: docs/b.md\nsha256: {hashlib.sha256(b"b").hexdigest()}\nlabel: b\n')
        (self.root/'.uai/next-recursive-prompt.uai').write_text('next')

    def test_lists_without_writing_then_refreshes(self):
        before = self.ledger.read_text()
        self.assertEqual(sync_memory.sync(self.root), ['docs/a.md', 'HANDOFF-PROMPT.md'])
        self.assertEqual(self.ledger.read_text(), before)
        self.assertFalse((self.root/'HANDOFF-PROMPT.md').exists())
        sync_memory.sync(self.root, write=True)
        self.assertEqual(self.ledger.read_text(), before.replace('0' * 64, hashlib.sha256(b'a').hexdigest()))
        self.assertEqual((self.root/'HANDOFF-PROMPT.md').read_text(), 'next')
        self.assertEqual(sync_memory.sync(self.root), [])

    def test_a_changed_document_belongs_to_this_version(self):
        (self.root/'CMakeLists.txt').write_text('project(Meshable VERSION 0.1.9 LANGUAGES CXX)\n')
        self.ledger.write_text(self.ledger.read_text().replace('label: a\n', 'label: a\nsource_identity: v3 workspace\n')
                               .replace('label: b\n', 'label: b\nsource_identity: v4 workspace\n'))
        sync_memory.sync(self.root, write=True)
        self.assertRegex(self.ledger.read_text(), r'(?s)label: a\nsource_identity: v9 workspace\n.*label: b\nsource_identity: v4 workspace\n$')

    def test_missing_document_is_an_error(self):
        (self.root/'docs/a.md').unlink()
        with self.assertRaisesRegex(ValueError, 'missing file: docs/a.md'):
            sync_memory.sync(self.root)

    def test_the_project_is_in_step(self):
        self.assertEqual(sync_memory.sync(sync_memory.ROOT), [])


class CurrentRecordsTest(unittest.TestCase):
    """The records a new session starts from stay short and free of retired claims."""

    def check(self, name, text):
        with tempfile.TemporaryDirectory() as td:
            memory = Path(td)/'.uai'
            memory.mkdir()
            for other in verify_handoff.CURRENT_LIMITS:
                (memory/f'{other}.uai').write_text('current')
            (memory/f'{name}.uai').write_text(text)
            verify_handoff.verify_current_records(Path(td))

    def test_accepts_short_current_records(self):
        self.check('progress', 'v0.1.245 is current')

    def test_rejects_piled_up_status(self):
        for name in verify_handoff.CURRENT_LIMITS:
            with self.assertRaisesRegex(ValueError, 'too long'):
                self.check(name, 'x' * (verify_handoff.CURRENT_LIMITS[name] + 1))
        with self.assertRaisesRegex(ValueError, 'one list'):
            self.check('next-actions', 'v245 next: test it\n')

    def test_rejects_retired_claims_in_any_record(self):
        for claim in verify_handoff.RETIRED_CLAIMS:
            with self.assertRaisesRegex(ValueError, 'Retired claim'):
                self.check('stack', f'Remember: {claim}.')


if __name__ == '__main__':
    unittest.main()
