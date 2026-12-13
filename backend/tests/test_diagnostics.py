import base64
from concurrent.futures import ThreadPoolExecutor
import io
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
from wsgiref.util import setup_testing_defaults

import source_test_bootstrap  # production entry, once per test interpreter
from app import create_app
from app.application import diagnostic_report as reports
from app.interfaces import diagnostics as access
from app.interfaces.admin import verifier


def fake_probe(root, url):
    path = root / url.lstrip('/')
    if path.suffix == '.private':
        assert path.is_file(), 'probe must test a real harmless fixture'
        return 403, b'Forbidden'
    return 200, path.read_bytes()



@unittest.skipUnless(os.name == 'posix', 'Requires POSIX private filesystem')
class DiagnosticsTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(); self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)/'site'; self.root.mkdir()
        self.base = self.root/access.AUTO_DIRECTORY
        for target, value in (('APP_ROOT', self.root), ('site_root', lambda: self.root), ('probe_http', lambda url: fake_probe(self.root, url))):
            change = patch.object(access, target, value); change.start(); self.addCleanup(change.stop)
        self.admin = self.root/'meshable-private'; self.admin.mkdir(mode=0o700)
        rootpatch=patch('app.interfaces.admin.candidate_root',return_value=self.root); rootpatch.start(); self.addCleanup(rootpatch.stop)
        self.value = 'x'*48
        cfg = self.admin/'admin.json'
        cfg.write_text(json.dumps(dict(schema=1,salt='ab'*16,verifier=verifier(self.value,bytes.fromhex('ab'*16)))))
        cfg.chmod(0o600)
        env = patch.dict(os.environ, {'MESHABLE_DIAGNOSTICS_DIR':str(self.base), 'MESHABLE_DIAGNOSTICS_QUERY_REVIEWED':'1',
                                     'MESHABLE_DIAGNOSTICS_GITHUB':'0', 'MESHABLE_ADMIN_DIR':str(self.admin)})
        env.start(); self.addCleanup(env.stop)
        access.provision(str(self.base)); self.file = self.base/access.NAME
        self.app = create_app()
        child = patch('app.application.build_host_report._child', return_value='observed'); child.start(); self.addCleanup(child.stop)

    def query(self):
        return self.file.read_text().splitlines()[1].split('#',1)[1]

    def request(self, query='', path=access.PATH, method='GET', scheme='https', host='meshable.org', owner=False, **extra):
        env={}; setup_testing_defaults(env)
        env.update(PATH_INFO=path, QUERY_STRING=query, REQUEST_METHOD=method, HTTP_HOST=host,
                   REMOTE_ADDR='192.0.2.10', **{'wsgi.url_scheme':scheme, 'wsgi.input':io.BytesIO()})
        if owner:
            env['HTTP_AUTHORIZATION']='Basic '+base64.b64encode(('admin:'+self.value).encode()).decode()
        env.update(extra); response=[]
        body=b''.join(self.app(env,lambda status, headers: response.extend((status,dict(headers)))))
        return response[0],response[1],body

    def test_single_request_rotation_and_headers(self):
        old=self.query(); before=self.file.read_bytes()
        status, headers, body=self.request(old)
        self.assertEqual(status,'200 OK'); result=json.loads(body)
        self.assertEqual(result['scope'],'one read-only diagnostic report')
        self.assertTrue(result['all_local_checks_pass']); self.assertEqual(len(result['checks']),10)
        self.assertFalse(result['flashing_enabled']); self.assertEqual(result['github'],{'state':'not_enabled'})
        self.assertNotIn(old[6:].encode(),body); self.assertNotIn(str(self.base).encode(),body)
        self.assertNotIn('Set-Cookie',headers); self.assertNotIn('Location',headers)
        self.assertEqual(headers['Cache-Control'],'no-store'); self.assertEqual(headers['Referrer-Policy'],'no-referrer')
        self.assertIn("default-src 'none'",headers['Content-Security-Policy'])
        self.assertNotEqual(before,self.file.read_bytes()); self.assertEqual(self.file.stat().st_mode&0o777,0o600)
        self.assertEqual(self.request(old)[0],'403 Forbidden')
        self.assertEqual(self.request(self.query())[0],'200 OK')

    def owner_post(self, query, **overrides):
        token = query[6:].encode('ascii')
        fields = {'HTTP_ORIGIN':access.ORIGIN, 'HTTP_X_MESHABLE_ADMIN':'owner-access-v1',
                  'CONTENT_TYPE':'application/octet-stream', 'CONTENT_LENGTH':str(len(token)),
                  'wsgi.input':io.BytesIO(token)}
        fields.update(overrides)
        return self.request(path=access.OWNER_PATH, method='POST', **fields)

    def test_private_owner_session_without_password_and_separate_diagnostic_scope(self):
        from app.interfaces import owner_access
        owner = self.base/access.OWNER_NAME
        query = owner.read_text().splitlines()[1].split('#',1)[1]
        delegated = self.query()
        with patch.dict(os.environ, {'MESHABLE_ADMIN_DIR':''}):
            self.assertFalse((self.base/access.REVIEW_NAME).exists())
            self.assertEqual(self.request(path=access.OWNER_PATH)[0], '200 OK')
            self.assertEqual(self.request(query,path=access.OWNER_PATH)[0], '403 Forbidden')
            self.assertEqual(self.owner_post(delegated)[0], '403 Forbidden')
            self.assertEqual(self.request(query)[0], '403 Forbidden')
            self.assertEqual(self.request(query,path=access.OWNER_PATH,method='HEAD')[0], '403 Forbidden')
            self.assertEqual(self.request(query,path=access.OWNER_PATH,HTTP_SEC_PURPOSE='prefetch')[0], '403 Forbidden')
            self.assertEqual(self.request(query,path=access.OWNER_PATH,scheme='http')[0], '403 Forbidden')
            status, headers, body=self.owner_post(query)
            self.assertEqual((status,headers['Location'],body),('303 See Other','/admin',b''))
            self.assertIn('Secure; HttpOnly; SameSite=Lax',headers['Set-Cookie'])
            cookie=headers['Set-Cookie'].split(';')[0]
            self.assertNotIn(cookie.split('=',1)[1],(self.base/owner_access.SESSION).read_text())
            self.assertEqual(self.owner_post(query)[0], '403 Forbidden')
            self.assertEqual(self.query(),delegated)
            self.assertIn(b'Meshable Admin Control Center',self.request(path='/admin',HTTP_COOKIE=cookie)[2])
            self.assertEqual(self.request(path='/admin/api/candidates',HTTP_COOKIE=cookie)[0], '503 Service Unavailable')
            self.assertNotIn(b'Meshable Admin Control Center',self.request(path='/admin',HTTP_COOKIE=cookie,host='other.test')[2])
            self.assertNotIn(b'Meshable Admin Control Center',self.request(path='/admin',HTTP_COOKIE=cookie+'; '+cookie)[2])
            with patch.object(self.app,'diagnostics_accepted',return_value=False):
                self.assertNotIn(b'Meshable Admin Control Center',self.request(path='/admin',HTTP_COOKIE=cookie)[2])
            status,headers,body=self.request(delegated)
            self.assertEqual(status,'200 OK')
            self.assertNotIn('Set-Cookie',headers)
            data=json.loads(body)['build_host_compatibility']
            self.assertEqual(data['site_private_temporary_write_readback'],'observed')
            self.assertEqual(data['fixed_python_child'],'observed')
            self.assertFalse(data['build_authorized'])
            self.assertEqual(self.request(path='/admin/logout',method='POST',HTTP_COOKIE=cookie,HTTP_ORIGIN='https://evil.test',HTTP_X_MESHABLE_ADMIN='logout-v1')[0],'403 Forbidden')
            self.assertEqual(self.request(path='/admin/logout',method='POST',HTTP_COOKIE=cookie,HTTP_ORIGIN=access.ORIGIN,HTTP_X_MESHABLE_ADMIN='logout-v1')[0],'200 OK')
            self.assertNotIn(b'Meshable Admin Control Center',self.request(path='/admin',HTTP_COOKIE=cookie)[2])

    def test_owner_session_independent_of_marker_and_revoked_by_recovery(self):
        from app.interfaces import owner_access
        marker=self.base/access.REVIEW_NAME
        marker.write_bytes(access.REVIEW_CONTENT); marker.chmod(0o600)
        query=(self.base/access.OWNER_NAME).read_text().splitlines()[1].split('#',1)[1]
        status,headers,_=self.owner_post(query)
        self.assertEqual(status,'303 See Other')
        cookie=headers['Set-Cookie'].split(';')[0]
        marker.unlink()
        self.assertTrue(owner_access.authorized({'HTTP_COOKIE':cookie,'HTTP_HOST':'meshable.org','wsgi.url_scheme':'https'},self.app.diagnostics_accepted,self.app.build_id))
        marker.write_bytes(access.REVIEW_CONTENT); marker.chmod(0o600)
        # Recovery rotates both scopes and invalidates the previous session.
        with access.locked(self.base) as fd: access.begin_proof(fd)
        access.provision(str(self.base),refresh_expired=True)
        self.assertFalse(owner_access.authorized({'HTTP_COOKIE':cookie,'HTTP_HOST':'meshable.org','wsgi.url_scheme':'https'},self.app.diagnostics_accepted,self.app.build_id))

    def test_owner_probe_initializes_only_fixed_root_private_storage(self):
        from app.interfaces import admin
        (self.admin/'admin.json').unlink(); self.admin.rmdir()
        owner = (self.base/access.OWNER_NAME).read_text().splitlines()[1].split('#',1)[1]
        with patch.dict(os.environ,{},clear=False):
            os.environ.pop('MESHABLE_ADMIN_DIR',None)
            self.assertEqual(self.request(self.query())[0],'200 OK')
            self.assertFalse(self.admin.exists())
            status,headers,_=self.owner_post(owner)
            self.assertEqual(status,'303 See Other')
            cookie=headers['Set-Cookie'].split(';')[0]
            self.assertFalse(self.admin.exists())
            def probe(url, *, method='GET'):
                path=self.root/url.lstrip('/')
                if path.parent == self.admin:
                    return 403,b'' if method=='HEAD' else b'Forbidden'
                return fake_probe(self.root,url)
            with patch.object(access,'probe_http',side_effect=probe), patch('app.application.build_host_report.executable_observations', return_value={'cmake':{'state':'version_observed'},'ninja':{'state':'version_observed'}}) as tools, patch('app.application.build_host_report.containment_observations', return_value={'state':'observed','mount_read_only':True}) as containment:
                status,_,body=self.request(path='/admin/api/build-host',method='POST',HTTP_COOKIE=cookie,
                    HTTP_ORIGIN=access.ORIGIN,HTTP_X_MESHABLE_ADMIN='build-host-v1',CONTENT_TYPE='application/octet-stream',
                    CONTENT_LENGTH='5',**{'wsgi.input':io.BytesIO(b'check')})
                self.assertEqual(status,'200 OK',body)
                data=json.loads(body)
                self.assertTrue(data['candidate_directory_inside_root']); self.assertTrue(data['candidate_http_denial_verified'])
                self.assertFalse(data['candidate_directory_outside_source']); self.assertFalse(data['build_authorized']); self.assertFalse(data['flashing_enabled'])
                self.assertEqual(data['temporary_write_readback'],'observed')
                self.assertEqual(data['deployment_build_id'],self.app.build_id)
                self.assertEqual(data['private_job_ledger'],{'state':'not_initialized'})
                self.assertEqual(data['attached_panel_probe']['state'],'not_initialized')
                self.assertFalse(data['attached_panel_probe']['build_authorized'])
                self.assertEqual(data['tool_executable_observations']['cmake']['state'],'version_observed')
                tools.assert_called_once_with(self.admin)
                containment.assert_called_once_with()
                self.assertEqual(data['containment_observations'],{'state':'observed','mount_read_only':True})
                self.assertEqual(list(self.admin.iterdir()),[])
                self.assertEqual(self.request(path='/admin/api/candidates',HTTP_COOKIE=cookie)[0],'200 OK')
                # The website cannot create or mutate the job ledger.
                for method in ('GET','POST'):
                    self.assertEqual(self.request(path='/admin/api/build-jobs',method=method,HTTP_COOKIE=cookie)[0],'404 Not Found')
                self.assertFalse((self.admin/'build-jobs').exists())
            with patch.object(admin,'candidate_protection',return_value=False):
                self.assertEqual(self.request(path='/admin/api/candidates',HTTP_COOKIE=cookie)[0],'503 Service Unavailable')

    def test_legacy_owner_link_rotated_and_marker_not_required(self):
        owner = self.base/access.OWNER_NAME
        old = owner.read_text().splitlines()[1].split('#',1)[1]
        owner.write_text(owner.read_text().replace('#token=', '?token='))
        self.assertEqual(self.owner_post(old)[0], '503 Service Unavailable')
        with patch.dict(os.environ, {'MESHABLE_DIAGNOSTICS_QUERY_REVIEWED':'0'}):
            self.assertEqual(self.request(path='/admin/setup')[1]['X-Meshable-Diagnostics-Setup'], 'review_disabled')
            new = owner.read_text().splitlines()[1].split('#',1)[1]
            self.assertNotEqual(old,new)
            self.assertEqual(self.owner_post(old)[0], '403 Forbidden')
            self.assertEqual(self.owner_post(new,HTTP_ORIGIN='https://evil.test')[0], '403 Forbidden')
            self.assertEqual(self.owner_post(new,CONTENT_LENGTH='65')[0], '403 Forbidden')
            self.assertEqual(self.owner_post(new)[0], '303 See Other')
            self.assertEqual(self.request(self.query())[0], '503 Service Unavailable')

    def test_unauthorized_does_not_rotate(self):
        good=self.query(); original=self.file.read_bytes()
        for bad in ('token='+'0'*64, good+'&token='+'0'*64, good+'&x=1', good.replace('token','%74oken'),good.upper(),good+'%00'):
            self.assertEqual(self.request(bad)[0],'403 Forbidden')
        for method in ('HEAD','OPTIONS'):
            self.assertEqual(self.request(good,method=method)[0],'405 Method Not Allowed')
        for host in ('evil.example','meshable.org:443','www.meshable.org'):
            self.assertEqual(self.request(good,host=host)[0],'403 Forbidden')
        self.assertEqual(self.request(good,scheme='http',HTTP_X_FORWARDED_PROTO='https')[0],'403 Forbidden')
        self.assertEqual(self.request(good,HTTP_SEC_PURPOSE='prefetch')[0],'403 Forbidden')
        self.assertEqual(self.file.read_bytes(),original)

    def test_scope_and_owner_access(self):
        good=self.query(); original=self.file.read_bytes()
        for path in ('/admin','/admin/api/diagnostics','/admin/api/candidates','/admin/api/bundles','/admin/download/candidate.zip','/admin/access/'):
            self.assertEqual(self.request(good,path=path)[0],'401 Unauthorized')
        self.assertEqual(self.request(good,path='/admin/api/candidates',method='POST')[0],'401 Unauthorized')
        self.assertEqual(self.request(path='/admin-access.txt')[0],'404 Not Found')
        self.assertEqual(self.request(path='/admin/api/diagnostics',owner=True)[0],'200 OK')
        self.assertEqual(self.request(path='/admin/api/diagnostics',owner=True,method='POST')[0],'404 Not Found')
        self.assertEqual(self.file.read_bytes(),original)
        self.assertIn(b'Meshable Admin Control Center',self.request(path='/admin',owner=True)[2])
        self.assertEqual(json.loads(self.request(path='/api/v1/releases')[2]),{'releases':[],'flashing_enabled':False})

    def test_private_paths_deny_even_owner_and_legacy(self):
        for path in ('/sample.private', '/nested/sample.PRIVATE', '/admin/sample.private',
                     '/admin/sample.private.bak', '/admin/sample.private/extra',
                     '/static/sample.private', '/admin/admin-access.txt', '/admin/query-reviewed.txt',
                     '/admin/.access-test.private'):
            for method in ('GET', 'HEAD', 'POST'):
                self.assertEqual(self.request(path=path, method=method, owner=True)[0], '404 Not Found')

    def test_legacy_access_rotates_and_old_review_is_not_promoted(self):
        old = self.query()
        legacy = self.base / access.LEGACY_NAME
        self.file.rename(legacy)
        (self.base / 'query-reviewed.txt').write_bytes(access.REVIEW_CONTENT)
        self.assertEqual(self.request(old)[0], '503 Service Unavailable')
        self.assertTrue(access.provision(str(self.base), refresh_expired=True))
        self.assertFalse(legacy.exists())
        self.assertNotEqual(old, self.query())
        self.assertEqual(self.request(old)[0], '403 Forbidden')
        with access.locked(self.base) as fd:
            self.assertFalse(access.reviewed_file(fd))
        self.assertEqual(self.request(self.query())[0], '200 OK')

    def test_invalid_or_partial_migration_fails_closed(self):
        good = self.query()
        legacy = self.base / access.LEGACY_NAME
        legacy.write_text('invalid legacy record'); legacy.chmod(0o600)
        with self.assertRaises(ValueError):
            access.provision(str(self.base), refresh_expired=True)
        self.assertEqual(self.query(), good)
        self.assertEqual(self.request(good)[0], '503 Service Unavailable')
        legacy.write_bytes(self.file.read_bytes())
        with patch.object(access.os, 'unlink', side_effect=OSError('synthetic')):
            with self.assertRaises(ValueError):
                access.provision(str(self.base), refresh_expired=True)
        self.assertEqual(self.request(self.query())[0], '503 Service Unavailable')
        self.assertTrue(access.provision(str(self.base), refresh_expired=True))
        self.assertFalse(legacy.exists())
        self.assertEqual(self.request(self.query())[0], '200 OK')

    def test_disabled_or_missing_state(self):
        good=self.query()
        with patch.dict(os.environ,{'MESHABLE_DIAGNOSTICS_QUERY_REVIEWED':'0'}):
            self.assertEqual(self.request(good)[0],'503 Service Unavailable')
        self.file.unlink(); self.assertEqual(self.request(good)[0],'503 Service Unavailable')
        self.assertFalse(self.file.exists())

    def test_expiry_and_refresh(self):
        with access.locked(self.base) as fd:
            _, issued, expires=access.read_state(fd)
        good=self.query(); old=self.file.read_bytes()
        with patch.object(access.time,'time',return_value=expires):
            self.assertEqual(self.request(good)[0],'403 Forbidden')
            self.assertEqual(self.file.read_bytes(),old)
            self.assertTrue(access.provision(str(self.base),refresh_expired=True))
            self.assertFalse(access.provision(str(self.base),refresh_expired=True))
            self.assertEqual(self.request(good)[0],'403 Forbidden')
            self.assertEqual(self.request(self.query())[0],'200 OK')
        with patch.object(access.time,'time',return_value=issued-1):
            self.assertEqual(self.request(self.query())[0],'403 Forbidden')

    def test_file_identity_and_permissions(self):
        good=self.query(); original=self.file.read_bytes()
        self.file.chmod(0o644); self.assertEqual(self.request(good)[0],'503 Service Unavailable')
        self.file.chmod(0o600); self.base.chmod(0o755)
        self.assertEqual(self.request(good)[0],'503 Service Unavailable'); self.base.chmod(0o700)
        other=self.base/'other'; os.link(self.file,other)
        self.assertEqual(self.request(good)[0],'503 Service Unavailable'); other.unlink()
        self.file.rename(other); self.file.symlink_to(other)
        self.assertEqual(self.request(good)[0],'503 Service Unavailable')
        self.file.unlink(); other.rename(self.file)
        self.assertEqual(self.file.read_bytes(),original)
        self.assertEqual(self.request(good)[0],'200 OK')

    def test_concurrent_requests_one_winner(self):
        good=self.query()
        with ThreadPoolExecutor(max_workers=8) as pool:
            statuses=list(pool.map(lambda _: self.request(good)[0],range(12)))
        self.assertEqual(statuses.count('200 OK'),1)
        self.assertTrue(set(statuses)<={'200 OK','403 Forbidden','503 Service Unavailable'})

    def test_cross_process_lock_and_external_cli_rejected(self):
        script=Path(__file__).resolve().parents[1]/'setup_diagnostics.py'
        good=self.query(); original=self.file.read_bytes()
        code = 'import fcntl,os,sys; fd=os.open(sys.argv[1],os.O_RDONLY); fcntl.flock(fd,fcntl.LOCK_EX|fcntl.LOCK_NB)'
        with access.locked(self.base):
            proc=subprocess.run([sys.executable,'-c',code,str(self.base)],capture_output=True,timeout=10)
            self.assertNotEqual(proc.returncode,0)
        proc=subprocess.run([sys.executable,'-c',code,str(self.base)],capture_output=True,timeout=10)
        self.assertEqual(proc.returncode,0)
        proc=subprocess.run([sys.executable,str(script),str(self.base),'--rotate'],capture_output=True,timeout=10)
        self.assertNotEqual(proc.returncode,0)
        self.assertNotIn(good[6:].encode(),proc.stderr)
        self.assertEqual(self.file.read_bytes(),original)

    def test_uncertain_rotation_no_report(self):
        good=self.query()
        with patch.object(access.os,'replace',side_effect=OSError('synthetic')):
            self.assertEqual(self.request(good)[0],'503 Service Unavailable')
        self.assertEqual(self.query(),good)
        self.assertEqual(self.request(good)[0],'503 Service Unavailable')
        self.assertTrue(access.provision(str(self.base), refresh_expired=True))
        self.assertEqual(self.request(good)[0],'403 Forbidden')
        self.assertEqual(self.request(self.query())[0],'200 OK')

    def test_report_failure_consumes(self):
        good=self.query()
        with patch.object(reports,'smoke',side_effect=RuntimeError('synthetic private exception')):
            status,_,body=self.request(good)
        self.assertEqual(status,'503 Service Unavailable'); self.assertNotIn(b'synthetic private exception',body)
        self.assertEqual(self.request(good)[0],'403 Forbidden')

    def test_private_path_rejects_source_and_candidate_directory(self):
        for path in (access.APP_ROOT,access.APP_ROOT.parent,self.admin,self.admin/'sub',Path('relative')):
            with self.assertRaises(ValueError): access.private_path(str(path))

    def test_drift_is_not_reported_as_pass(self):
        before = self.file.read_bytes()
        query = self.query()
        with patch.object(self.app,'deployment_acceptance',return_value=(dict(self.app.identity,package_match=False), {'current_file_build_id':'unavailable','manifest_matches_disk':False,'loaded_version_matches_disk':False})), patch.object(access, 'probe_http') as probe:
            status, _, body = self.request(query)
            self.assertEqual(status, '503 Service Unavailable')
            self.assertEqual(json.loads(body)['error'], 'deployment_identity_mismatch')
            self.assertIn('file_repairs', json.loads(body))
            probe.assert_not_called()
        self.assertEqual(self.file.read_bytes(), before)
        self.assertEqual(self.request(query)[0], '200 OK')

    def test_generation_loss_during_proof_suspends_redemption(self):
        query = self.query()
        before = self.file.read_bytes()
        with patch.object(self.app, 'diagnostics_accepted', side_effect=[True, True, False]):
            status, _, body = self.request(query)
        self.assertEqual(status, '503 Service Unavailable')
        self.assertEqual(json.loads(body)['error'], 'deployment_identity_mismatch')
        self.assertIn('file_repairs', json.loads(body))
        self.assertEqual(self.file.read_bytes(), before)
        self.assertTrue((self.base / access.PENDING_NAME).is_file())
        self.assertEqual(self.request(query)[0], '503 Service Unavailable')


