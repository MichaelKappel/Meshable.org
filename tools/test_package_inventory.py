import calendar
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch
from zipfile import ZipFile
import package
class SourceInventoryTests(unittest.TestCase):
    def test_no_silent_omission(self):
        with tempfile.TemporaryDirectory() as td:
            root=Path(td); (root/'docs').mkdir(); (root/'docs'/'figure.png').write_bytes(b'example')
            with patch.object(package,'ROOT',root):
                with self.assertRaisesRegex(ValueError,'Unclassified source file'):
                    list(package.source_files())
    def test_only_named_brand_assets(self):
        with tempfile.TemporaryDirectory() as td:
            root=Path(td); static=root/'backend/app/static'; static.mkdir(parents=True)
            (static/'meshable-hero.webp').write_bytes(b'example')
            with patch.object(package,'ROOT',root):
                self.assertEqual(len(list(package.source_files())),1)
                (static/'unexpected.webp').write_bytes(b'example')
                with self.assertRaisesRegex(ValueError,'Unclassified source file'):
                    list(package.source_files())

    def test_only_reviewed_creative_pdf_allowed(self):
        with tempfile.TemporaryDirectory() as td:
            root=Path(td); path=root/"docs/long-term-memory/research"; path.mkdir(parents=True)
            (path/"creative-method-source.pdf").write_bytes(b"reviewed PDF")
            with patch.object(package,"ROOT",root):
                with self.assertRaisesRegex(ValueError,"Private original"):
                    list(package.source_files())
                self.assertEqual(len(list(package.source_files(archival=True))),1)
                (path/"other.pdf").write_bytes(b"unreviewed PDF")
                with self.assertRaisesRegex(ValueError,"Unclassified source file"):
                    list(package.source_files(archival=True))

    def test_every_continent_is_packed(self):
        folder=package.ROOT/'backend/continents'
        named=package.continent_files()
        self.assertEqual(len(named),7)
        self.assertEqual({p.name for p in folder.iterdir()},{Path(name).name for name in named})

    def test_symlink_rejected(self):
        with tempfile.TemporaryDirectory() as td:
            root=Path(td); (root/'docs').mkdir(); (root/'docs'/'missing.md').symlink_to(root/'missing')
            with patch.object(package,'ROOT',root):
                with self.assertRaisesRegex(ValueError,'Unexpected symlink'):
                    list(package.source_files())

    def test_workflow_allowlist(self):
        with tempfile.TemporaryDirectory() as td:
            root=Path(td); path=root/'.github/workflows'; path.mkdir(parents=True)
            (path/'ci.yml').write_text('reviewed')
            (path/'embedded.yml').write_text('reviewed')
            with patch.object(package,'ROOT',root):
                self.assertEqual(len(list(package.source_files())),2)
                (path/'unexpected.yml').write_text('unreviewed')
                with self.assertRaisesRegex(ValueError,'Unclassified source file'):
                    list(package.source_files())

    def test_flat_github_update_exact_inventory(self):
        from zipfile import ZipFile
        with tempfile.TemporaryDirectory() as td:
            root=Path(td); source=root/'memory.uai'; web=root/'index.html'
            source.write_bytes(b'memory'); web.write_bytes(b'website')
            out=root/'out.zip'
            entries=[(source,'.uai/memory.uai'),(web,'backend/index.html')]
            with patch.object(package,'ROOT',root), patch.object(package,'public_root_entries',return_value=entries):
                package.write_github_update(out,'0.1.146')
                before=out.read_bytes()
                package.write_github_update(out,'0.1.146')
                self.assertEqual(out.read_bytes(),before)
            with ZipFile(out) as archive:
                self.assertIsNone(archive.testzip())
                self.assertEqual(set(archive.namelist()),{'.uai/memory.uai','backend/index.html'})
                self.assertEqual(archive.read('.uai/memory.uai'),b'memory')

    def test_dates_follow_content(self):
        dates = {package.entry_date(f'0.1.{n}'.encode()) for n in range(2000)}
        self.assertEqual(len(dates), 2000)
        self.assertEqual(package.entry_date(b'same'), package.entry_date(b'same'))
        self.assertTrue(all((2020, 1, 1) <= d[:3] < (2025, 1, 1) and d[5] % 2 == 0 for d in dates))

    @unittest.skipUnless(shutil.which('git'), 'needs git')
    def test_git_sees_a_change_that_keeps_the_size(self):
        """Unpacking a new ZIP over a checkout must not hide changed files.

        Git compares date and size first (all it has on Windows), so up to
        v0.1.244 a new version number in a file of the same length was missed.
        """
        def git(*args):
            return subprocess.run(['git', '-c', 'core.trustctime=false', '-c', 'core.checkStat=minimal',
                                   '-c', 'user.name=t', '-c', 'user.email=t@example.invalid', *args],
                                  cwd=work, check=True, capture_output=True, text=True, env=env).stdout
        # Nobody's own git settings: signing commits, for one, needs a key.
        env = {**os.environ, 'GIT_CONFIG_NOSYSTEM': '1', 'GIT_CONFIG_GLOBAL': os.devnull}
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)/'source'; work = Path(td)/'work'; root.mkdir(); work.mkdir()
            git('init', '-q')
            for version in ('0.1.244', '0.1.245'):
                (root/'pickup.uai').write_text(f'version {version}'); (root/'same.uai').write_text('no change')
                with patch.object(package, 'ROOT', root):
                    package.write_zip(Path(td)/'out.zip', [(root/n, n) for n in ('pickup.uai', 'same.uai')])
                with ZipFile(Path(td)/'out.zip') as archive:
                    for info in archive.infolist():
                        archive.extract(info, work)
                        when = calendar.timegm((*info.date_time, 0, 0, 0))
                        os.utime(work/info.filename, (when, when))
                changed = git('status', '--porcelain').split()[1::2]
                git('add', '-A'); git('commit', '-qm', version)
            self.assertEqual(changed, ['pickup.uai'])
            self.assertEqual(git('show', 'HEAD:pickup.uai'), 'version 0.1.245')

    def test_public_root_admission_and_rejections(self):
        with tempfile.TemporaryDirectory() as td:
            root=Path(td)
            required=['AGENTS.md','README.md','CMakeLists.txt','HANDOFF-PROMPT.md',
                '.uai/index.uai','.uai/totem.uai','.uai/taboo.uai','.uai/talisman.uai',
                'backend/DEPLOYMENT-ID.txt','docs/long-term-memory/index.md','.htaccess','passenger_wsgi.py']
            def put(name,data):
                p=root/name; p.parent.mkdir(parents=True,exist_ok=True); p.write_bytes(data); return p
            for name in required: put(name,package.ROOT_APACHE_RULE if name=='.htaccess' else b'synthetic')
            with patch.object(package,'ROOT',root):
                self.assertEqual(len(package.public_root_entries()),len(required))
                for name,data,error in [
                    ('.uai/deployment-local.uai',b'private','Restricted path'),
                    ('docs/archive.txt',b'PK\x03\x04nested','Nested ZIP'),
                    ('backend/admin-access.txt',b'synthetic runtime record','Restricted path'),
                    ('backend/query-reviewed.txt',b'synthetic review marker','Restricted path'),
                    ('backend/admin-access.private',b'synthetic runtime record','Restricted path'),
                    ('docs/other.PRIVATE.bak',b'synthetic backup','Restricted path'),
                    ('backend/.htaccess',b'Unreviewed local directives','Unreviewed Apache configuration'),
                    ('docs/meshable-diagnostics/sample.txt',b'synthetic runtime directory','Restricted path'),
                    ('docs/.access-synthetic.txt',b'synthetic temporary state','Restricted path'),
                    ('backend/meshable-probe-synthetic.txt',b'harmless probe','Restricted path'),
                    ('docs/credential.txt',b'gh' + b'p_' + b'a'*36,'Potential credential'),
                    ('agent-file-handoff/Content/new.md',b'pending','Unprocessed intake'),
                    ('docs/long-term-memory/research/creative-method-source.pdf',b'private','Private original'),
                    ('Meshable/README.md',b'old tree','Unclassified'),
                    ('docs/Long-Term-Memory/a.md',b'collision','Case-colliding'),
                ]:
                    p=put(name,data)
                    with self.assertRaisesRegex(ValueError,error): package.public_root_entries()
                    p.unlink()
                (root/'AGENTS.md').unlink()
                with self.assertRaisesRegex(ValueError,'Missing required'): package.public_root_entries()

    def test_only_reviewed_native_config_script_allowed(self):
        with tempfile.TemporaryDirectory() as td:
            root=Path(td); path=root/'firmware/tests'; path.mkdir(parents=True)
            (path/'check_native_config.cmake').write_text('reviewed host-only test')
            with patch.object(package,'ROOT',root):
                self.assertEqual(len(list(package.source_files())),1)
                (path/'other.cmake').write_text('unreviewed')
                with self.assertRaisesRegex(ValueError,'Unclassified source file'):
                    list(package.source_files())

