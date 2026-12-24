import hashlib
import json
from pathlib import Path
import subprocess
import tempfile
import unittest
from zipfile import ZipFile, ZipInfo
from review_public_overlay import plan, read_review, sha, MANIFEST, WORKFLOW


class OverlayReviewTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.base = Path(self.temp.name)
        self.repo = self.base/'repo'; self.repo.mkdir()
        self.archive = self.base/'review.zip'
        self.git('init', '-q')
        self.git('config', 'user.name', 'Synthetic tester')
        self.git('config', 'user.email', 'tester@example.invalid')
        self.git('config', 'commit.gpgsign', 'false')  # the developer's own settings do not apply
        self.put('Meshable/CMakeLists.txt', b'project(Meshable VERSION 0.1.1 LANGUAGES CXX)\n')
        self.put('Meshable-Web/app/interfaces/http.py', b'SOURCE_VERSION = "0.1.0"\n')
        self.put('LICENSE', b'license\n')
        self.put('Meshable/.uai/example.uai', b'publicly tracked synthetic residual\n')
        self.git('add', '.'); self.git('commit', '-qm', 'synthetic base')
        self.files = {'README.md': b'Project version: 0.1.2\n', 'CONTRIBUTING.md': b'guide\n', 'SECURITY.md': b'security\n', 'LICENSE': b'license\n', 'SOURCE-REVIEW.md': b'review only\n', WORKFLOW: b'manual proposal\n',
                      'Meshable/CMakeLists.txt': b'project(Meshable VERSION 0.1.2 LANGUAGES CXX)\n'}
        for prefix in ('Meshable-Web/', 'Meshable/backend/'):
            self.files[prefix+'app/interfaces/http.py'] = b'SOURCE_VERSION = "0.1.2"\nPREVIEW_VERSION = SOURCE_VERSION\n'
            web = {'app/interfaces/http.py': sha(self.files[prefix+'app/interfaces/http.py'])}
            build = sha(json.dumps(web, sort_keys=True, separators=(',', ':')).encode('ascii'))
            self.files[prefix+'DEPLOYMENT-ID.txt'] = json.dumps({'schema':1,'project_version':'0.1.2','build_id':build,'files':web}).encode()

    def git(self, *args):
        return subprocess.check_output(['git', '-C', str(self.repo), *args], stderr=subprocess.STDOUT)

    def put(self, path, data):
        p = self.repo/path; p.parent.mkdir(parents=True, exist_ok=True); p.write_bytes(data)

    def pack(self, files=None, mode=0o100644, manifest=None):
        payload = dict(self.files if files is None else files)
        payload[MANIFEST] = manifest if manifest is not None else ''.join(f'{sha(data)}  {name}\n' for name,data in sorted(payload.items())).encode()
        with ZipFile(self.archive, 'w') as z:
            for name, data in payload.items():
                info = ZipInfo(name); info.external_attr = mode << 16
                z.writestr(info, data)
        return sha(self.archive.read_bytes())

    def test_read_only_exact_plan(self):
        digest = self.pack(); before = self.git('rev-parse', 'HEAD'); index = (self.repo/'.git/index').read_bytes()
        r = plan(self.repo, self.archive, digest)
        self.assertEqual(r['base'], {'firmware_version':'0.1.1','website_version':'0.1.0','root_readme_present':False,'root_workflow_present':False})
        self.assertEqual(r['paths']['replace'], ['Meshable-Web/app/interfaces/http.py','Meshable/CMakeLists.txt'])
        self.assertEqual(r['paths']['unchanged'], ['LICENSE'])
        self.assertIn('README.md', r['paths']['add']); self.assertIn(WORKFLOW, r['paths']['add'])
        self.assertEqual(r['paths']['retained'], ['Meshable/.uai/example.uai'])
        self.assertNotIn(MANIFEST, sum(r['paths'].values(), [])); self.assertFalse(r['publication_authorized'])
        self.assertEqual(self.git('rev-parse','HEAD'), before); self.assertEqual((self.repo/'.git/index').read_bytes(), index)
        self.assertEqual(self.git('status','--porcelain'), b'')

    def test_dirty_or_hidden_tracking_refused(self):
        d = self.pack(); self.put('untracked.txt', b'private')
        with self.assertRaisesRegex(ValueError, 'clean'): plan(self.repo,self.archive,d)
        (self.repo/'untracked.txt').unlink(); self.git('update-index','--assume-unchanged','LICENSE')
        with self.assertRaisesRegex(ValueError, 'assume-unchanged'): plan(self.repo,self.archive,d)

    def test_conflicts_symlink_case_and_directory(self):
        (self.repo/'README.md').symlink_to('LICENSE')
        self.put('security.md', b'old case'); self.put('CONTRIBUTING.md/file', b'old directory')
        self.git('add','.'); self.git('commit','-qm','conflicts')
        r=plan(self.repo,self.archive,self.pack()); self.assertEqual(r['paths']['conflict'],['CONTRIBUTING.md','README.md','SECURITY.md'])

    def test_digest_manifest_and_version_refused(self):
        d=self.pack()
        with self.assertRaisesRegex(ValueError,'SHA-256 differs'): read_review(self.archive,'0'*64)
        d=self.pack(manifest=b'wrong\n')
        with self.assertRaisesRegex(ValueError,'checksums'): read_review(self.archive,d)
        self.files['README.md']=b'Project version: 0.1.0\n'
        with self.assertRaisesRegex(ValueError,'README version'): read_review(self.archive,self.pack())

    def test_unsafe_and_private_inputs_refused(self):
        for name in ('Meshable/../escape','Meshable/.git/config','Meshable/.uai/private.uai','Meshable/docs/private.md'):
            with self.subTest(name=name):
                d=self.pack({**self.files,name:b'no'})
                with self.assertRaises(ValueError): read_review(self.archive,d)
        with self.assertRaisesRegex(ValueError,'regular'): read_review(self.archive,self.pack(mode=0o120777))

    def test_site_parity_refused(self):
        self.files['Meshable-Web/app/interfaces/http.py']=b'SOURCE_VERSION = "0.1.0"\n'
        with self.assertRaisesRegex(ValueError,'Website copies differ'): read_review(self.archive,self.pack())

    def test_rejects_same_version_stale_website_manifest(self):
        for prefix in ('Meshable-Web/', 'Meshable/backend/'):
            self.files[prefix+'app/interfaces/http.py'] += b'# changed bytes\n'
        with self.assertRaisesRegex(ValueError,'manifest identity'): read_review(self.archive,self.pack())

    def test_case_colliding_directories_refused(self):
        d=self.pack({**self.files,'Meshable/Path/one.cpp':b'x','Meshable/path/two.cpp':b'y'})
        with self.assertRaisesRegex(ValueError,'file/directory conflict'): read_review(self.archive,d)