class GithubReportTests(unittest.TestCase):
    def test_opt_in_and_allowlist(self):
        with patch.dict(os.environ,{'MESHABLE_DIAGNOSTICS_GITHUB':'0'}), patch.object(reports,'public_json') as fetch:
            self.assertEqual(reports.github_status(),{'state':'not_enabled'}); fetch.assert_not_called()
        data={'workflow_runs':[{'id':123,'head_sha':'a'*40,'status':'completed','conclusion':'failure','private':'DO NOT RETURN'}]}
        with patch.dict(os.environ,{'MESHABLE_DIAGNOSTICS_GITHUB':'1'}), patch.object(reports,'public_json',side_effect=[{'sha':'b'*40},data]):
            result=reports.github_status()
        self.assertEqual(result['latest_run'],{'id':123,'head_commit':'a'*40,'matches_main':False,'status':'completed','conclusion':'failure'})
        self.assertNotIn('private',str(result))

    def test_failure_and_malformed_response(self):
        with patch.dict(os.environ,{'MESHABLE_DIAGNOSTICS_GITHUB':'1'}):
            for outcome in (OSError('synthetic'), {'sha':'bad'}, None):
                with patch.object(reports,'public_json',side_effect=[outcome]):
                    self.assertEqual(reports.github_status(),{'state':'unavailable'})
            with self.assertRaises(ValueError): reports.public_json('/unexpected')


