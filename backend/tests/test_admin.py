import base64
import hashlib
import io
import json
import os
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import patch
from wsgiref.util import setup_testing_defaults
import source_test_bootstrap  # production entry, once per test interpreter
from app import create_app
from app.interfaces.admin import verifier


def candidate():
    img=bytearray(24);img[0],img[1],img[2],img[3],img[12],img[23]=0xe9,1,2,0x4f,9,1
    img+=struct.pack('<II',0x3fc80000,4)+b'\x01\x02\x03\x04'
    img+=bytes(15-len(img)%16)+bytes([0xef ^ 1 ^ 2 ^ 3 ^ 4])
    img+=hashlib.sha256(img).digest()
    table=struct.pack('<HBBII16sI',0x50aa,0,0,0x10000,0x180000,b'factory',0)+b'\xff'*32
    files=[bytes(img),table,bytes(img)]
    parts=[dict(file=n,offset=o,bytes=len(d),sha256=hashlib.sha256(d).hexdigest()) for n,o,d in zip(('bootloader.bin','partition-table.bin','meshable_native_probe.bin'),(0,0x8000,0x10000),files)]
    plan=dict(schema=1,classification='compile-only; not approved for flashing',device='lilygo-tlora-pager-lr1121',chip='ESP32-S3',flash_bytes=16777216,settings=dict(flash_mode='dio',flash_size='16MB',flash_freq='80m'),parts=parts)
    raw=json.dumps(plan).encode();return len(raw).to_bytes(4,'big')+raw+b''.join(files)


class RootStorageTests(unittest.TestCase):
    def test_fixed_root_storage_only(self):
        from app.interfaces import admin
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp)/'site'; root.mkdir(mode=0o700)
            outside=Path(tmp)/'outside'; outside.mkdir(mode=0o700)
            with patch.object(admin,'candidate_root',return_value=root), patch.dict(os.environ,{},clear=False):
                os.environ.pop('MESHABLE_ADMIN_DIR',None)
                self.assertIsNone(admin.configured_dir())
                self.assertEqual(admin.configured_dir(create=True),root/'meshable-private')
                self.assertEqual((root/'meshable-private').stat().st_mode&0o777,0o700)
                with patch.dict(os.environ,{'MESHABLE_ADMIN_DIR':str(outside)}):
                    self.assertIsNone(admin.configured_dir(create=True))
                (root/'meshable-private').rmdir(); (root/'meshable-private').symlink_to(outside,target_is_directory=True)
                self.assertIsNone(admin.configured_dir(create=True)); self.assertEqual(list(outside.iterdir()),[])
                (root/'meshable-private').unlink(); (root/'meshable-private').mkdir(mode=0o755)
                self.assertIsNone(admin.configured_dir(create=True))

    def test_candidate_proof_requires_positive_and_get_head_denials(self):
        from app.interfaces import admin, diagnostics
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp)
            with patch.object(admin,'candidate_root',return_value=root), patch.dict(os.environ,{},clear=False):
                os.environ.pop('MESHABLE_ADMIN_DIR',None)
                base=admin.configured_dir(create=True)
                def probe(url, *, method='GET'):
                    path=root/url.lstrip('/')
                    return (403,b'' if method=='HEAD' else b'Forbidden') if path.parent==base else (200,path.read_bytes())
                with patch.object(diagnostics,'probe_http',side_effect=probe) as p:
                    self.assertTrue(admin.candidate_protection(base)); self.assertEqual(p.call_count,3)
                with patch.object(diagnostics,'probe_http',side_effect=lambda url,**kw: (200,(root/url.lstrip('/')).read_bytes())):
                    self.assertFalse(admin.candidate_protection(base))
                self.assertEqual(list(base.iterdir()),[]); self.assertEqual(list(root.glob('meshable-probe-*')),[])