class StagedInventoryTests(unittest.TestCase):
    def test_actual_git_index_is_screened(self):
        import subprocess
        for fmt in ('sha1', 'sha256'):
            with self.subTest(fmt=fmt), tempfile.TemporaryDirectory() as td:
                root = Path(td)
                def git(*args, data=None):
                    return subprocess.check_output(['git', *args], cwd=root, input=data)
                git('init', '-q', '--object-format='+fmt)
                path = root/'report with spaces.md'
                path.write_bytes(b'first reviewed content\r\n')
                git('add', '--', path.name)
                entries = [(path, path.name)]
                with patch.object(package, 'ROOT', root):
                    package.verify_staged_inventory(entries)
                    path.write_bytes(b'second reviewed content\n')
                    with self.assertRaisesRegex(ValueError, 'Staged bytes differ'):
                        package.verify_staged_inventory(entries)
                    git('add', '--', path.name)
                    package.verify_staged_inventory(entries)
                    extra = root/'extra.md'; extra.write_text('extra')
                    git('add', '--', extra.name)
                    with self.assertRaisesRegex(ValueError, 'Tracked paths differ'):
                        package.verify_staged_inventory(entries)
                    git('rm', '--cached', '--', extra.name)
                    oid = git('hash-object', str(path)).strip().decode()
                    empty = root/'empty.md'; empty.touch()
                    git('add', '-N', '--', empty.name)
                    with self.assertRaisesRegex(ValueError, 'intent-to-add'):
                        package.verify_staged_inventory(entries+[(empty,empty.name)])
                    git('add', '--', empty.name)
                    package.verify_staged_inventory(entries+[(empty,empty.name)])
                    git('rm', '--cached', '--', empty.name)
                    git('update-index', '--cacheinfo', '120000', oid, path.name)
                    with self.assertRaisesRegex(ValueError, 'Nonregular or unmerged'):
                        package.verify_staged_inventory(entries)
                    git('update-index', '--force-remove', '--', path.name)
                    git('update-index', '--index-info', data=f'100644 {oid} 1\t{path.name}\n'.encode())
                    with self.assertRaisesRegex(ValueError, 'Nonregular or unmerged'):
                        package.verify_staged_inventory(entries)

