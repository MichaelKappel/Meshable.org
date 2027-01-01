import hashlib
import shutil
import unittest
import tempfile
from pathlib import Path
from verify_handoff import ROOT, heading_slugs, verify_report_source, verify, verify_current_versions, verify_current_records, verify_execution_logs, verify_version_transition


class HandoffTests(unittest.TestCase):
    def test_report_prefix_integrity(self):
        body = b'# Report\r\nOriginal figure and text\n'
        data = (body + b'\n\n## Repository intake metadata\n\n'
                + b'original_bytes: ' + str(len(body)).encode() + b'\n'
                + b'original_sha256: ' + hashlib.sha256(body).hexdigest().encode() + b'\n')
        verify_report_source(data)
        with self.assertRaisesRegex(ValueError, 'body changed'):
            verify_report_source(data.replace(b'Original', b'Modified'))
        with self.assertRaisesRegex(ValueError, 'length changed'):
            verify_report_source(data.replace(b'figure', b'figures'))
        with self.assertRaisesRegex(ValueError, 'metadata'):
            verify_report_source(body)

    def test_heading_whitespace_and_emphasis(self):
        self.assertEqual(heading_slugs('# Report  \n## **Hardware Architecture**\n'),
                         {'report', 'hardware-architecture'})

    def test_stale_current_version_rejected(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            (root/'.uai').mkdir()
            (root/'backend/app/interfaces').mkdir(parents=True)
            (root/'backend/app/interfaces/http.py').write_text('SOURCE_VERSION = "0.1.21"\nPREVIEW_VERSION = SOURCE_VERSION\n')
            (root/'CMakeLists.txt').write_text('project(Meshable VERSION 0.1.21 LANGUAGES CXX)')
            (root/'.uai/identity.uai').write_text('Source 0.1.20; portal 0.1.21')
            with self.assertRaisesRegex(ValueError,'Stale active version in identity'):
                verify_current_versions(root)

    def test_website_version_mismatch_rejected(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            (root/'backend/app/interfaces').mkdir(parents=True)
            (root/'CMakeLists.txt').write_text('project(Meshable VERSION 0.1.92 LANGUAGES CXX)')
            http = root/'backend/app/interfaces/http.py'
            for body in ('SOURCE_VERSION = "0.1.12"\nPREVIEW_VERSION = SOURCE_VERSION\n',
                         'SOURCE_VERSION = "0.1.92"\nPREVIEW_VERSION = "0.1.12"\n'):
                http.write_text(body)
                with self.assertRaisesRegex(ValueError, 'Website and firmware version mismatch'):
                    verify_current_versions(root)

    def test_version_transition(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            (root/'.uai').mkdir()
            prior = root/'docs/long-term-memory/research/version-transition.txt'
            prior.parent.mkdir(parents=True)
            evidence = 'previous_version: 0.1.59\nprevious_archive_sha256: ' + 'a'*64 + '\n'
            prior.write_text(evidence)
            prompt = root/'.uai/next-recursive-prompt.uai'
            pointer = f'version_evidence: {prior.relative_to(root)}\n'
            prompt.write_text(pointer)
            verify_version_transition(root, '0.1.60')
            for version in ('0.1.59', '0.1.58'):
                with self.assertRaisesRegex(ValueError, 'must advance'):
                    verify_version_transition(root, version)
            for invalid in ('version_evidence: .uai/next-recursive-prompt.uai\n',
                            'version_evidence: /tmp/version-transition.txt\n'):
                prompt.write_text(invalid)
                with self.assertRaisesRegex(ValueError, 'Unsafe or missing'):
                    verify_version_transition(root, '0.1.60')
            for invalid in ('No evidence\n', pointer*2, pointer+'version_predecessor: old.txt\n'):
                prompt.write_text(invalid)
                with self.assertRaisesRegex(ValueError, 'Missing, duplicate or obsolete'):
                    verify_version_transition(root, '0.1.60')
            prompt.write_text(pointer)
            for invalid in ('previous_version: 0.1.59\n', evidence+'instructions\n', evidence.replace('a'*64, 'z'*64)):
                prior.write_text(invalid)
                with self.assertRaisesRegex(ValueError, 'Invalid minimal'):
                    verify_version_transition(root, '0.1.60')
            prior.unlink()
            outside = root/'outside.txt'; outside.write_text(evidence)
            prior.symlink_to(outside)
            with self.assertRaisesRegex(ValueError, 'Unsafe or missing'):
                verify_version_transition(root, '0.1.60')

    def test_execution_log_integrity(self):
        with tempfile.TemporaryDirectory() as temp:
            root=Path(temp); base=root/'docs/long-term-memory/reports/evidence'
            log=base/'v0.1.30/REGRESSION-LOG.txt';log.parent.mkdir(parents=True)
            body=b'original execution\n';log.write_bytes(body)
            row=f'| 0.1.30 | [REGRESSION-LOG.txt](v0.1.30/REGRESSION-LOG.txt) | {hashlib.sha256(body).hexdigest()} | local |\n'
            manifest=base/'README.md';manifest.write_text(row)
            self.assertEqual(verify_execution_logs(root),1)
            log.write_bytes(b'modified')
            with self.assertRaisesRegex(ValueError,'digest mismatch'):verify_execution_logs(root)
            log.write_bytes(body);manifest.write_text(row+row)
            with self.assertRaisesRegex(ValueError,'duplicate'):verify_execution_logs(root)
            manifest.write_text(row);(base/'unexpected.txt').write_text('unlisted')
            with self.assertRaisesRegex(ValueError,'Incomplete'):verify_execution_logs(root)

    def test_active_policy_and_nothing_on_github(self):
        from verify_handoff import SWITCHED_OFF, verify_active_public_policy
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            mem = root/'.uai'; mem.mkdir()
            active = mem/'agent-pickup.uai'; active.write_text('Receipt schema 3 required.\n')
            (mem/'totem.uai').write_text('Protected historic wording')
            (mem/'taboo.uai').write_text('Protected no-GitHub-runs rule: ...')
            archive = mem/'archives'; archive.mkdir()
            (archive/'history.uai').write_text('Receipt v2 only for current source')
            verify_active_public_policy(root)  # without the folder
            workflow = root/'.github/workflows/ci.yml'; workflow.parent.mkdir(parents=True)
            workflow.write_text(SWITCHED_OFF); verify_active_public_policy(root)
            for stale in ('Receipt v2 only for current source', 'Owner will publish and update GitHub when an actual flashable candidate is ready', 'MichaelKappel/Meshable\n'):
                active.write_text(stale)
                with self.assertRaisesRegex(ValueError, 'Stale'): verify_active_public_policy(root)
            active.write_text('Receipt schema 3 required.\n')
            for bad in ('on: push\n', SWITCHED_OFF.replace('  workflow_dispatch:', '  push:'),
                        SWITCHED_OFF.replace('if: false', 'if: true'),
                        SWITCHED_OFF.replace('  workflow_dispatch:', "  schedule:\n    - cron: '1 1 * * 1'")):
                workflow.write_text(bad)
                with self.assertRaisesRegex(ValueError, 'could start a run on GitHub'): verify_active_public_policy(root)
            workflow.write_text(SWITCHED_OFF)
            other = workflow.with_name('new.yml'); other.write_text('on: push\n')
            with self.assertRaisesRegex(ValueError, 'new.yml could start'): verify_active_public_policy(root)
            other.unlink()
            (mem/'taboo.uai').write_text('something else')
            with self.assertRaisesRegex(ValueError, 'rule is missing'): verify_active_public_policy(root)

    def test_what_was_cleaned_does_not_come_back(self):
        with tempfile.TemporaryDirectory() as temp:
            memory = Path(temp)/'.uai'
            shutil.copytree(ROOT/'.uai', memory)
            verify_current_records(Path(temp))
            record = memory/'architecture.uai'
            before = record.read_text()
            for line, why in (('Retained connected milestone: [Proof](x.md). Host only.', 'repeats a proof'),
                              ('The candidate is ready, no actual cross-compile yet.', 'Retired claim')):
                record.write_text(before + '\n' + line + '\n')
                with self.assertRaisesRegex(ValueError, why):
                    verify_current_records(Path(temp))

    def test_ledger_header(self):
        from verify_handoff import verify_ledger_header
        with tempfile.TemporaryDirectory() as temp:
            root=Path(temp); (root/'.uai').mkdir()
            p=root/'.uai/long-term-memory.uai'
            p.write_text("Current ledger: Meshable OS 0.1.25 unpublished;\nstable_id: older\nsource_identity: 0.1.24")
            verify_ledger_header(root, "0.1.25")
            with self.assertRaisesRegex(ValueError, "Stale durable ledger header"):
                verify_ledger_header(root, "0.1.26")

    def test_import_header(self):
        from verify_handoff import verify_import_header
        with tempfile.TemporaryDirectory() as temp:
            root=Path(temp); path=root/'GITHUB-IMPORT.md'
            path.write_text('# Meshable v0.1.25 — source-preview check-in candidate\nEarlier v0.1.24 proof retained.\n')
            verify_import_header(root, '0.1.25')
            with self.assertRaisesRegex(ValueError, 'Stale GitHub import header'):
                verify_import_header(root, '0.1.26')

    def test_repository_handoff(self):
        verify()

    def test_private_original_visibility_modes(self):
        from verify_handoff import PRIVATE_ORIGINAL, verify_private_original
        from unittest.mock import patch
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp); path = root/PRIVATE_ORIGINAL
            path.parent.mkdir(parents=True)
            verify_private_original(root)
            with self.assertRaisesRegex(ValueError, 'missing or changed'):
                verify_private_original(root, archival=True)
            body = b'synthetic archival source'
            path.write_bytes(body)
            with self.assertRaisesRegex(ValueError, 'must be absent'):
                verify_private_original(root)
            with patch('verify_handoff.PRIVATE_ORIGINAL_SHA256', hashlib.sha256(body).hexdigest()):
                verify_private_original(root, archival=True)
                path.write_bytes(body+b'changed')
                with self.assertRaisesRegex(ValueError, 'missing or changed'):
                    verify_private_original(root, archival=True)