@unittest.skipUnless(os.name == 'posix', 'Requires POSIX private filesystem')
class AutomaticDiagnosticsTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(); self.addCleanup(tmp.cleanup)
        self.home = Path(tmp.name)
        self.root = self.home/'app'; self.root.mkdir()
        self.docroot = self.home/'public_html'; self.docroot.mkdir()
        self.base = self.root/access.AUTO_DIRECTORY
        self.file = self.base/access.NAME
        self.marker = self.base/access.REVIEW_NAME
        env = patch.dict(os.environ, {}, clear=False); env.start(); self.addCleanup(env.stop)
        for key in ('MESHABLE_DIAGNOSTICS_DIR', 'MESHABLE_DIAGNOSTICS_QUERY_REVIEWED',
                    'MESHABLE_DIAGNOSTICS_AUTO', 'MESHABLE_ADMIN_DIR', 'MESHABLE_DIAGNOSTICS_GITHUB'):
            os.environ.pop(key, None)
        for target, value in (('APP_ROOT', self.root), ('site_root', lambda: self.root), ('probe_http', lambda url: fake_probe(self.root, url))):
            p=patch.object(access,target,value); p.start(); self.addCleanup(p.stop)
        self.app = create_app()
        child = patch('app.application.build_host_report._child', return_value='observed'); child.start(); self.addCleanup(child.stop)

    def request(self, path='/deployment', query='', **kwargs):
        env = {}; setup_testing_defaults(env)
        env.update(PATH_INFO=path, QUERY_STRING=query, REQUEST_METHOD='GET', HTTP_HOST='meshable.org',
                   DOCUMENT_ROOT=str(self.docroot), **{'wsgi.url_scheme':'https'})
        env.update(kwargs); response=[]
        body=b''.join(self.app(env,lambda status,headers:response.extend((status,dict(headers)))))
        return response[0], response[1], body

    def issue(self):
        return self.file.read_text().splitlines()[1].split('#',1)[1]

    def review(self):
        self.marker.write_bytes(access.REVIEW_CONTENT); self.marker.chmod(0o600)

    def test_zero_command_first_visit_and_gate(self):
        self.assertFalse(self.base.exists())
        status, headers, body=self.request()
        self.assertEqual(status,'200 OK'); self.assertEqual(headers['X-Meshable-Diagnostics-Setup'],'ready')
        self.assertEqual(self.base.stat().st_mode&0o777,0o700)
        self.assertEqual(self.file.stat().st_mode&0o777,0o600)
        token=self.issue(); original=self.file.read_bytes()
        self.assertNotIn(token.encode(),body); self.assertNotIn(str(self.home).encode(),body)
        self.assertEqual(self.request(access.PATH,token)[0],'503 Service Unavailable')
        self.assertEqual(self.file.read_bytes(),original)
        self.review()
        self.assertEqual(self.request()[1]['X-Meshable-Diagnostics-Setup'],'ready')
        self.assertEqual(self.file.read_bytes(),original)
        status,headers,body=self.request(access.PATH,token)
        self.assertEqual(status,'200 OK'); self.assertTrue(json.loads(body)['all_local_checks_pass'])
        self.assertFalse(json.loads(body)['flashing_enabled']); self.assertNotIn(token[6:].encode(),body)
        self.assertEqual(headers['Cache-Control'],'no-store')
        self.assertNotEqual(self.issue(),token)
        self.assertEqual(self.request(access.PATH,token)[0],'403 Forbidden')
        self.marker.unlink()
        self.assertEqual(self.request(access.PATH,self.issue())[0],'503 Service Unavailable')

    def test_marker_free_fragment_diagnostic_and_migration(self):
        self.assertEqual(self.request()[1]['X-Meshable-Diagnostics-Setup'], 'ready')
        token = self.issue()
        self.assertFalse(self.marker.exists())
        self.file.write_text(self.file.read_text().replace('#token=', '?token='))
        self.assertEqual(self.request()[1]['X-Meshable-Diagnostics-Setup'], 'ready')
        new = self.issue(); self.assertNotEqual(token, new)
        status, headers, body = self.request(access.PATH)
        self.assertEqual(status, '200 OK'); self.assertIn(b'diagnostic-access.js', body)
        self.assertIn("script-src 'self'", headers['Content-Security-Policy'])
        self.assertEqual(self.issue(), new)
        def post(q, **extra):
            fields = dict(REQUEST_METHOD='POST', HTTP_ORIGIN=access.ORIGIN,
                HTTP_X_MESHABLE_ADMIN='diagnostic-access-v1', CONTENT_TYPE='application/octet-stream',
                CONTENT_LENGTH='64', **{'wsgi.input':io.BytesIO(q[6:].encode())})
            fields.update(extra)
            return self.request(access.PATH, **fields)
        self.assertEqual(post(new, HTTP_ORIGIN='https://other.test')[0], '403 Forbidden')
        self.assertEqual(post(token)[0], '403 Forbidden')
        self.assertEqual(self.issue(), new)
        status, headers, body = post(new)
        self.assertEqual(status, '200 OK'); self.assertNotIn('Set-Cookie',headers)
        self.assertTrue(json.loads(body)['all_local_checks_pass'])
        self.assertNotIn(new[6:].encode(),body)
        self.assertEqual(post(new)[0], '403 Forbidden')

    def test_review_marker_line_endings_and_rejection(self):
        self.request()
        for valid in access.REVIEW_VARIANTS:
            with self.subTest(valid=valid):
                self.marker.write_bytes(valid); self.marker.chmod(0o600)
                self.assertEqual(self.request()[1]['X-Meshable-Diagnostics-Setup'], 'ready')
                old = self.issue()
                self.assertEqual(self.request(access.PATH,old)[0], '200 OK')
                self.assertEqual(self.request(access.PATH,old)[0], '403 Forbidden')
        for invalid in (b'', b'wrong', b' ' + access.REVIEW_CONTENT, access.REVIEW_CONTENT + b' ',
                        access.REVIEW_CONTENT + b'\n\n', access.REVIEW_CONTENT + b'\r',
                        b'\xef\xbb\xbf' + access.REVIEW_CONTENT, access.REVIEW_CONTENT + b'\x00'):
            with self.subTest(invalid=invalid):
                self.marker.write_bytes(invalid)
                self.assertEqual(self.request()[1]['X-Meshable-Diagnostics-Setup'], 'ready')
                old = self.issue()
                self.assertEqual(self.request(access.PATH,old)[0], '503 Service Unavailable')
                self.assertEqual(self.issue(),old)

    def test_expired_refresh_on_ordinary_visit_not_redemption(self):
        self.request(); self.review(); old=self.issue()
        with access.locked(self.base) as fd:
            _,issued,expires=access.read_state(fd)
        with patch.object(access.time,'time',return_value=expires):
            self.assertEqual(self.request(access.PATH,old)[0],'403 Forbidden')
            self.assertEqual(self.issue(),old)
            self.assertEqual(self.request()[1]['X-Meshable-Diagnostics-Setup'],'ready')
            new=self.issue(); self.assertNotEqual(old,new)
            self.request(); self.assertEqual(self.issue(),new)
            self.assertEqual(self.request(access.PATH,new)[0],'200 OK')

    def test_no_outside_storage_and_tracking_query(self):
        outside = self.home/'old'
        outside.mkdir(mode=0o700)
        sentinel = outside/access.NAME; sentinel.write_text('untouched external data')
        with patch.dict(os.environ, {'MESHABLE_DIAGNOSTICS_DIR': str(outside)}):
            status, headers, body = self.request()
            self.assertEqual(headers['X-Meshable-Diagnostics-Setup'], 'external_configuration_disabled')
            self.assertIn(b'old external diagnostics setting', body)
            self.assertFalse(self.base.exists())
            self.assertEqual(self.request(access.PATH, 'token='+'0'*64)[0], '503 Service Unavailable')
        self.assertEqual(sentinel.read_text(), 'untouched external data')
        self.assertEqual(self.request(query='utm_source=chatgpt.com', DOCUMENT_ROOT='/untrusted')[1]['X-Meshable-Diagnostics-Setup'], 'ready')
        self.assertTrue(self.file.exists())
        self.assertFalse((self.home/access.AUTO_DIRECTORY).exists())

    def test_untrusted_requests_never_provision(self):
        for kw in ({'HTTP_HOST':'evil.example'}, {'wsgi.url_scheme':'http','HTTP_X_FORWARDED_PROTO':'https'},
                   {'REQUEST_METHOD':'HEAD'}, {'REQUEST_METHOD':'POST'}, {'HTTP_SEC_PURPOSE':'prefetch'}):
            status,headers,_=self.request(**kw); self.assertFalse(self.base.exists())
            if 'wsgi.url_scheme' in kw:
                self.assertEqual(status,'308 Permanent Redirect')
                self.assertNotIn('X-Meshable-Diagnostics-Setup',headers)
            elif 'HTTP_HOST' in kw:
                self.assertEqual(headers['X-Meshable-Diagnostics-Setup'],'canonical_https_required')
        self.request(query='build='+self.app.build_id); self.assertFalse(self.base.exists())
        self.request('/'); self.assertFalse(self.base.exists())
        self.request(access.PATH,'token='+'0'*64); self.assertFalse(self.base.exists())
        with patch.dict(os.environ,{'MESHABLE_DIAGNOSTICS_AUTO':'0'}):
            self.assertEqual(self.request()[1]['X-Meshable-Diagnostics-Setup'],'disabled')
            self.assertFalse(self.base.exists())

    def test_directory_alias_and_candidate_overlap_denied(self):
        outside = self.home/'outside'; outside.mkdir(mode=0o700)
        self.base.symlink_to(outside, target_is_directory=True)
        self.assertEqual(self.request()[1]['X-Meshable-Diagnostics-Setup'],'unsafe_site_directory')
        self.assertFalse((outside/access.NAME).exists()); self.base.unlink()
        with patch.dict(os.environ,{'MESHABLE_ADMIN_DIR':str(self.base)}):
            self.assertEqual(self.request()[1]['X-Meshable-Diagnostics-Setup'],'candidate_directory_overlap')
            self.assertFalse(self.base.exists())

    def elapse_retry(self):
        # Simulate passage of the cooldown without sleeping or weakening the production check.
        marker = self.base / access.PENDING_NAME
        if marker.exists():
            stamp = marker.stat().st_mtime - access.RETRY_SECONDS - 1
            os.utime(marker, (stamp, stamp))

    def test_valid_token_observation_has_no_probe_or_write(self):
        with patch.object(access, 'probe_http', side_effect=lambda url: fake_probe(self.root, url)) as probe:
            self.request()
            self.assertEqual(probe.call_count, 3)
            before = self.file.stat(); old = self.issue()
            for _ in range(10):
                self.assertEqual(self.request()[1]['X-Meshable-Diagnostics-Setup'], 'ready')
            self.assertEqual(probe.call_count, 3)
            self.assertEqual(self.file.stat().st_ino, before.st_ino)
            self.assertEqual(self.file.stat().st_mtime_ns, before.st_mtime_ns)
            self.assertEqual(self.issue(), old)
            self.review()
            self.assertEqual(self.request(access.PATH, old)[0], '200 OK')
            self.assertEqual(probe.call_count, 6)
            self.assertNotEqual(self.issue(), old)

    def test_setup_page_and_unconfigured_admin_do_not_grant_owner_access(self):
        self.assertFalse(self.base.exists())
        self.assertEqual(self.request('/admin/setup', REQUEST_METHOD='HEAD')[0], '200 OK')
        self.assertFalse(self.base.exists())
        self.assertNotEqual(self.request('/admin/setup', REQUEST_METHOD='POST')[0], '200 OK')
        self.assertFalse(self.base.exists())
        status, headers, body = self.request('/admin')
        self.assertEqual(status,'200 OK'); self.assertIn(b'Administration setup.', body)
        self.assertNotIn(b'id="admin-upload"', body)
        self.assertIn(b'Owner access uses a separate private file',body)
        self.assertNotIn(b'Generate owner credentials locally',body)
        self.assertNotIn(b'Sign in to owner administration',body)
        self.assertNotIn(b'Open owner administration',body)
        self.assertTrue(self.file.is_file())
        self.assertNotIn(self.issue().encode(),body)
        self.assertEqual(self.request('/admin/api/candidates')[0],'503 Service Unavailable')

    def test_failed_automatic_attempt_cooldown(self):
        with patch.object(access,'probe_http',side_effect=TimeoutError('synthetic')) as probe:
            self.assertEqual(self.request()[1]['X-Meshable-Diagnostics-Setup'],'http_probe_unavailable')
            for _ in range(10):
                self.assertEqual(self.request()[1]['X-Meshable-Diagnostics-Setup'],'retry_later')
            self.assertEqual(probe.call_count,1)
            self.assertFalse(self.file.exists())
        self.elapse_retry()
        self.assertEqual(self.request()[1]['X-Meshable-Diagnostics-Setup'],'ready')
        self.assertTrue(self.file.exists())

    def test_denial_gate_and_visible_failure(self):
        for outcome in (200, 301, 404, 500):
            self.elapse_retry()
            def probe(url):
                return (outcome, b'not denied') if url.endswith('.private') else fake_probe(self.root, url)
            with patch.object(access, 'probe_http', side_effect=probe):
                status, headers, body = self.request()
                self.assertEqual(headers['X-Meshable-Diagnostics-Setup'], 'private_http_denial_unverified')
                self.assertIn(b'HTTP 403 denial', body)
                self.assertFalse(self.file.exists())
                self.assertFalse(list(self.root.glob('meshable-probe-*')))
                self.assertFalse(list(self.base.glob('meshable-probe-*')))
        self.elapse_retry()
        with patch.object(access, 'probe_http', return_value=(200,b'wrong control')):
            self.assertEqual(self.request()[1]['X-Meshable-Diagnostics-Setup'],'http_mapping_unverified')
        self.elapse_retry()
        with patch.object(access, 'probe_http', side_effect=TimeoutError('private details')):
            status,headers,body=self.request()
            self.assertEqual(headers['X-Meshable-Diagnostics-Setup'],'http_probe_unavailable')
            self.assertNotIn(b'private details',body)
        self.assertFalse(self.file.exists())
        self.elapse_retry()
        self.assertEqual(self.request()[1]['X-Meshable-Diagnostics-Setup'],'ready')
        self.assertTrue(self.file.exists())

    def test_protection_rechecked_before_rotation(self):
        self.request(); self.review(); old=self.issue(); original=self.file.read_bytes()
        with patch.object(access, 'probe_http', return_value=(404,b'')) as probe:
            self.assertEqual(self.request(access.PATH,'token='+'0'*64)[0],'403 Forbidden')
            probe.assert_not_called()
            self.assertEqual(self.request(access.PATH,old)[0],'503 Service Unavailable')
            self.assertEqual(self.file.read_bytes(),original)
        self.assertEqual(self.request(access.PATH,old)[0],'503 Service Unavailable')
        self.assertEqual(self.request()[1]['X-Meshable-Diagnostics-Setup'],'retry_later')
        self.elapse_retry()
        self.assertEqual(self.request()[1]['X-Meshable-Diagnostics-Setup'],'ready')
        self.assertNotEqual(self.issue(),old)
        self.assertEqual(self.request(access.PATH,old)[0],'403 Forbidden')
        self.assertEqual(self.request(access.PATH,self.issue())[0],'200 OK')

    def test_interrupted_proof_requires_recovery_rotation(self):
        self.request(); self.review(); old = self.issue()
        with access.locked(self.base) as fd:
            self.assertFalse(access.begin_proof(fd))
        self.assertEqual(self.request(access.PATH,old)[0], '503 Service Unavailable')
        self.assertEqual(self.request()[1]['X-Meshable-Diagnostics-Setup'], 'retry_later')
        self.elapse_retry()
        self.assertEqual(self.request()[1]['X-Meshable-Diagnostics-Setup'], 'ready')
        self.assertFalse((self.base/access.PENDING_NAME).exists())
        self.assertNotEqual(old,self.issue())
        self.assertEqual(self.request(access.PATH,old)[0],'403 Forbidden')

    def test_denial_body_must_not_contain_fixture(self):
        def probe(url):
            file = self.root/url.lstrip('/')
            return (403 if file.suffix == '.private' else 200, file.read_bytes())
        with patch.object(access,'probe_http',side_effect=probe):
            self.assertEqual(self.request()[1]['X-Meshable-Diagnostics-Setup'],'private_http_denial_unverified')
        self.assertFalse(self.file.exists())

    def test_unsafe_directory_state_and_review_fail_closed(self):
        self.base.mkdir(mode=0o755)
        self.assertEqual(self.request()[1]['X-Meshable-Diagnostics-Setup'],'unavailable')
        self.assertFalse(self.file.exists()); self.base.chmod(0o700)
        self.request(); old=self.issue()
        self.review(); self.marker.chmod(0o666)
        self.assertEqual(self.request(access.PATH,old)[0],'503 Service Unavailable')
        self.marker.chmod(0o600); other=self.base/'other'; self.marker.rename(other); self.marker.symlink_to(other)
        self.assertEqual(self.request(access.PATH,old)[0],'503 Service Unavailable')
        self.marker.unlink(); other.rename(self.marker)
        with patch.dict(os.environ,{'MESHABLE_DIAGNOSTICS_QUERY_REVIEWED':'0'}):
            self.assertEqual(self.request(access.PATH,old)[0],'503 Service Unavailable')
        self.assertEqual(self.issue(),old)
        self.file.write_text('invalid state'); self.file.chmod(0o600)
        self.assertEqual(self.request()[1]['X-Meshable-Diagnostics-Setup'],'unavailable')
        self.assertEqual(self.file.read_text(),'invalid state')

    def test_concurrent_initialization_preserves_single_valid_state(self):
        with ThreadPoolExecutor(max_workers=8) as pool:
            results=list(pool.map(lambda _: self.request()[0],range(16)))
        self.assertEqual(results,['200 OK']*16)
        token=self.issue(); self.review()
        with ThreadPoolExecutor(max_workers=8) as pool:
            statuses=list(pool.map(lambda _: self.request(access.PATH,token)[0],range(16)))
        self.assertEqual(statuses.count('200 OK'),1)
        self.assertNotEqual(self.issue(),token)

    def test_clock_regression_and_explicit_legacy_selection(self):
        self.request(); old=self.file.read_bytes()
        with access.locked(self.base) as fd:
            _,issued,_=access.read_state(fd)
        with patch.object(access.time,'time',return_value=issued-1):
            self.assertEqual(self.request()[1]['X-Meshable-Diagnostics-Setup'],'unavailable')
            self.assertEqual(self.file.read_bytes(),old)
        with patch.dict(os.environ,{'MESHABLE_DIAGNOSTICS_DIR':str(self.home/'legacy')}):
            self.assertEqual(self.request()[1]['X-Meshable-Diagnostics-Setup'],'external_configuration_disabled')
            self.assertFalse((self.home/'legacy').exists())
        self.assertEqual(self.request('/api/v1/releases')[2],b'{"releases": [], "flashing_enabled": false}')


class ProbeTransportTests(unittest.TestCase):
    def test_fixed_tls_origin_and_no_redirect(self):
        from unittest.mock import MagicMock
        conn = MagicMock()
        response = conn.getresponse.return_value.__enter__.return_value
        response.status = 302; response.read.return_value = b'redirect'
        with patch.object(access.http.client, 'HTTPSConnection', return_value=conn) as connect:
            self.assertEqual(access.probe_http('/meshable-probe-sample.private'), (302,b'redirect'))
        connect.assert_called_once_with('meshable.org', timeout=3)
        conn.request.assert_called_once_with('GET','/meshable-probe-sample.private',headers={'Cache-Control':'no-cache, no-store','Accept-Encoding':'identity'})
        response.read.assert_called_once_with(4097)
        conn.close.assert_called_once_with()
