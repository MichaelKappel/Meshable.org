"""Package/served identity checks and intentional stale deployment failures."""
from contextlib import contextmanager, redirect_stdout
from hashlib import sha256
import io
import json
from pathlib import Path
import shutil
import tempfile
from threading import Thread
import unittest
from wsgiref.simple_server import make_server, WSGIRequestHandler
import source_test_bootstrap  # production entry, once per test interpreter
from app import create_app
from app.deployment import MANIFEST, manifest, public_identity, verify, payload_files, inspect_identity
from app.interfaces.http import PAGE_ROUTES, SOURCE_VERSION, Topics, MANUAL_CHAPTERS
from app.tour_captures import CAPTURES
from verify_deployment import check_live

ROOT = Path(__file__).resolve().parents[1]

class QuietHandler(WSGIRequestHandler):
    def log_message(self, *args):
        pass

@contextmanager
def serving(application):
    with make_server('127.0.0.1', 0, application, handler_class=QuietHandler) as server:
        worker = Thread(target=server.serve_forever, kwargs={'poll_interval': .05}, daemon=True)
        worker.start()
        try:
            yield f'http://127.0.0.1:{server.server_port}'
        finally:
            server.shutdown(); worker.join()

class DeploymentTests(unittest.TestCase):
    def setUp(self):
        self.expected = verify(ROOT, SOURCE_VERSION)

    def test_all_public_pages_identify_exact_build(self):
        portal = create_app()
        for route in PAGE_ROUTES:
            with self.subTest(route=route):
                page = portal.page(route)
                self.assertIn(f'name="meshable-project-version" content="{SOURCE_VERSION}"', page)
                self.assertIn(f'name="meshable-build" content="{self.expected["build_id"]}"', page)
                self.assertIn(f'Meshable OS v{SOURCE_VERSION}', page)
                if route == '/docs/offline':
                    from app.handbook import CSS
                    self.assertIn('<style>' + CSS + '</style>', page)
                    self.assertNotIn('/static/site.css', page)
                else:
                    self.assertIn(f'/static/site.css?v={self.expected["build_id"]}', page)
                self.assertNotIn('<!-- BUILD_', page)
        self.assertTrue(portal.identity['package_match'])
        self.assertEqual(set(self.expected['files']), {p.relative_to(ROOT).as_posix() for p in payload_files(ROOT)})
        self.assertIn('Package files match the loaded version', portal.page('/deployment'))

    def test_tamper_missing_and_wrong_version(self):
        with tempfile.TemporaryDirectory() as td:
            dest = Path(td)
            for source in payload_files(ROOT) + [ROOT / MANIFEST]:
                target = dest / source.relative_to(ROOT)
                target.parent.mkdir(parents=True, exist_ok=True); shutil.copyfile(source, target)
            self.assertEqual(verify(dest, isolated_preview=True), self.expected)
            self.assertFalse(public_identity(dest, '0.0.0', isolated_preview=True)['package_match'])
            stale, detail = inspect_identity(dest, '0.0.0', isolated_preview=True)
            self.assertFalse(stale['package_match'])
            self.assertEqual({k:detail[k] for k in ('on_disk_project_version','manifest_matches_disk','loaded_version_matches_disk')}, {'on_disk_project_version':SOURCE_VERSION, 'manifest_matches_disk':True, 'loaded_version_matches_disk':False})
            with self.assertRaises(ValueError): verify(dest, '0.0.0', isolated_preview=True)
            changed = dest / 'app/static/site.css'
            changed.write_bytes(changed.read_bytes() + b'\n/* stale test */')
            self.assertFalse(public_identity(dest, SOURCE_VERSION, isolated_preview=True)['package_match'])
            self.assertNotEqual(public_identity(dest, SOURCE_VERSION, isolated_preview=True)['build_id'], self.expected['build_id'])
            _, detail = inspect_identity(dest, SOURCE_VERSION, isolated_preview=True)
            self.assertFalse(detail['manifest_matches_disk']); self.assertTrue(detail['loaded_version_matches_disk'])
            with self.assertRaisesRegex(ValueError, 'identity mismatch'): verify(dest, isolated_preview=True)
            shutil.copyfile(ROOT/'app/static/site.css', changed)
            (dest/MANIFEST).unlink()
            self.assertFalse(public_identity(dest, SOURCE_VERSION, isolated_preview=True)['package_match'])
            with self.assertRaises(ValueError): verify(dest, isolated_preview=True)

    def test_repair_guidance_names_only_reviewed_public_files(self):
        from app.deployment import PUBLIC_REPAIR_PATHS
        self.assertEqual(PUBLIC_REPAIR_PATHS, set(self.expected['files']))
        with tempfile.TemporaryDirectory() as td:
            dest = self.disposable_project(Path(td))
            stale = dest/'app/static/owner-setup.js'
            stale.write_text('retired')
            unknown = dest/'app/static/private-sensitive-example.js'
            unknown.write_text('not for public disclosure')
            changed = dest/'app/static/site.css'
            changed.write_text('changed')
            (dest/'app/static/manual.js').unlink()
            identity, detail = inspect_identity(dest, SOURCE_VERSION)
            self.assertFalse(identity['package_match'])
            repair = detail['file_repairs']
            self.assertEqual(repair['unexpected_files'], ['backend/app/static/owner-setup.js'])
            self.assertIn('backend/app/static/manual.js', repair['missing_files'])
            self.assertIn('backend/app/static/site.css', repair['changed_files'])
            self.assertNotIn('private-sensitive-example', json.dumps(repair))
            shutil.copyfile(ROOT/'app/static/manual.js', dest/'app/static/manual.js')
            self.assertEqual(inspect_identity(dest, SOURCE_VERSION)[1]['file_repairs']['unlisted_unexpected_count'], 1)
            # Fresh application can render repair guidance even with an extra file.
            result = self.child(dest, r"""
import json, runpy
from wsgiref.util import setup_testing_defaults
runpy.run_path('passenger_wsgi.py')
from app import create_app
app = create_app()
env = {}; setup_testing_defaults(env)
env.update(PATH_INFO='/admin/access', HTTP_HOST='meshable.org', QUERY_STRING='token='+'0'*64, REQUEST_METHOD='GET')
env['wsgi.url_scheme']='https'
status=[]
body=b''.join(app(env, lambda s,h:status.append(s)))
print(json.dumps([status[0],json.loads(body), 'backend/app/static/owner-setup.js' in app.acceptance_panel(app.deployment_acceptance()[1])]))
""")
            self.assertEqual(result[0], '503 Service Unavailable')
            self.assertEqual(result[1]['error'], 'deployment_identity_mismatch')
            self.assertEqual(result[1]['file_repairs']['unexpected_files'], ['backend/app/static/owner-setup.js'])
            self.assertTrue(result[2])
            stale.unlink(); unknown.unlink(); shutil.copyfile(ROOT/'app/static/site.css', changed)
            self.assertTrue(inspect_identity(dest, SOURCE_VERSION)[0]['package_match'])

    def test_access_script_repair_reports_missing_changed_and_unsafe(self):
        # Owner and delegated fragment flows both depend on these reviewed
        # public assets. A valid manifest must never hide their repair names.
        for relative in ('app/static/diagnostic-access.js', 'app/static/owner-access.js'):
            with self.subTest(relative=relative), tempfile.TemporaryDirectory() as td:
                dest = self.disposable_project(Path(td))
                path = dest / relative
                label = 'backend/' + relative
                path.unlink()
                identity, detail = inspect_identity(dest, SOURCE_VERSION)
                self.assertFalse(identity['package_match'])
                self.assertIn(label, detail['file_repairs']['missing_files'])
                path.write_bytes(b'changed reviewed asset')
                identity, detail = inspect_identity(dest, SOURCE_VERSION)
                self.assertFalse(identity['package_match'])
                self.assertIn(label, detail['file_repairs']['changed_files'])
                path.unlink()
                path.mkdir()
                identity, detail = inspect_identity(dest, SOURCE_VERSION)
                self.assertFalse(identity['package_match'])
                self.assertIn(label, detail['file_repairs']['unsafe_files'])
                path.rmdir()
                shutil.copyfile(ROOT / relative, path)
                identity, detail = inspect_identity(dest, SOURCE_VERSION)
                self.assertTrue(identity['package_match'])
                self.assertNotIn('file_repairs', detail)

    def test_host_overlays_and_root_controls_are_separate(self):
        with tempfile.TemporaryDirectory() as td:
            project = Path(td); dest = project/'backend'; dest.mkdir()
            for source in payload_files(ROOT) + [ROOT/MANIFEST]:
                target = dest/source.relative_to(ROOT)
                target.parent.mkdir(parents=True, exist_ok=True); shutil.copyfile(source,target)
            for name in ('passenger_wsgi.py','.htaccess','AGENTS.md','CMakeLists.txt'):
                shutil.copyfile(ROOT.parent/name,project/name)
            self.assertEqual(verify(dest),self.expected)
            root_guard=project/'.htaccess'; backend_guard=dest/'.htaccess'
            portable=root_guard.read_bytes()
            for guard in (root_guard,backend_guard):
                guard.write_bytes(b'# simulated host overlay\n'+portable+b'# another host directive\n')
            identity,detail=inspect_identity(dest,SOURCE_VERSION)
            self.assertTrue(identity['package_match']); self.assertEqual(identity['build_id'],self.expected['build_id'])
            self.assertTrue(detail['root_host_overlay_present']); self.assertTrue(detail['backend_host_overlay_present'])
            with self.assertRaises(ValueError): verify(dest) # archive still exact
            self.assertEqual(verify(dest, host_overlay=True), self.expected)
            with self.assertRaises(ValueError): verify(dest, isolated_preview=True, host_overlay=True)
            for invalid in (portable.replace(b'Options -Indexes',b'Options +Indexes'),portable+portable,b'# no guard\n'):
                root_guard.write_bytes(invalid)
                self.assertFalse(inspect_identity(dest,SOURCE_VERSION)[0]['package_match'])
                with self.assertRaisesRegex(ValueError, 'root_guard_matches'): verify(dest, host_overlay=True)
            root_guard.write_bytes(portable); backend_guard.write_bytes(portable)
            loader=project/'passenger_wsgi.py'; loader.write_bytes(loader.read_bytes()+b'# drift\n')
            self.assertFalse(inspect_identity(dest,SOURCE_VERSION)[0]['package_match'])
            with self.assertRaisesRegex(ValueError,'Root deployment controls'): verify(dest)
            with self.assertRaisesRegex(ValueError,'root_loader_matches'): verify(dest, host_overlay=True)
            shutil.copyfile(ROOT.parent/'passenger_wsgi.py',loader)
            backend_guard.write_bytes(portable+portable)
            self.assertFalse(inspect_identity(dest,SOURCE_VERSION)[0]['package_match'])
            with self.assertRaises(ValueError): verify(dest, host_overlay=True)
            backend_guard.write_bytes(portable)
            (dest/'app/static/site.css').write_bytes(b'changed')
            with self.assertRaisesRegex(ValueError, 'identity mismatch'): verify(dest, host_overlay=True)

    def test_cli_selects_host_overlay_only_for_live_verification(self):
        from unittest.mock import patch
        import verify_deployment as cli
        import sys
        with patch.object(cli, 'verify', return_value=self.expected) as verification, patch.object(cli, 'check_live') as live:
            with patch.object(sys, 'argv', ['verify_deployment.py']), redirect_stdout(io.StringIO()):
                cli.main()
            verification.assert_called_once_with(ROOT, isolated_preview=False, host_overlay=False)
            live.assert_not_called()
            verification.reset_mock()
            with patch.object(sys, 'argv', ['verify_deployment.py', '--url', 'https://example.invalid']), redirect_stdout(io.StringIO()):
                cli.main()
            verification.assert_called_once_with(ROOT, isolated_preview=False, host_overlay=True)
            live.assert_called_once_with(self.expected, 'https://example.invalid')

    def disposable_project(self, project):
        dest = project/'backend'; dest.mkdir()
        for source in payload_files(ROOT) + [ROOT / MANIFEST]:
            target = dest / source.relative_to(ROOT)
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source, target)
        for name in ('passenger_wsgi.py', '.htaccess', 'AGENTS.md', 'CMakeLists.txt'):
            shutil.copyfile(ROOT.parent/name, project/name)
        return dest

    def child(self, dest, code):
        import subprocess, sys
        result = subprocess.run([sys.executable, '-I', '-B', '-c',
                                 'import sys; sys.path.insert(0, sys.argv[1])\n' + code,
                                 str(dest)], cwd=dest, capture_output=True, text=True, timeout=20)
        self.assertEqual(result.returncode, 0, result.stderr)
        return json.loads(result.stdout)

    def test_partial_and_stripped_project_never_downgrades(self):
        with tempfile.TemporaryDirectory() as td:
            project = Path(td); dest = self.disposable_project(project)
            code = r"""
import json
import runpy; runpy.run_path("passenger_wsgi.py")
from app import create_app
from app.interfaces.diagnostics import site_root, SetupBlocked
from app.deployment import verify
from pathlib import Path
portal = create_app()
status = []
portal({'PATH_INFO':'/health/ready', 'REQUEST_METHOD':'GET'}, lambda s,h: status.append(s))
try:
    site_root()
except SetupBlocked:
    blocked = True
else:
    blocked = False
try:
    verify(Path.cwd())
except ValueError:
    strict = False
else:
    strict = True
identity, detail = portal.deployment_acceptance()
print(json.dumps([status[0], detail['layout'], detail['layout_requirements_match'], blocked, strict]))
"""
            self.assertEqual(self.child(dest,code), ['200 OK','complete_project',True,False,True])
            for name in ('AGENTS.md', 'CMakeLists.txt', 'passenger_wsgi.py', '.htaccess'):
                (project/name).unlink()
                self.assertEqual(self.child(dest, code), ['503 Service Unavailable','complete_project',False,True,False])
            explicit = self.child(dest, r"""
import json
import runpy; runpy.run_path("passenger_wsgi.py")
from app import create_app
from app.deployment import verify
from pathlib import Path
portal = create_app(isolated_preview=True)
identity, detail = portal.deployment_acceptance()
print(json.dumps([identity['package_match'], detail['layout'], portal.diagnostics_accepted(), bool(verify(Path.cwd(), isolated_preview=True))]))
""")
            self.assertEqual(explicit, [True, 'isolated_backend', False, True])

    def test_same_version_source_generation_requires_new_interpreter(self):
        with tempfile.TemporaryDirectory() as td:
            dest = self.disposable_project(Path(td))
            before = self.child(dest, r"""
import json
from pathlib import Path
import runpy; runpy.run_path("passenger_wsgi.py")
from app import create_app
from app.deployment import manifest
root=Path.cwd()
assert create_app().identity['package_match']
file=root/'app/interfaces/http.py'
old="data = {'status': 'ok'}"
assert file.read_text().count(old)==1
file.write_text(file.read_text().replace(old, "data = {'status': 'audit-only'}"))
(root/'DEPLOYMENT-ID.txt').write_text(json.dumps(manifest(root)))
portal=create_app()
identity,detail=portal.deployment_acceptance()
status=[]
portal({'PATH_INFO':'/health/ready','REQUEST_METHOD':'GET'},lambda s,h:status.append(s))
print(json.dumps([identity['package_match'],detail['import_source_generation_matches'],detail['manifest_matches_disk'],status[0]]))
""")
            self.assertEqual(before, [False,False,True,'503 Service Unavailable'])
            fresh = self.child(dest, r"""
import json
import runpy; runpy.run_path("passenger_wsgi.py")
from app import create_app
portal=create_app()
identity,detail=portal.deployment_acceptance()
body=b''.join(portal({'PATH_INFO':'/health/live','REQUEST_METHOD':'GET'},lambda s,h:None))
print(json.dumps([identity['package_match'],detail['import_source_generation_matches'],json.loads(body)]))
""")
            self.assertEqual(fresh, [True,True,{'status':'audit-only'}])

    def test_source_only_entry_ignores_timestamp_and_sourceless_caches(self):
        with tempfile.TemporaryDirectory() as td:
            dest = self.disposable_project(Path(td))
            result = self.child(dest, r"""
import json, os, py_compile, runpy
from pathlib import Path
root=Path.cwd()
for path in (root/'app/interfaces/http.py', root/'app/__init__.py', root/'source_bootstrap.py'):
    original=path.read_bytes(); stat=path.stat()
    if path.name == 'http.py':
        changed=original.replace(b"data = {'status': 'ok'}", b"data = {'status': 'no'}")
    else:
        changed=b'raise RuntimeError("stale cache")\n'
        changed += b' '*(len(original)-len(changed))
    assert changed != original and len(changed)==len(original)
    path.write_bytes(changed); os.utime(path, ns=(stat.st_atime_ns, stat.st_mtime_ns))
    py_compile.compile(str(path), doraise=True, invalidation_mode=py_compile.PycInvalidationMode.TIMESTAMP)
    path.write_bytes(original); os.utime(path, ns=(stat.st_atime_ns, stat.st_mtime_ns))
extra=root/'app/extra.py'; extra.write_text('VALUE = 99\n')
py_compile.compile(str(extra), cfile=str(extra.with_suffix('.pyc')), doraise=True); extra.unlink()
portal=runpy.run_path(str(root/'passenger_wsgi.py'))['application']
identity,detail=portal.deployment_acceptance()
body=b''.join(portal({'PATH_INFO':'/health/live','REQUEST_METHOD':'GET'},lambda s,h:None))
try:
    import app.extra
except ImportError:
    rejected=True
else:
    rejected=False
print(json.dumps([identity['package_match'],detail['source_snapshot_matches_manifest'],json.loads(body),rejected]))
""")
            self.assertEqual(result, [True, True, {'status':'ok'}, True])

    def test_source_only_generation_rejects_preloaded_app_and_late_disk_change(self):
        with tempfile.TemporaryDirectory() as td:
            dest = self.disposable_project(Path(td))
            preloaded = self.child(dest, r"""
import json, runpy
from app import create_app
from pathlib import Path
portal=create_app()
try:
    runpy.run_path(str(Path.cwd()/'passenger_wsgi.py'))
except RuntimeError:
    rejected=True
else:
    rejected=False
print(json.dumps([portal.identity['package_match'],portal.diagnostics_accepted(),rejected]))
""")
            self.assertEqual(preloaded, [False, False, True])
            late = self.child(dest, r"""
import json, runpy, sys
from pathlib import Path
root=Path.cwd()
portal=runpy.run_path(str(root.parent/'passenger_wsgi.py'))['application']
assert portal.identity['package_match']
assert 'app.interfaces.diagnostics' not in sys.modules
file=root/'app/interfaces/diagnostics.py'
original=file.read_bytes()
file.write_bytes(b'raise RuntimeError("late drift")\n'+original)
from app.interfaces.diagnostics import site_root
identity, detail=portal.deployment_acceptance()
status=[]
portal({'PATH_INFO':'/health/ready','REQUEST_METHOD':'GET'}, lambda s,h:status.append(s))
print(json.dumps([identity['package_match'],detail['source_snapshot_matches_manifest'],portal.diagnostics_accepted(),status[0],callable(site_root)]))
""")
            self.assertEqual(late, [False, True, False, '503 Service Unavailable', True])

    def test_source_only_snapshot_digest_includes_bootstrap(self):
        with tempfile.TemporaryDirectory() as td:
            dest = self.disposable_project(Path(td))
            (dest/'source_bootstrap.py').write_bytes((dest/'source_bootstrap.py').read_bytes()+b'\n# drift\n')
            result = self.child(dest, r"""
import json, runpy
from pathlib import Path
portal=runpy.run_path(str(Path.cwd()/'passenger_wsgi.py'))['application']
identity,detail=portal.deployment_acceptance()
print(json.dumps([identity['package_match'],detail['source_snapshot_matches_manifest'],portal.diagnostics_accepted()]))
""")
            self.assertEqual(result, [False, False, False])

    def test_stale_running_identity_reports_not_ready(self):
        from unittest.mock import patch
        portal=create_app()
        current, detail=inspect_identity(ROOT,SOURCE_VERSION)
        changed=dict(current,build_id='0'*64,package_match=False)
        with patch('app.interfaces.http.inspect_identity',return_value=(changed,detail)):
            with serving(portal) as origin:
                from urllib.request import urlopen
                from urllib.error import HTTPError
                self.assertEqual(json.loads(urlopen(origin+'/health/live').read()),{'status':'ok'})
                with self.assertRaises(HTTPError) as e: urlopen(origin+'/health/ready')
                self.assertEqual(e.exception.code,503)
                self.assertEqual(json.loads(e.exception.read())['reason'],'deployment_identity_mismatch')
                accept=json.loads(urlopen(origin+'/api/v1/deployment/acceptance').read())
                self.assertFalse(accept['identity']['package_match'])
                self.assertFalse(accept['detail']['loaded_identity_matches_current'])
                self.assertEqual(accept['identity']['build_id'],portal.build_id)

    def test_live_http_accepts_exact_deployment(self):
        with serving(create_app()) as origin, redirect_stdout(io.StringIO()):
            check_live(self.expected, origin)

    def test_live_http_rejects_missing_source_generation_flag(self):
        app = create_app()
        def wrapped(env, start):
            if env['PATH_INFO'] == '/api/v1/deployment/acceptance':
                identity, detail = app.deployment_acceptance()
                detail.pop('source_snapshot_matches_manifest')
                raw = json.dumps({'identity': identity, 'detail': detail, 'flashing_enabled': False}).encode()
                start('200 OK', [('X-Meshable-Version', SOURCE_VERSION), ('X-Meshable-Build', app.build_id), ('Content-Length', str(len(raw)))])
                return [raw]
            return app(env, start)
        with serving(wrapped) as origin, self.assertRaisesRegex(ValueError, 'local acceptance failed'):
            check_live(self.expected, origin)

    def test_live_http_accepts_directory_slash_redirect(self):
        app = create_app()
        def wrapped(env, start):
            if env['PATH_INFO'] == '/docs':
                start('301 Moved Permanently', [('Location', '/docs/?' + env['QUERY_STRING']), ('Content-Length', '0')])
                return [b'']
            return app(env, start)
        with serving(wrapped) as origin, redirect_stdout(io.StringIO()):
            check_live(self.expected, origin)

    def test_live_http_rejects_other_redirect(self):
        from urllib.error import HTTPError
        app = create_app()
        def wrapped(env, start):
            if env['PATH_INFO'] == '/docs':
                start('302 Found', [('Location', '/support?' + env['QUERY_STRING']), ('Content-Length', '0')])
                return [b'']
            return app(env, start)
        with serving(wrapped) as origin, self.assertRaises(HTTPError):
            check_live(self.expected, origin)

    def test_live_http_rejects_broken_slash_alias(self):
        app = create_app()
        def wrapped(env, start):
            if env['PATH_INFO'] == '/docs/':
                env = dict(env, PATH_INFO='/support')
            return app(env, start)
        with serving(wrapped) as origin, self.assertRaisesRegex(ValueError, 'slash alias bytes differ'):
            check_live(self.expected, origin)

    def test_live_http_rejects_old_worker_or_stale_asset(self):
        app = create_app()
        def middleware(path, mode):
            def wrapped(env, start):
                if env['PATH_INFO'] != path: return app(env, start)
                status_headers = []
                body = b''.join(app(env, lambda s,h: status_headers.extend([s,h])))
                status, headers = status_headers
                if mode == 'header':
                    headers = [(k, '0.0.0' if k == 'X-Meshable-Version' else v) for k,v in headers]
                else:
                    if mode == 'json':
                        value = json.loads(body); value['capabilities'] = []; body = json.dumps(value).encode()
                    else:
                        body += b'\n/* stale test */'
                    headers = [(k, str(len(body)) if k == 'Content-Length' else v) for k,v in headers]
                start(status, headers)
                return [body]
            return wrapped
        for path, mode, message in (('/api/v1/status', 'header', 'header mismatch'), ('/static/site.css', 'body', 'asset bytes differ'), ('/static/meshable-hero.webp', 'body', 'asset bytes differ'), ('/learn', 'body', 'page bytes differ'), ('/docs/offline', 'body', 'page bytes differ'), ('/api/v1/capabilities', 'json', 'API content differs')):
            with self.subTest(path=path), serving(middleware(path, mode)) as origin:
                with self.assertRaisesRegex(ValueError, message): check_live(self.expected, origin)

    def test_tour_and_manual_topics(self):
        portal = create_app(); tour = portal.page('/tour'); docs = portal.page('/docs')
        self.assertEqual(len(CAPTURES), 6)
        self.assertEqual(tour.count('class="screen-capture"'), 6)
        self.assertEqual(tour.count('Reproduce this screen'), 6)
        self.assertIn('Recorded synthetic data, not a live device emulator.', tour)
        for key, title, desc, guide, commands, frame in CAPTURES:
            self.assertIn('id="tour-'+key+'"', tour)
            self.assertIn(f'href="{guide}"', tour)
        for slug, title, desc in MANUAL_CHAPTERS:
            chapter = portal.page('/docs/' + slug)
            self.assertIn('On this page', chapter)
            self.assertIn('class="chapter-next"', chapter)
            for anchor, topic in Topics(portal.sections['doc-'+slug]).items:
                self.assertIn(f'href="/docs/{slug}#{anchor}"', docs)
                self.assertIn(f'href="#{anchor}"', chapter)
