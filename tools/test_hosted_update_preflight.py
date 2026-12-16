"""Negative and connected preflight fixtures; no actual deployment."""
import fcntl
import io
import json
import os
from pathlib import Path
import stat
import sys
import tempfile
import unittest
from unittest.mock import patch
from zipfile import ZipFile, ZipInfo, ZIP_DEFLATED

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'backend'))
from app.deployment import FIXED, ROOT_LOADER_SHA256
from hosted_update_preflight import (Blocked, digest, valid_source, parse_inventory,
    parse_sums, inspect_archives, preflight)
from package import APACHE_RULE


def zip_bytes(entries):
    out=io.BytesIO()
    with ZipFile(out,'w',ZIP_DEFLATED) as z:
        for name,data,mode in entries:
            x=ZipInfo(name);x.create_system=3;x.external_attr=mode<<16
            x.compress_type=ZIP_DEFLATED;z.writestr(x,data)
    return out.getvalue()


class PreflightTests(unittest.TestCase):
    def setUp(self):
        t=tempfile.TemporaryDirectory();self.addCleanup(t.cleanup);self.root=Path(t.name)
        p=self.root/'meshable-private';p.mkdir(mode=0o700)
        self.base=p/'hosted-native';self.base.mkdir(mode=0o700)
        self.inbox=p/'update-inbox';self.inbox.mkdir(mode=0o700)
        (self.root/'backend').mkdir();(self.root/'.htaccess').write_bytes(APACHE_RULE+b'# synthetic overlay\n');(self.root/'backend/.htaccess').write_bytes(APACHE_RULE)
        self.version='0.1.192';self.prefix='Meshable-v'+self.version+'-'
        self.entries={n:b'fixture' for n in ['AGENTS.md','README.md','HANDOFF-PROMPT.md','passenger_wsgi.py','.uai/index.uai','.uai/totem.uai','.uai/taboo.uai','.uai/talisman.uai','.uai/next-recursive-prompt.uai','docs/long-term-memory/index.md']+['backend/'+n for n in FIXED]}
        self.entries.update({'.htaccess':APACHE_RULE,'backend/.htaccess':APACHE_RULE,
            'CMakeLists.txt':b'project(Meshable VERSION 0.1.192 LANGUAGES CXX)\n',
            'backend/app/interfaces/http.py':b'SOURCE_VERSION = "0.1.192"\n'})
        # Use the real root loader bytes; the tool does not execute incoming content.
        self.entries['passenger_wsgi.py']=(Path(__file__).resolve().parents[1]/'passenger_wsgi.py').read_bytes()
        assert digest(self.entries['passenger_wsgi.py'])==ROOT_LOADER_SHA256
        files={n.removeprefix('backend/'):digest(b) for n,b in self.entries.items() if n.startswith('backend/')}
        self.entries['backend/DEPLOYMENT-ID.txt']=json.dumps({'schema':1,'project_version':self.version,'build_id':digest(json.dumps(files,sort_keys=True,separators=(',',':')).encode('ascii')),'files':files}).encode()
        (self.root/'.uai').mkdir()
        for name in ('totem','taboo','talisman'):(self.root/'.uai'/f'{name}.uai').write_bytes(self.entries[f'.uai/{name}.uai'])
        self.old={'project_version':'0.1.191','files':{'app/interfaces/http.py':'0'*64}}
        self.verifier=patch('app.deployment.verify',return_value=self.old);self.verifier.start();self.addCleanup(self.verifier.stop)
        self.write_release()

    def put(self,suffix,data):
        p=self.inbox/(self.prefix+suffix);p.write_bytes(data);p.chmod(0o600)
        return p

    def write_release(self, *, extra=(), wrong_part=False, missing=False, mode=None):
        parts=[[],[]];rows=['sha256\tpart\troot_relative_path']
        for i,(n,b) in enumerate(self.entries.items()):
            part=i%2
            parts[part].append((n,b,mode if n=='AGENTS.md' and mode else stat.S_IFREG|0o644))
            rows.append(f'{digest(b)}\t{2-part if wrong_part and i==0 else 1+part}\t{n}')
        parts[1].extend(extra)
        if missing:parts[0].pop()
        values={'Part-1-of-2.zip':zip_bytes(parts[0]),'Part-2-of-2.zip':zip_bytes(parts[1]),'Combined-File-Manifest.tsv':('\n'.join(rows)+'\n').encode()}
        for n,b in values.items():self.put(n,b)
        data=''.join(f'{digest(b)}  {self.prefix+n}\n' for n,b in values.items()).encode();self.put('SHA256SUMS.txt',data);self.expected=digest(data)

    def run_plan(self):return preflight(self.root,self.version,self.expected)

    def test_success_no_writes_and_preserve_guards(self):
        before={str(p):p.read_bytes() for p in self.root.rglob('*') if p.is_file()}
        result=self.run_plan()
        self.assertEqual(result['state'],'update-preflight-complete');self.assertFalse(result['update_applied']);self.assertEqual(result['verified_files'],len(self.entries));self.assertEqual(result['plan']['preserved_guards'],2)
        self.assertEqual(before,{str(p):p.read_bytes() for p in self.root.rglob('*') if p.is_file()})

    def test_lock(self):
        fd=os.open(self.base,os.O_RDONLY|os.O_DIRECTORY)
        try:
            fcntl.flock(fd,fcntl.LOCK_EX|fcntl.LOCK_NB)
            with self.assertRaises(BlockingIOError):self.run_plan()
        finally:os.close(fd)

    def test_wrong_reference_or_part(self):
        with self.assertRaisesRegex(Blocked,'checksum_list_identity'):preflight(self.root,self.version,'0'*64)
        self.put('Part-2-of-2.zip',b'wrong')
        with self.assertRaisesRegex(Blocked,'release_file_digest'):self.run_plan()

    def test_private_file_mode_and_link(self):
        p=self.inbox/(self.prefix+'Part-1-of-2.zip');p.chmod(0o644)
        with self.assertRaisesRegex(Blocked,'unsafe_inbox_file'):self.run_plan()
        p.chmod(0o600);p.rename(p.with_suffix('.saved'));p.symlink_to(p.with_suffix('.saved'))
        with self.assertRaises(OSError):self.run_plan()

    def test_archive_overlap_and_wrong_inventory(self):
        self.write_release(extra=[('AGENTS.md',b'fixture',stat.S_IFREG|0o644)])
        with self.assertRaises(Blocked):self.run_plan()
        self.write_release(wrong_part=True)
        with self.assertRaisesRegex(Blocked,'archive_inventory'):self.run_plan()
        self.write_release(missing=True)
        with self.assertRaisesRegex(Blocked,'archive_inventory'):self.run_plan()

    def test_archive_link_and_restricted_paths(self):
        self.write_release(mode=stat.S_IFLNK|0o777)
        with self.assertRaisesRegex(Blocked,'unsupported_archive_entry'):self.run_plan()
        for name in ('../escape','/absolute','C:/drive','backend\\x.py','meshable-private/x.py','docs/long-term-memory/research/creative-method-source.pdf','backend/.git/x.py','tools/x.private.py','backend/.env.py','.uai/deployment-local.uai'):
            with self.subTest(name=name),self.assertRaises(Blocked):valid_source(name)

    def test_case_collision_and_file_directory_conflict(self):
        for a,b in [('docs/A.md','docs/a.md'),('docs/a.md','docs/a.md/x.md')]:
            inv={a:(digest(b'a'),1),b:(digest(b'b'),2)}
            with self.subTest(a=a,b=b),self.assertRaisesRegex(Blocked,'collision|colliding|conflict'):
                inspect_archives([zip_bytes([(a,b'a',stat.S_IFREG|0o644)]),zip_bytes([(b,b'b',stat.S_IFREG|0o644)])],inv)

    def test_guard_change_and_destination_symlink(self):
        p=self.root/'.htaccess';p.write_bytes(APACHE_RULE.replace(b'Options -Indexes',b'Options +Indexes'))
        with self.assertRaisesRegex(Blocked,'portable_guard_change'):self.run_plan()
        p.write_bytes(APACHE_RULE);(self.root/'AGENTS.md').symlink_to(p)
        with self.assertRaisesRegex(Blocked,'unsafe_destination'):self.run_plan()

    def test_stale_or_retired_website(self):
        self.old['project_version']=self.version
        with self.assertRaisesRegex(Blocked,'target_not_newer'):self.run_plan()
        self.old['project_version']='0.1.191';self.old['files']['app/retired.py']='0'*64
        with self.assertRaisesRegex(Blocked,'retired_website'):self.run_plan()

    def test_protected_anchor_and_prompt_drift(self):
        self.entries['.uai/taboo.uai']=b'changed';self.write_release()
        with self.assertRaisesRegex(Blocked,'protected_anchor'):self.run_plan()
        self.entries['.uai/taboo.uai']=b'fixture';self.entries['HANDOFF-PROMPT.md']=b'different';self.write_release()
        with self.assertRaisesRegex(Blocked,'target_prompt_not_synchronized'):self.run_plan()

    def test_target_identity_not_trusted_by_label(self):
        self.entries['backend/app/interfaces/http.py']=b'SOURCE_VERSION = "0.1.193"\n';self.write_release()
        with self.assertRaisesRegex(Blocked,'target_website_identity'):self.run_plan()


if __name__=='__main__':unittest.main()