class WebsiteArchiveIdentityTests(unittest.TestCase):
    def test_archive_requires_exact_manifest_and_bytes(self):
        import hashlib, json
        from zipfile import ZipFile
        expected = {'schema': 1, 'project_version': '0.1.107', 'build_id': 'synthetic',
                    'files': {'app/static/site.css': hashlib.sha256(b'new').hexdigest()}}
        with tempfile.TemporaryDirectory() as td:
            archive = Path(td)/'web.zip'
            def write(data, extra=False):
                with ZipFile(archive, 'w') as z:
                    z.writestr('DEPLOYMENT-ID.txt', json.dumps(expected))
                    z.writestr('app/static/site.css', data)
                    if extra: z.writestr('old.css', b'old')
            write(b'new'); package.verify_website_archive(archive, expected, exact=True)
            write(b'old')
            with self.assertRaisesRegex(ValueError, 'bytes mismatch'):
                package.verify_website_archive(archive, expected, exact=True)
            write(b'new', extra=True)
            with self.assertRaisesRegex(ValueError, 'inventory mismatch'):
                package.verify_website_archive(archive, expected, exact=True)

class RootDocumentationTests(unittest.TestCase):
    def test_real_templates_version_and_matching_documents(self):
        import re
        version = re.search(r'project\(Meshable VERSION ([0-9.]+) ', (package.ROOT/'CMakeLists.txt').read_text())[1]
        documents = package.project_documents(version)
        self.assertIn(f'Project version: {version}'.encode(), documents['README.md'])
        self.assertEqual(documents['LICENSE'], (package.ROOT/'LICENSE').read_bytes())
        self.assertNotIn(b'@PROJECT_VERSION@', documents['README.md'])
        payload = dict(documents)
        for path, name in package.source_files():
            payload['Meshable/'+name.removeprefix('meshable-os/')] = b''
        for path, name in package.web_files():
            payload['Meshable-Web/'+name] = b''
        package.verify_project_documents(payload, version)
        with self.assertRaisesRegex(ValueError, 'Root documentation mismatch'):
            major, minor, patch_number = version.split('.')
            package.verify_project_documents(payload, f'{major}.{minor}.{int(patch_number)+1}')
        del payload['Meshable/LICENSING.md']
        with self.assertRaisesRegex(ValueError, 'Missing root documentation destination'):
            package.verify_project_documents(payload, version)

    def test_source_review_documents_match_complete_docs(self):
        import public_review
        version, payload = public_review.payload()
        self.assertEqual({name: payload[name] for name in package.project_documents(version)}, package.project_documents(version))
        self.assertIn('SOURCE-REVIEW.md', payload)
        for tool in ('native_build_host.py', 'inspect_native_artifacts.py', 'check_mbedcrypto_host_primitives.py', 'check_sealed_workspace_oracle.py', 'inspect_checkpoint.py', 'check_checkpoint_oracle.py', 'review_native_linkage.py', 'hosted_update_preflight.py', 'package.py'):
            self.assertIn('Meshable/tools/'+tool, payload)
        self.assertNotIn('Meshable/.uai/totem.uai', payload)


