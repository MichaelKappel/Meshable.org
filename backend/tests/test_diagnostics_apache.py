"""Opt-in local Apache integration; never contacts the deployed site.

Run with MESHABLE_TEST_APACHE=1 on a disposable Linux root test container.
The probe uses real local HTTP instead of production canonical TLS; the app's
production host and TLS selection are separately covered by unit tests.
"""
import http.client
import os
from pathlib import Path
import shutil
import socket
import subprocess
import tempfile
import time
import unittest
from unittest.mock import patch

import source_test_bootstrap  # production entry, once per test interpreter
from app.interfaces import diagnostics as access


@unittest.skipUnless(os.environ.get('MESHABLE_TEST_APACHE') == '1', 'Opt-in isolated Apache integration')
class ApacheProtectionTests(unittest.TestCase):
    def test_real_http_denial_and_recovery(self):
        self.exercise_apache(False)

    def test_full_project_root_denial_and_recovery(self):
        self.exercise_apache(True)

    def exercise_apache(self, full):
        apache = shutil.which('apache2')
        if not apache or os.geteuid() != 0:
            self.fail('Opt-in requires Apache and a disposable root Linux container')
        with tempfile.TemporaryDirectory() as directory:
            base = Path(directory); base.chmod(0o755)
            root = base/'site'
            project = Path(__file__).resolve().parents[2]
            if full:
                shutil.copytree(project, root, ignore=shutil.ignore_patterns('.git','__pycache__','.pytest_cache'))
                # The original handoff root can be mode 700. Make only this
                # disposable public test document root traversable by www-data.
                root.chmod(0o755)
                (root/'.htaccess').unlink()
                # Simulate the stale root website left by prior overlay deployments.
                (root/'app').mkdir(exist_ok=True)
                (root/'app'/'__init__.py').write_text('raise RuntimeError("stale root app")\n')
                code = "import runpy,sys; app=runpy.run_path(sys.argv[1])['application']; assert not app.identity['package_match']; assert not app.startup_detail['root_guard_matches']; from app.interfaces.diagnostics import site_root; from pathlib import Path; assert site_root()==Path(sys.argv[1]).parent"
                subprocess.run([__import__('sys').executable,'-I','-c',code,str(root/'passenger_wsgi.py')],cwd=base,check=True,timeout=20)
            else:
                root.mkdir(mode=0o755)
            config = base/'httpd.conf'
            with socket.socket() as sock:
                sock.bind(('127.0.0.1', 0)); port = sock.getsockname()[1]
            modules = Path('/usr/lib/apache2/modules')
            config.write_text(f'''ServerRoot "{base}"
PidFile "{base}/httpd.pid"
Listen 127.0.0.1:{port}
ServerName localhost
LoadModule mpm_event_module "{modules}/mod_mpm_event.so"
LoadModule authz_core_module "{modules}/mod_authz_core.so"
LoadModule rewrite_module "{modules}/mod_rewrite.so"
LoadModule dir_module "{modules}/mod_dir.so"
LoadModule autoindex_module "{modules}/mod_autoindex.so"
DirectoryIndex index.html
User www-data
Group www-data
ErrorLog "{base}/error.log"
DocumentRoot "{root}"
<Directory "{root}">
    AllowOverride All
    Require all granted
    Options -Indexes +FollowSymLinks
</Directory>
''')
            server = subprocess.Popen([apache, '-f', str(config), '-DFOREGROUND'], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            def probe(url, *, method='GET'):
                conn = http.client.HTTPConnection('127.0.0.1', port, timeout=2)
                try:
                    conn.request(method, url)
                    with conn.getresponse() as response:
                        return response.status, response.read(4097)
                finally:
                    conn.close()
            try:
                for _ in range(50):
                    if server.poll() is not None:
                        self.fail('Local Apache exited before readiness')
                    try:
                        probe('/missing'); break
                    except OSError:
                        time.sleep(.05)
                else:
                    self.fail('Local Apache did not start')
                runtime = root/access.AUTO_DIRECTORY
                with patch.object(access,'APP_ROOT',root/'backend' if full else root), patch.object(access,'site_root', wraps=access.site_root if full else lambda: root), patch.object(access,'probe_http',side_effect=probe), patch.dict(os.environ,{},clear=False):
                    os.environ.pop('MESHABLE_ADMIN_DIR',None)
                    # Missing .htaccess: the positive control succeeds but root
                    # private fixture is exposed. No real capability is created.
                    with self.assertRaisesRegex(access.SetupBlocked,'private_http_denial_unverified'):
                        access.provision(str(runtime),refresh_expired=True)
                    self.assertFalse((runtime/access.NAME).exists())
                    rule = (project if full else project/'backend')/'.htaccess'
                    shutil.copyfile(rule, root/'.htaccess')
                    self.assertTrue(access.provision(str(runtime),refresh_expired=True))
                    # This Apache-only server deliberately has no Passenger registration.
                    # The root must fail closed, with actionable text rather than a listing.
                    status, body = probe('/')
                    self.assertEqual(status, 403)
                    self.assertIn(b'hosting-managed Python application registration', body)
                    if not full:
                        (root/'app').mkdir(exist_ok=True)
                        (root/'app'/'sample.py').write_text('harmless source fixture')
                        (root/'requirements.txt').write_text('harmless dependency fixture')
                        for url in ('/app/sample.py', '/requirements.txt'):
                            self.assertEqual(probe(url)[0],403,url)
                    if full:
                        for url in ('/CMakeLists.txt','/.uai/index.uai','/backend/app/interfaces/http.py','/docs/long-term-memory/index.md','/app/__init__.py','/meshable-diagnostics/admin-access.private'):
                            self.assertEqual(probe(url)[0],403,url)
                        self.assertFalse((root/'backend'/access.AUTO_DIRECTORY).exists())
                    from app.interfaces import admin
                    with patch.object(admin,'candidate_root',return_value=root):
                        candidate=admin.configured_dir(create=True)
                        self.assertEqual(candidate,root/'meshable-private')
                        self.assertTrue(admin.candidate_protection(candidate))
                        self.assertFalse(list(candidate.glob('meshable-probe-*')))
                        # Harmless ordinary file, directory, case and query variants.
                        fixture=candidate/'sample.txt'; fixture.write_text('harmless candidate fixture'); fixture.chmod(0o644)
                        for url in ('/meshable-private','/meshable-private/','/meshable-private/sample.txt','/meshable-private/sample.txt?download=1'):
                            for method in ('GET','HEAD'):
                                status,body=probe(url,method=method)
                                self.assertEqual(status,403,(url,method)); self.assertNotIn(b'harmless candidate fixture',body)
                        # Test the Apache guard independently of mode 700. Only a
                        # disposable harmless fixture is ever present here.
                        candidate.chmod(0o755)
                        ledger = candidate/'build-jobs'; ledger.mkdir(mode=0o755)
                        state = ledger/'state.json'; state.write_text('harmless job ledger fixture'); state.chmod(0o644)
                        log = ledger/'preflight.log'; log.write_text('harmless private log fixture'); log.chmod(0o644)
                        for method in ('GET','HEAD'):
                            self.assertEqual(probe('/meshable-private/sample.txt',method=method)[0],403)
                            for url in ('/meshable-private/build-jobs/state.json', '/meshable-private/build-jobs/state.json?download=1', '/meshable-private/build-jobs/preflight.log', '/meshable-private/build-jobs/preflight.log?download=1'):
                                status, body = probe(url,method=method)
                                self.assertEqual(status,403); self.assertNotIn(b'harmless job ledger fixture',body); self.assertNotIn(b'harmless private log fixture',body)
                        (root/'.htaccess').unlink()
                        self.assertEqual(probe('/meshable-private/sample.txt'),(200,b'harmless candidate fixture'))
                        self.assertEqual(probe('/meshable-private/build-jobs/state.json'),(200,b'harmless job ledger fixture'))
                        self.assertEqual(probe('/meshable-private/build-jobs/preflight.log'),(200,b'harmless private log fixture'))
                        log.unlink(); state.unlink(); ledger.rmdir()
                        shutil.copyfile(rule,root/'.htaccess')
                        candidate.chmod(0o700); fixture.unlink()
                        self.assertTrue(admin.candidate_protection(candidate))
                    with access.locked(runtime) as fd:
                        old,_,_ = access.read_state(fd)
                    self.assertFalse(list(root.glob('meshable-probe-*')))
                    self.assertFalse(list(runtime.glob('meshable-probe-*')))
                    # Actual harmless direct variants exercise Apache, not WSGI.
                    for name in ('sample.private','sample.PRIVATE','sample.private.bak','admin-access.txt'):
                        file = root/name; file.write_text('harmless fixture')
                        self.assertEqual(probe('/'+name)[0],403)
                        file.unlink()
                    (root/'.htaccess').unlink()
                    with self.assertRaisesRegex(access.SetupBlocked,'private_http_denial_unverified'):
                        access.redeem(str(runtime),old)
                    self.assertTrue((runtime/access.PENDING_NAME).is_file())
                    shutil.copyfile(rule,root/'.htaccess')
                    with self.assertRaisesRegex(ValueError,'fresh provisioning'):
                        access.redeem(str(runtime),old)
                    self.assertTrue(access.provision(str(runtime),refresh_expired=True))
                    self.assertFalse(access.redeem(str(runtime),old))
                    with access.locked(runtime) as fd:
                        fresh,_,_ = access.read_state(fd)
                    self.assertTrue(access.redeem(str(runtime),fresh))
                    self.assertFalse(access.redeem(str(runtime),fresh))
            finally:
                server.terminate()
                try:
                    server.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    server.kill(); server.wait()

    def test_complete_project_apache_wsgi_proxy_surrogate(self):
        """Actual Apache + canonical WSGI worker over loopback, NOT Passenger.

        ProxyPassMatch is a test-only routing adapter for explicit public URLs;
        raw files and random fixtures still traverse Apache's real .htaccess.
        Canonical HTTPS metadata is simulated inside the loopback-only worker.
        """
        import json
        import sys
        from contextlib import ExitStack
        apache = shutil.which('apache2')
        if not apache or os.geteuid() != 0:
            self.fail('Opt-in requires Apache and a disposable root Linux container')
        project = Path(__file__).resolve().parents[2]
        with tempfile.TemporaryDirectory() as directory, ExitStack() as cleanup:
            base = Path(directory); base.chmod(0o755)
            root = base/'site'
            shutil.copytree(project, root, ignore=shutil.ignore_patterns('.git','__pycache__','.pytest_cache'))
            # Same isolated public-site precondition as the Apache-only test.
            root.chmod(0o755)
            for guard in (root/'.htaccess', root/'backend/.htaccess'):
                with guard.open('ab') as stream:
                    stream.write(b'\n# Synthetic host-managed overlay (no paths or credentials)\n')
            def free_port():
                with socket.socket() as sock:
                    sock.bind(('127.0.0.1',0)); return sock.getsockname()[1]
            apache_port, wsgi_port = free_port(), free_port()
            while wsgi_port == apache_port:
                wsgi_port = free_port()
            worker_code = r'''
import http.client, os, runpy, sys
from wsgiref.simple_server import make_server, WSGIRequestHandler
from socketserver import ThreadingMixIn
from wsgiref.simple_server import WSGIServer
from pathlib import Path
for key in ('MESHABLE_ADMIN_DIR','MESHABLE_DIAGNOSTICS_AUTO','MESHABLE_DIAGNOSTICS_DIR','MESHABLE_DIAGNOSTICS_QUERY_REVIEWED','MESHABLE_DIAGNOSTICS_GITHUB'):
    os.environ.pop(key,None)
portal=runpy.run_path(sys.argv[1])['application']
from app.interfaces import diagnostics
assert diagnostics.site_root()==Path(sys.argv[1]).parent.parent
assert portal.identity['package_match']
def probe(path):
    conn=http.client.HTTPConnection('127.0.0.1',int(sys.argv[2]),timeout=2)
    try:
        conn.request('GET',path)
        with conn.getresponse() as response:
            return response.status,response.read(4097)
    finally:
        conn.close()
diagnostics.probe_http=probe
class Quiet(WSGIRequestHandler):
    def log_message(self,*args): pass
class Server(ThreadingMixIn,WSGIServer):
    daemon_threads=True
def app(env,start):
    env.update(HTTP_HOST='meshable.org',**{'wsgi.url_scheme':'https'})
    return portal(env,start)
with make_server('127.0.0.1',int(sys.argv[3]),app,server_class=Server,handler_class=Quiet) as server:
    server.serve_forever()
'''
            def stop(proc):
                proc.terminate()
                try: proc.wait(timeout=5)
                except subprocess.TimeoutExpired: proc.kill(); proc.wait()
            worker = subprocess.Popen([sys.executable,'-I','-c',worker_code,str(root/'backend/passenger_wsgi.py'),str(apache_port),str(wsgi_port)],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
            cleanup.callback(stop,worker)
            modules=Path('/usr/lib/apache2/modules')
            config=base/'httpd.conf'
            config.write_text(f'''ServerRoot "{base}"
PidFile "{base}/httpd.pid"
Listen 127.0.0.1:{apache_port}
ServerName localhost
LoadModule mpm_event_module "{modules}/mod_mpm_event.so"
LoadModule authz_core_module "{modules}/mod_authz_core.so"
LoadModule rewrite_module "{modules}/mod_rewrite.so"
LoadModule dir_module "{modules}/mod_dir.so"
LoadModule autoindex_module "{modules}/mod_autoindex.so"
LoadModule proxy_module "{modules}/mod_proxy.so"
LoadModule proxy_http_module "{modules}/mod_proxy_http.so"
ProxyRequests Off
ProxyPassMatch "^/((?:|docs/?|deployment|health/(?:live|ready)|api/v1/(?:deployment(?:/acceptance)?|releases)|static/site\\.css|admin(?:/setup|/access|/owner-access|/logout|/api/candidates)?))$" "http://127.0.0.1:{wsgi_port}/$1"
DirectoryIndex index.html
User www-data
Group www-data
ErrorLog "{base}/error.log"
DocumentRoot "{root}"
<Directory "{root}">
    AllowOverride All
    Require all granted
    Options -Indexes +FollowSymLinks
</Directory>
''')
            server=subprocess.Popen([apache,'-f',str(config),'-DFOREGROUND'],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
            cleanup.callback(stop,server)
            def request(url,method='GET',headers=None,body=None):
                conn=http.client.HTTPConnection('127.0.0.1',apache_port,timeout=20)
                try:
                    conn.request(method,url,body=body,headers=headers or {})
                    with conn.getresponse() as response:
                        return response.status,dict(response.getheaders()),response.read(2_000_001)
                finally: conn.close()
            for _ in range(60):
                if worker.poll() is not None or server.poll() is not None:
                    self.fail('Apache/WSGI surrogate exited before readiness')
                try:
                    if request('/health/live')[0]==200: break
                except OSError: pass
                time.sleep(.05)
            else: self.fail('Apache/WSGI surrogate did not become live')
            self.assertEqual(request('/')[0],200)
            self.assertEqual(request('/docs')[2],request('/docs/')[2])
            self.assertEqual(request('/static/site.css')[2],(root/'backend/app/static/site.css').read_bytes())
            self.assertEqual(request('/health/ready')[0],200)
            accepted=json.loads(request('/api/v1/deployment/acceptance')[2]); self.assertTrue(accepted['identity']['package_match'])
            self.assertTrue(accepted['detail']['root_host_overlay_present']); self.assertTrue(accepted['detail']['backend_host_overlay_present'])
            self.assertEqual(request('/admin/setup',method='HEAD')[2],b'')
            runtime=root/access.AUTO_DIRECTORY; self.assertFalse(runtime.exists())
            self.assertEqual(request('/admin')[0],200)
            self.assertTrue((runtime/access.NAME).is_file())
            query=(runtime/access.NAME).read_text().splitlines()[1].split('#',1)[1]
            self.assertEqual(request('/admin/api/candidates')[0],503)
            for path in ('/backend/app/interfaces/http.py','/.uai/index.uai',
                         '/meshable-diagnostics/admin-access.private',
                         '/meshable-diagnostics/admin-access.private?download=1',
                         '/meshable-diagnostics/owner-access.private','/CMakeLists.txt'):
                for method in ('GET', 'HEAD'):
                    status, _, body = request(path, method=method)
                    self.assertEqual(status, 403, (path, method))
                    self.assertNotIn(query.encode(), body)
                    if method == 'HEAD':
                        self.assertEqual(body, b'')
            diag_headers={'Origin':access.ORIGIN,'X-Meshable-Admin':'diagnostic-access-v1','Content-Type':'application/octet-stream'}
            status, headers, body=request('/admin/access','POST',diag_headers,query[6:].encode('ascii'))
            self.assertEqual(status,200); report=json.loads(body); self.assertTrue(report['all_local_checks_pass'])
            self.assertFalse(report['flashing_enabled']); self.assertNotIn(query.encode(),body)
            self.assertEqual(request('/admin/access','POST',diag_headers,query[6:].encode('ascii'))[0],403)
            self.assertNotIn(query,(runtime/access.NAME).read_text())
            # Owner login and logout through real Apache, with canonical HTTPS
            # metadata simulated by the test worker (not a browser or TLS test).
            owner_query=(runtime/access.OWNER_NAME).read_text().splitlines()[1].split('#',1)[1]
            owner_headers={'Origin':access.ORIGIN,'X-Meshable-Admin':'owner-access-v1','Content-Type':'application/octet-stream'}
            self.assertEqual(request('/admin/owner-access')[0],200)
            self.assertEqual(request('/meshable-diagnostics/owner-access.private')[0],403)
            self.assertEqual(request('/admin/owner-access?'+query)[0],403)
            status,headers,body=request('/admin/owner-access','POST',owner_headers,owner_query[6:].encode('ascii'))
            self.assertEqual((status,headers['Location'],body),(303,'/admin',b''))
            owner_cookie=headers['Set-Cookie'].split(';')[0]
            for method in ('GET', 'HEAD'):
                status, _, body = request('/meshable-diagnostics/owner-session.private', method=method)
                self.assertEqual(status, 403)
                self.assertNotIn(owner_cookie.encode(), body)
                if method == 'HEAD':
                    self.assertEqual(body, b'')
            self.assertEqual(request('/admin/owner-access','POST',owner_headers,owner_query[6:].encode('ascii'))[0],403)
            self.assertIn(b'Meshable Admin Control Center',request('/admin',headers={'Cookie':owner_cookie})[2])
            self.assertEqual(request('/admin/api/candidates',headers={'Cookie':owner_cookie})[0],503)
            self.assertEqual(request('/admin/logout','POST',{'Cookie':owner_cookie,'Origin':'https://meshable.org','X-Meshable-Admin':'logout-v1'})[0],200)
            self.assertIn(b'Administration setup.',request('/admin',headers={'Cookie':owner_cookie})[2])
            # Real HTTP readiness must detect changes after worker startup.
            entry=root/'passenger_wsgi.py'; original=entry.read_bytes(); entry.write_bytes(original+b'\n# drift\n')
            self.assertEqual(request('/health/live')[0],200); self.assertEqual(request('/health/ready')[0],503)
            self.assertFalse(json.loads(request('/api/v1/deployment/acceptance')[2])['detail']['root_loader_matches'])
            self.assertIn(b'Package mismatch',request('/deployment')[2])
            token_before=(runtime/access.NAME).read_bytes()
            next_query=token_before.decode().splitlines()[1].split('#',1)[1]
            self.assertIn(b'Setup is suspended',request('/admin/setup')[2])
            self.assertEqual(request('/admin/access','POST',diag_headers,next_query[6:].encode('ascii'))[0],503)
            self.assertEqual((runtime/access.NAME).read_bytes(),token_before)
            entry.write_bytes(original)
            self.assertEqual(request('/health/ready')[0],200)
            asset=root/'backend/app/static/site.css'; original=asset.read_bytes(); asset.write_bytes(original+b'\n/* mixed */\n')
            self.assertEqual(request('/health/ready')[0],503); self.assertEqual(request('/static/site.css')[2],original)
            asset.write_bytes(original); self.assertEqual(request('/health/ready')[0],200)
            # The actual public acceptance route must name both reviewed assets
            # and readiness must fail closed until the exact bytes are restored.
            for relative in ('backend/app/static/diagnostic-access.js', 'backend/app/static/owner-access.js'):
                asset = root / relative; original = asset.read_bytes()
                asset.unlink()
                self.assertEqual(request('/health/ready')[0],503)
                report = json.loads(request('/api/v1/deployment/acceptance')[2])
                self.assertIn(relative, report['detail']['file_repairs']['missing_files'])
                asset.write_bytes(original+b'\n/* changed fixture */\n')
                self.assertEqual(request('/health/ready')[0],503)
                report = json.loads(request('/api/v1/deployment/acceptance')[2])
                self.assertIn(relative, report['detail']['file_repairs']['changed_files'])
                asset.write_bytes(original)
                self.assertEqual(request('/health/ready')[0],200)
            self.assertEqual(json.loads(request('/api/v1/releases')[2]),{'releases':[],'flashing_enabled':False})