class AdminTests(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory(); self.addCleanup(self.tmp.cleanup)
        self.root=Path(self.tmp.name); self.base=self.root/'meshable-private'; self.base.mkdir(mode=0o700); self.value='x'*48
        file=self.base/'admin.json';file.write_text(json.dumps(dict(schema=1,salt='ab'*16,verifier=verifier(self.value,bytes.fromhex('ab'*16)))));file.chmod(0o600)
        rootpatch=patch('app.interfaces.admin.candidate_root',return_value=self.root); rootpatch.start(); self.addCleanup(rootpatch.stop)
        proof=patch('app.interfaces.admin.candidate_protection',return_value=True); proof.start(); self.addCleanup(proof.stop)
        self.env=patch.dict(os.environ,{'MESHABLE_ADMIN_DIR':str(self.base)});self.env.start();self.addCleanup(self.env.stop)
        self.app=create_app()
    def request(self,path,method='GET',auth=True,data=b'',origin='https://example.test',scheme='https',header=True,operation='candidate-v1'):
        env={};setup_testing_defaults(env);env.update(PATH_INFO=path,REQUEST_METHOD=method,HTTP_HOST='example.test',HTTP_ORIGIN=origin,CONTENT_TYPE='application/octet-stream',CONTENT_LENGTH=str(len(data)),REMOTE_ADDR='192.0.2.10',**{'wsgi.input':io.BytesIO(data),'wsgi.url_scheme':scheme})
        if auth:env['HTTP_AUTHORIZATION']='Basic '+base64.b64encode(('admin:'+self.value).encode()).decode()
        if header:env['HTTP_X_MESHABLE_ADMIN']=operation
        out=[];body=b''.join(self.app(env,lambda s,h:out.extend([s,dict(h)])))
        return out[0],out[1],body
    def test_configured_setup_links_to_actual_challenge(self):
        status, _, body = self.request('/admin/setup', auth=False)
        self.assertEqual(status,'200 OK')
        self.assertIn(b'Sign in to owner administration',body)
        self.assertNotIn(b'Generate owner credentials locally',body)
        status, headers, _ = self.request('/admin',auth=False)
        self.assertEqual(status,'401 Unauthorized')
        self.assertIn('Basic realm=',headers['WWW-Authenticate'])
        self.assertIn(b'Run hosting compatibility test',self.request('/admin')[2])

    def test_slash_redirect_preserves_owner_boundary(self):
        for auth in (False, True):
            status, headers, body = self.request('/admin/', auth=auth)
            self.assertEqual((status, headers['Location'], body), ('308 Permanent Redirect', '/admin', b''))
            self.assertEqual(self.request(headers['Location'], auth=auth)[0], '200 OK' if auth else '401 Unauthorized')
        with patch.dict(os.environ, {'MESHABLE_ADMIN_DIR':'', 'MESHABLE_DIAGNOSTICS_AUTO':'0'}):
            status, headers, _ = self.request('/admin/', auth=False)
            self.assertEqual((status, headers['Location']), ('308 Permanent Redirect', '/admin'))
            status, _, body = self.request(headers['Location'], auth=False)
            self.assertEqual(status, '200 OK')
            self.assertIn(b'Owner access uses a separate private file', body)
            self.assertNotIn(b'id="admin-upload"', body)

    def test_same_host_probe_owner_only_explicit_and_accepted(self):
        from app.application import build_host_report as host
        route='/admin/api/build-host'
        with patch.object(host, '_child', return_value='observed') as child:
            self.assertEqual(self.request(route,'POST',auth=False,data=b'check',operation='build-host-v1')[0],'401 Unauthorized')
            self.assertEqual(self.request(route,'POST',scheme='http',data=b'check',operation='build-host-v1')[0],'403 Forbidden')
            self.assertEqual(self.request(route,'GET')[0],'404 Not Found')
            self.assertEqual(self.request(route,'POST',data=b'check',origin='https://wrong.test',operation='build-host-v1')[0],'403 Forbidden')
            self.assertEqual(self.request(route,'POST',data=b'check',operation='candidate-v1')[0],'403 Forbidden')
            self.assertEqual(self.request(route,'POST',data=b'other',operation='build-host-v1')[0],'400 Bad Request')
            with patch.object(self.app,'diagnostics_accepted',return_value=False):
                self.assertEqual(self.request(route,'POST',data=b'check',operation='build-host-v1')[0],'503 Service Unavailable')
            child.assert_not_called()
            status,headers,body=self.request(route,'POST',data=b'check',operation='build-host-v1')
            self.assertEqual(status,'200 OK',body)
            data=json.loads(body)
            self.assertEqual(data['fixed_python_child'],'observed')
            self.assertEqual(set(data['direct_tls_http_response']),set(host.HOSTS))
            self.assertFalse(data['build_authorized']);self.assertFalse(data['flashing_enabled'])
            self.assertFalse(data['candidate_directory_outside_source']); self.assertTrue(data['candidate_directory_inside_root']); self.assertTrue(data['candidate_http_denial_verified'])
            self.assertEqual(data['temporary_write_readback'],'observed')
            self.assertEqual(headers['Cache-Control'],'no-store')
            self.assertNotIn(str(self.base).encode(),body)
            self.assertEqual(child.call_count,3)
            self.assertEqual(sorted(p.name for p in self.base.iterdir()),['admin.json'])
            self.assertIn(b'Run hosting compatibility test',self.request('/admin')[2])
            self.assertEqual(child.call_count,3)
            status,_,body=self.request('/admin/api/diagnostics')
            self.assertEqual(status,'200 OK')
            self.assertIn('build_host_observations',json.loads(body))
            self.assertEqual(child.call_count,3)

    def test_python_scripts_tool_discovery_separate_from_path(self):
        from app.application import build_host_report as host
        with patch.object(host.sysconfig, 'get_path', return_value=str(self.base)):
            with patch.dict(os.environ, {'PATH': ''}):
                tool = self.base / 'cmake'; tool.write_text('#!/bin/sh\nexit 0\n'); tool.chmod(0o700)
                data = host.passive(self.base)
                self.assertFalse(data['tools_on_path']['cmake'])
                self.assertTrue(data['tools_in_python_scripts']['cmake'])
                self.assertFalse(data['tools_in_python_scripts']['ninja'])
                self.assertIn('xtensa-esp-elf-gcc', data['tools_on_path'])
                self.assertIn('xtensa-esp-elf-g++', data['tools_on_path'])
                self.assertNotIn(str(self.base), json.dumps(data))

    def test_same_host_probe_failed_child_no_network_or_source_write(self):
        from app.application import build_host_report as host
        with patch.object(host,'_child',return_value='timed_out') as child:
            result=host.owner_probe(Path(__file__).resolve().parents[2],Path(__file__).resolve().parents[2])
            self.assertFalse(result['candidate_directory_outside_source'])
            self.assertEqual(result['temporary_write_readback'],'not_attempted')
            self.assertEqual(result['fixed_python_child'],'timed_out')
            self.assertEqual(set(result['direct_tls_http_response'].values()),{'not_attempted'})
            child.assert_called_once()
        self.assertEqual(host._child('raise SystemExit(0)',timeout=2),'observed')
        self.assertEqual(host._child('raise SystemExit(2)',timeout=2),'failed')
        self.assertEqual(host._child('import time; time.sleep(2)',timeout=.05),'timed_out')

    def test_exact_zip_import(self):
        from zipfile import ZipFile,ZIP_STORED
        from app.domain.flash_validation import unpack_candidate
        plan,files=unpack_candidate(candidate())
        out=io.BytesIO()
        with ZipFile(out,'w',ZIP_STORED) as z:
            z.writestr('flash-plan.json',json.dumps(plan));z.comment=b'preserve exact bytes'
            for name,data in files.items():z.writestr(name,data)
        raw=out.getvalue();url='/admin/api/bundles'
        self.assertEqual(self.request(url,'POST',auth=False,data=raw,operation='bundle-v1')[0],'401 Unauthorized')
        self.assertEqual(self.request(url,'POST',data=raw,origin='https://other.test',operation='bundle-v1')[0],'403 Forbidden')
        self.assertEqual(self.request(url,'POST',data=raw[:-20],operation='bundle-v1')[0],'400 Bad Request')
        status,_,body=self.request(url,'POST',data=raw,operation='bundle-v1')
        self.assertEqual(status,'201 Created');obj=json.loads(body)
        self.assertEqual(obj['sha256'],hashlib.sha256(raw).hexdigest());self.assertFalse(obj['flashing_enabled'])
        self.assertEqual(self.request('/admin/download/'+obj['candidate'])[2],raw)
        self.assertEqual((self.base/obj['candidate']).read_bytes(),raw)
        self.assertFalse(json.loads(self.request('/api/v1/releases')[2])['flashing_enabled'])

    def test_matching_hashes_do_not_admit_malformed_images_or_tables(self):
        from zipfile import ZipFile, ZIP_STORED
        from app.domain.flash_validation import unpack_candidate
        plan, original = unpack_candidate(candidate())
        names = list(original)
        cases = [(names[0], original[names[0]][:24]),
                 (names[2], original[names[2]] + b'\x00'),
                 (names[2], original[names[2]][:-1] + bytes([original[names[2]][-1] ^ 1])),
                 (names[1], original[names[1]][:32]),
                 (names[1], original[names[1]][:32] + b'\xeb\xeb' + b'\xff'*14 + bytes(16))]
        for name, bad in cases:
            with self.subTest(name=name, size=len(bad)):
                files = dict(original, **{name: bad})
                modified = dict(plan, parts=[dict(p, bytes=len(files[p['file']]), sha256=hashlib.sha256(files[p['file']]).hexdigest()) for p in plan['parts']])
                raw = json.dumps(modified).encode()
                self.assertEqual(self.request('/admin/api/candidates','POST',data=len(raw).to_bytes(4,'big')+raw+b''.join(files.values()))[0], '400 Bad Request')
                out = io.BytesIO()
                with ZipFile(out,'w',ZIP_STORED) as z:
                    z.writestr('flash-plan.json',raw)
                    for filename, data in files.items(): z.writestr(filename,data)
                self.assertEqual(self.request('/admin/api/bundles','POST',data=out.getvalue(),operation='bundle-v1')[0], '400 Bad Request')
        self.assertEqual(list(self.base.glob('candidate-*.zip')),[])
        self.assertFalse(json.loads(self.request('/api/v1/releases')[2])['flashing_enabled'])

    def test_auth_private_paths_and_tls(self):
        self.assertEqual(self.request('/admin',auth=False)[0],'401 Unauthorized')
        self.assertEqual(self.request('/admin',scheme='http')[0],'403 Forbidden')
        self.assertEqual(self.request('/admin')[0],'200 OK')
        self.assertEqual(self.request('/admin.json')[0],'404 Not Found')
        self.assertEqual(self.request('/admin/api/candidates',auth=False)[0],'401 Unauthorized')
        with patch.dict(os.environ,{'MESHABLE_ADMIN_DIR':'', 'MESHABLE_DIAGNOSTICS_AUTO':'0'}):
            status, headers, body = self.request('/admin')
            self.assertEqual(status,'200 OK')
            self.assertIn(b'Administration setup.',body)
            self.assertNotIn(b'id="admin-upload"',body)
            self.assertEqual(self.request('/admin/api/candidates')[0],'503 Service Unavailable')
    def test_store_and_download_never_promote(self):
        s,_,body=self.request('/admin/api/candidates','POST',data=candidate());self.assertEqual(s,'201 Created',body)
        name=json.loads(body)['candidate'];self.assertEqual(self.request('/admin/download/'+name,auth=False)[0],'401 Unauthorized')
        self.assertEqual(self.request('/'+name)[0],'404 Not Found')
        s,h,body=self.request('/admin/download/'+name);self.assertEqual(s,'200 OK');self.assertEqual(h['Content-Type'],'application/zip')
        from zipfile import ZipFile
        with ZipFile(io.BytesIO(body)) as z:self.assertEqual(set(z.namelist()),{'flash-plan.json','bootloader.bin','partition-table.bin','meshable_native_probe.bin'})
        self.assertEqual(json.loads(self.request('/api/v1/releases')[2]),{'releases':[],'flashing_enabled':False})
    def test_invalid_and_cross_origin(self):
        raw=candidate()
        for data,origin,header,status in [(raw,'https://evil.test',True,'403 Forbidden'),(raw,'https://example.test',False,'403 Forbidden'),(raw[:-1],'https://example.test',True,'400 Bad Request'),(raw+b'x','https://example.test',True,'400 Bad Request')]:
            self.assertEqual(self.request('/admin/api/candidates','POST',data=data,origin=origin,header=header)[0],status)
        self.assertEqual(list(self.base.glob('candidate-*.zip')),[])
    def test_storage_limit_and_stale_lock(self):
        (self.base/'.upload-lock').mkdir()
        self.assertEqual(self.request('/admin/api/candidates','POST',data=candidate())[0],'400 Bad Request')
        (self.base/'.upload-lock').rmdir()
        for n in range(8):(self.base/('candidate-'+f'{n:032x}'+'.zip')).touch()
        self.assertEqual(self.request('/admin/api/candidates','POST',data=candidate())[0],'400 Bad Request')

    def upload(self):
        status,_,body=self.request('/admin/api/candidates','POST',data=candidate())
        self.assertEqual(status,'201 Created',body)
        return json.loads(body)['candidate']

    def test_inspect_and_revalidate_corrupt_storage(self):
        name=self.upload(); url='/admin/api/candidate/'+name
        self.assertEqual(self.request(url,auth=False)[0],'401 Unauthorized')
        status,_,body=self.request(url);self.assertEqual(status,'200 OK')
        d=json.loads(body);self.assertEqual(d['sha256'],hashlib.sha256((self.base/name).read_bytes()).hexdigest())
        self.assertEqual(d['review_status'],'unsigned');self.assertFalse(d['flashing_enabled'])
        (self.base/name).write_bytes(b'not a ZIP')
        self.assertEqual(self.request(url)[0],'400 Bad Request')
        self.assertEqual(self.request('/admin/download/'+name)[0],'400 Bad Request')

    def test_duplicate_or_compressed_zip_refused(self):
        from zipfile import ZipFile,ZIP_DEFLATED
        name=self.upload(); p=self.base/name
        with ZipFile(p) as z: files={n:z.read(n) for n in z.namelist()}
        with ZipFile(p,'w',ZIP_DEFLATED) as z:
            for n,b in files.items():z.writestr(n,b)
        self.assertEqual(self.request('/admin/download/'+name)[0],'400 Bad Request')
        with ZipFile(p,'w') as z:
            for n,b in files.items():z.writestr(n,b)
            z.writestr('extra.bin',b'x')
        self.assertEqual(self.request('/admin/download/'+name)[0],'400 Bad Request')

    @unittest.skipUnless(__import__('shutil').which('openssl'),'OpenSSL CLI not installed')
    def test_signed_review_exact_binding_and_no_promotion(self):
        import subprocess,sys
        from app.domain.candidate_review import inspect_bundle,canonical,payload
        name=self.upload(); p=self.base/name; url='/admin/api/candidate/'+name
        with tempfile.TemporaryDirectory() as private:
            offline=Path(private); key=offline/'review-key.pem'; pub=self.base/'review-public.der'
            def run(*args): subprocess.run(args,check=True,capture_output=True,timeout=15)
            run('openssl','genpkey','-algorithm','ED25519','-out',str(key))
            run('openssl','pkey','-in',str(key),'-pubout','-outform','DER','-out',str(pub))
            tool=Path(__file__).resolve().parents[1]/'review_candidate.py'
            message=offline/'payload.json'; sig=offline/'signature.bin'; review=offline/'review.json'
            run(sys.executable,str(tool),'prepare',str(p),str(message))
            self.assertEqual(message.read_bytes(),canonical(payload(inspect_bundle(p.read_bytes()))))
            run('openssl','pkeyutl','-sign','-rawin','-inkey',str(key),'-in',str(message),'-out',str(sig))
            run(sys.executable,str(tool),'seal',str(p),str(sig),str(pub),str(review))
            run(sys.executable,str(tool),'verify',str(p),str(review),str(pub))
            raw=review.read_bytes()
            self.assertEqual(self.request(url,'POST',auth=False,data=raw,operation='review-v1')[0],'401 Unauthorized')
            self.assertEqual(self.request(url,'POST',data=raw,origin='https://evil.test',operation='review-v1')[0],'403 Forbidden')
            self.assertEqual(self.request(url,'POST',data=raw)[0],'403 Forbidden')
            obj=json.loads(raw);obj['payload']['purpose']='approved';bad=canonical(obj)
            self.assertEqual(self.request(url,'POST',data=bad,operation='review-v1')[0],'400 Bad Request')
            self.assertEqual(self.request(url,'POST',data=raw,operation='review-v1')[0],'201 Created')
            self.assertEqual(self.request(url,'POST',data=raw,operation='review-v1')[0],'409 Conflict')
            self.assertEqual(json.loads(self.request(url)[2])['review_status'],'signature_valid')
            self.assertEqual(self.request('/'+name+'.review.json')[0],'404 Not Found')
            self.assertFalse(json.loads(self.request('/api/v1/releases')[2])['flashing_enabled'])
            # A ZIP comment changes the exact bytes but not the validated plan.
            from zipfile import ZipFile
            with ZipFile(p,'a') as z:z.comment=b'changed'
            self.assertEqual(json.loads(self.request(url)[2])['review_status'],'invalid_or_unavailable')
            self.assertEqual(self.request('/admin/download/'+name)[0],'200 OK')
            with self.assertRaises(subprocess.CalledProcessError):run(sys.executable,str(tool),'verify',str(p),str(review),str(pub))
            pub.unlink()
            self.assertEqual(json.loads(self.request(url)[2])['review_status'],'invalid_or_unavailable')