class PublicCheckoutSummaryTests(unittest.TestCase):
    def test_failure_is_redacted_and_fail_closed(self):
        from contextlib import redirect_stdout
        import io
        out = io.StringIO()
        with patch.object(package,'public_root_entries',side_effect=ValueError('sensitive synthetic detail')), redirect_stdout(out):
            with self.assertRaises(SystemExit) as error: package.screen_public_checkout(ci_summary=True)
            self.assertEqual(error.exception.code,1)
        self.assertEqual(out.getvalue(),'PUBLIC_ROOT_FAIL stage=inventory_and_content\n')
        with patch.object(package,'public_root_entries',side_effect=ValueError('local detail')):
            with self.assertRaisesRegex(ValueError,'local detail'): package.screen_public_checkout()

    def test_ci_summary_does_not_skip_staged_gate(self):
        from contextlib import redirect_stdout
        import io
        out=io.StringIO()
        entries=[(Path('harmless'),'harmless')]
        with patch.object(package,'public_root_entries',return_value=entries), patch.object(package,'verify_staged_inventory',side_effect=ValueError('sensitive staged detail')) as gate, redirect_stdout(out):
            with self.assertRaises(SystemExit): package.screen_public_checkout(ci_summary=True)
            gate.assert_called_once_with(entries)
        self.assertEqual(out.getvalue(),'PUBLIC_ROOT_PASS stage=inventory_and_content\nPUBLIC_ROOT_FAIL stage=staged_blob_identity\n')
