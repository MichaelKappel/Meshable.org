import io
import json
import unittest
from wsgiref.util import setup_testing_defaults
from wsgiref.validate import validator
import source_test_bootstrap  # production entry, once per test interpreter
from app import create_app
from app.application.catalog import CatalogService
from app.domain.catalog import Device
from app.interfaces.http import Portal
from app.interfaces.http import SOURCE_VERSION as VERSION  # one source: CMakeLists.txt


class PortalTests(unittest.TestCase):
    def setUp(self):
        self.app = validator(create_app())

    def request(self, path, method='GET', query='', **extra):
        env = {}
        setup_testing_defaults(env)
        env.update(PATH_INFO=path, REQUEST_METHOD=method, QUERY_STRING=query, **{'wsgi.input': io.BytesIO()})
        env.update(extra)
        result = []
        def start(status, headers, exc_info=None):
            result.extend((status, dict(headers)))
            return lambda data: None
        response = self.app(env, start)
        try:
            body = b''.join(response)
        finally:
            response.close()
        return result[0], result[1], body

    def test_canonical_root_and_display_continuity_manual(self):
        _, _, developer = self.request('/docs/developer/')
        _, _, start = self.request('/docs/getting-started/')
        _, _, readiness = self.request('/build-readiness')
        _, _, status = self.request('/status')
        self.assertIn(b'Prepared display continuity', developer)
        self.assertIn(b'staged blob identities', developer)
        self.assertIn(b'cd Meshable.org', start)
        self.assertNotIn(b'cd Meshable/Meshable', start)
        self.assertIn(b'rejects stale staged bytes', readiness)
        self.assertIn(b'0.1.126: prepared radio continuity', status)
        self.assertIn(b'prepared display continuity', status)

    def test_prepared_radio_continuity_manual(self):
        status, _, body = self.request('/docs/developer/')
        self.assertTrue(status.startswith('200'))
        self.assertIn(b'Prepared radio continuity', body)
        self.assertIn(b'continuity epoch changes', body)
        self.assertIn(b'not prove wiring or physical radio support', body)

    def test_canonical_http_redirect(self):
        for path, query in (('/build-readiness','utm_source=example&x=%2F'),('/admin',''),('/docs/messaging/','')):
            status, headers, body = self.request(path, query=query, HTTP_HOST='meshable.org', **{'wsgi.url_scheme':'http'})
            self.assertEqual(status,'308 Permanent Redirect')
            self.assertEqual(headers['Location'],'https://meshable.org'+path+('?' + query if query else ''))
            self.assertEqual(body,b'')
        status, headers, _ = self.request('/build-readiness', 'HEAD', HTTP_HOST='meshable.org:80', HTTP_X_FORWARDED_PROTO='https', **{'wsgi.url_scheme':'http'})
        self.assertEqual(status,'308 Permanent Redirect')
        self.assertEqual(headers['Location'],'https://meshable.org/build-readiness')
        self.assertEqual(self.request('/build-readiness',HTTP_HOST='meshable.org',**{'wsgi.url_scheme':'https'})[0],'200 OK')
        self.assertEqual(self.request('/build-readiness',HTTP_HOST='localhost')[0],'200 OK')
        for path,method,query,extra in (('/admin/access','GET','token=private-test',{}),('/admin','POST','',{}),('/admin','GET','',{'HTTP_AUTHORIZATION':'Basic invalid'}),('/build-readiness','GET','x=bad\r\nHeader: value',{}),('//evil.test','GET','',{})):
            status, headers, body = self.request(path,method,query,HTTP_HOST='meshable.org',**{'wsgi.url_scheme':'http'},**extra)
            self.assertEqual(status,'403 Forbidden')
            self.assertNotIn('Location',headers)
            self.assertEqual(body,b'')

    def test_admin_page_slash_redirects_are_exact_and_safe(self):
        for alias in ('/admin/', '/admin/setup/'):
            for method in ('GET', 'HEAD'):
                status, headers, body = self.request(alias, method, 'x=%2F&y=1', HTTP_HOST='meshable.org', **{'wsgi.url_scheme':'https'})
                self.assertEqual(status, '308 Permanent Redirect')
                self.assertEqual(headers['Location'], alias[:-1] + '?x=%2F&y=1')
                self.assertEqual(headers['Cache-Control'], 'no-store')
                self.assertEqual(headers['Referrer-Policy'], 'no-referrer')
                self.assertEqual(body, b'')
            status, headers, _ = self.request(alias, HTTP_HOST='meshable.org', **{'wsgi.url_scheme':'http'})
            self.assertEqual(status, '308 Permanent Redirect')
            self.assertEqual(headers['Location'], 'https://meshable.org' + alias[:-1])
            for method, query, expected in (('POST', '', '405 Method Not Allowed'), ('GET', 'x=a\r\nHeader:b', '400 Bad Request')):
                status, headers, _ = self.request(alias, method, query, HTTP_HOST='meshable.org', **{'wsgi.url_scheme':'https'})
                self.assertEqual(status, expected)
                self.assertNotIn('Location', headers)
        for path in ('/admin//', '/admin/setup//', '/admin/access/', '/admin/api/build-host/', '/admin/download/example/'):
            status, headers, _ = self.request(path, HTTP_HOST='meshable.org', **{'wsgi.url_scheme':'https'})
            self.assertFalse(status.startswith('3'))
            self.assertNotIn('Location', headers)

    def test_home(self):
        status, headers, body = self.request('/')
        self.assertEqual(status, '200 OK')
        self.assertIn(b'The firmware is being built', body)
        self.assertIn(b'T-LoRa Pager LR1121', body)
        self.assertIn('serial=()', headers['Permissions-Policy'])
        self.assertIn('frame-ancestors', headers['Content-Security-Policy'])
        self.assertEqual(int(headers['Content-Length']), len(body))

    def test_anchored_workspace_truth_boundary(self):
        _, _, storage = self.request('/docs/storage')
        _, _, developer = self.request('/docs/developer')
        for text in (b'checkpoint-owner contract', b'synthetic owner', b'atomic checkpoint advance', b'no implicit initialization or rollback'):
            self.assertIn(text, storage)
        self.assertIn(b'synthetic witness', developer)
        self.assertIn(b'POSIX filesystem-backed checkpoint owner', developer)
        self.assertIn(b'inspect_checkpoint.py', storage)
        self.assertIn(b'not proof of freshness', storage)
        self.assertIn(b'not a production durable owner', developer)

    def test_build_readiness_workshop(self):
        status, headers, body = self.request('/build-readiness')
        self.assertEqual(status, '200 OK')
        for item in (b'review_public_overlay.py', b'--preflight-only', b'public_native_summary.py', b'A build is not a release approval', b'no deletion inferred', b'a failed build stays a failed build', b'<!-- SOURCE_VERSION -->'):
            if item == b'<!-- SOURCE_VERSION -->':
                self.assertNotIn(item, body)
            else:
                self.assertIn(item, body)
        for route in ('/contribute', '/docs/developer', '/status', '/support'):
            self.assertIn(b'/build-readiness', self.request(route)[2])
        self.assertEqual(self.request('/build-readiness', 'POST')[0], '405 Method Not Allowed')

    def test_private_native_workshop_and_real_provider_truth_boundary(self):
        body = self.request('/build-readiness')[2]
        for text in (b'native_build_host.py', b'--acquire', b'--device-free', b'workshop-failed.json', b'operator assertion', b'They are never a release by themselves'):
            self.assertIn(text, body)
        body = self.request('/docs/developer')[2]
        for text in (b'MESHABLE_TEST_REAL_MBEDTLS=ON', b'real_host_mbedtls_workspace_integration', b'fail configuration', b'not the ESP-IDF fork'):
            self.assertIn(text, body)
        self.assertEqual(json.loads(self.request('/api/v1/releases')[2]), {'releases': [], 'flashing_enabled': False})

    def test_g1_and_real_primitive_evidence_boundary(self):
        body = self.request('/build-readiness')[2]
        for item in (b'id="return-evidence"', b'id="g1-evidence"', b'expander\xe2\x80\x99s number 10 and card power number 12', b'no hardware enablement', b'never edit a receipt'):
            self.assertIn(item, body)
        self.assertIn(b'--require-gcm-self-test', self.request('/docs/developer')[2])
        self.assertEqual(json.loads(self.request('/api/v1/releases')[2]), {'releases': [], 'flashing_enabled': False})

    def test_devices(self):
        status, _, body = self.request('/api/v1/devices')
        self.assertEqual(status, '200 OK')
        self.assertEqual(json.loads(body)['devices'][0]['status'], 'verified')
        self.assertTrue(all(d['status'] in ('verified', 'unverified') for d in json.loads(body)['devices']))

    def test_releases_locked(self):
        status, _, body = self.request('/api/v1/releases')
        self.assertEqual(status, '200 OK')
        self.assertEqual(json.loads(body), {'releases': [], 'flashing_enabled': False})

    def test_portal_version(self):
        status, headers, body = self.request('/api/v1/status')
        self.assertEqual(status, '200 OK')
        self.assertEqual(json.loads(body), {'portal_version': VERSION, 'kind': 'development-preview', 'documented_source_version': VERSION})
        self.assertIn(b'Meshable OS v' + VERSION.encode(), self.request('/install')[2])
        self.assertEqual(headers['Cache-Control'], 'no-store')
        self.assertEqual(self.request('/api/v1/status', 'POST')[0], '405 Method Not Allowed')

    def test_health_and_routes(self):
        for path in ('/health/live', '/health/ready', '/install', '/devices', '/docs', '/downloads', '/releases', '/recovery'):
            with self.subTest(path=path):
                self.assertEqual(self.request(path)[0], '200 OK')
        self.assertEqual(self.request('/static/site.css')[1]['Content-Type'], 'text/css; charset=utf-8')

    def test_public_page_slash_aliases(self):
        from app.interfaces.http import PAGE_ROUTES
        for path in sorted(PAGE_ROUTES - {'/'}):
            with self.subTest(path=path):
                self.assertEqual(self.request(path), self.request(path + '/'))
                self.assertEqual(self.request(path, 'HEAD'), self.request(path + '/', 'HEAD'))
                self.assertEqual(self.request(path + '/', 'POST')[0], '405 Method Not Allowed')

    def test_page_slash_alias_with_query(self):
        for path in ('/docs', '/docs/messaging', '/tools/file-check', '/learn'):
            with self.subTest(path=path):
                self.assertEqual(self.request(path, query='utm_source=test'),
                                 self.request(path + '/', query='utm_source=test'))
                self.assertEqual(self.request(path + '/', 'HEAD', query='q=one')[0], '200 OK')
        for path in ('/docs//', '/docs/long-term-memory/', '/.uai/index.uai/'):
            self.assertEqual(self.request(path, query='x=1')[0], '404 Not Found')

    def test_slash_alias_does_not_expand_file_or_api_access(self):
        for path in ('/docs//', '/docs/long-term-memory/', '/docs/../',
                     '/tools/', '/tools/package.py/', '/.uai/', '/static/site.css/',
                     '/api/v1/status/', '/health/live/', '/Docs/'):
            with self.subTest(path=path):
                self.assertEqual(self.request(path)[0], '404 Not Found')
                self.assertEqual(self.request(path, 'HEAD')[2], b'')

    def test_unknown_and_write_requests(self):
        self.assertEqual(self.request('/.env')[0], '404 Not Found')
        self.assertEqual(self.request('/api/v1/releases', 'POST')[0], '405 Method Not Allowed')

    def test_head(self):
        _, headers, body = self.request('/', 'HEAD')
        self.assertEqual(body, b'')
        self.assertGreater(int(headers['Content-Length']), 0)

    def test_escape(self):
        class Repository:
            def list_devices(self):
                return [Device('test', '<script>', 'test', 'test', 'test', 'development')]
        page = Portal(CatalogService(Repository())).page()
        self.assertIn('&lt;script&gt;', page)
        self.assertNotIn('<script>', page)

    def test_meshable_public_brand(self):
        for path in ('/', '/install', '/devices', '/docs', '/downloads', '/releases', '/recovery'):
            with self.subTest(path=path):
                status, _, body = self.request(path)
                self.assertEqual(status, '200 OK')
                self.assertIn(b'| Meshable OS</title>', body)
                self.assertIn(b'MESHABLE<span>.</span>', body)
                self.assertNotIn(b'DualMesh', body)
                self.assertNotIn(b'mesh.builttoresist.com', body)
        self.assertIn(b'Stay connected.<br><em>Beyond the internet.</em>', self.request('/')[2])

    def test_owner_brand_assets(self):
        from pathlib import Path
        from hashlib import sha256
        from app.deployment import verify
        root = Path(__file__).resolve().parents[1]
        identity = verify(root)
        for name, kind in (('meshable-hero.webp','image/webp'),('meshable-logo.png','image/png'),('favicon-16.png','image/png'),('favicon-32.png','image/png')):
            status, headers, body = self.request('/static/' + name)
            self.assertEqual(status,'200 OK')
            self.assertEqual(headers['Content-Type'],kind)
            self.assertEqual(sha256(body).hexdigest(),identity['files']['app/static/'+name])
            self.assertLess(len(body),100_000)
            if kind == 'image/png':
                # PNG IHDR color type 6: actual RGBA, not a white matte.
                self.assertEqual(body[:8], b'\x89PNG\r\n\x1a\n')
                self.assertEqual(body[25], 6)
        # Device screenshots: served as PNG, listed in the identity, shown on Getting started.
        for name in ('pager-welcome', 'pager-contacts', 'pager-chat', 'pager-pairing', 'pager-network',
                     'pager-sound', 'pager-device-tools', 'deck-contacts', 'deck-chat', 'deck-sound'):
            status, headers, body = self.request(f'/static/screen-{name}.png')
            self.assertEqual((status, headers['Content-Type']), ('200 OK', 'image/png'))
            self.assertEqual(sha256(body).hexdigest(), identity['files'][f'app/static/screen-{name}.png'])
            self.assertLess(len(body), 20_000)
        status, _, page = self.request('/getting-started')
        self.assertIn(b'What you will see', page)
        self.assertIn(b'/static/screen-pager-welcome.png', page)
        for path in ('/','/docs','/install'):
            page=self.request(path)[2]
            for name in ('meshable-logo.png','favicon-16.png','favicon-32.png'):
                self.assertIn(('/static/'+name+'?v='+identity['build_id']).encode(),page)
        home=self.request('/')[2]
        self.assertIn(('/static/meshable-hero.webp?v='+identity['build_id']).encode(),home)
        self.assertIn(b'never carries messages from one to the other',home)
        self.assertEqual(self.request('/favicon.ico')[2],self.request('/static/favicon-32.png')[2])
        self.assertNotIn(b'/static/meshable-logo.png',self.request('/docs/offline')[2])

    def test_public_manual_and_legal_pages(self):
        for path, heading in {'/docs': b'Meshable OS user manual', '/status': b'What works today', '/contribute': b'Developers and hardware testers wanted', '/disclaimer': b'Safety and disclaimer', '/terms': b'Terms of use', '/privacy': b'Privacy notice'}.items():
            with self.subTest(path=path):
                status, headers, body = self.request(path)
                self.assertEqual(status, '200 OK')
                self.assertIn(heading, body)
                self.assertNotIn(b'<!-- SOURCE_VERSION -->', body)
                self.assertIn(b'Meshable OS v' + VERSION.encode(), body)
                self.assertIn(b'/terms', body)
                self.assertIn(b'/privacy', body)
                self.assertIn('serial=()', headers['Permissions-Policy'])
                self.assertEqual(self.request(path, 'POST')[0], '405 Method Not Allowed')
        self.assertIn(b'https://github.com/MichaelKappel/Meshable.org/issues/1', self.request('/contribute')[2])
        self.assertIn(b'DRAFT FOR OPERATOR REVIEW', self.request('/terms')[2])
        self.assertIn(b'DRAFT FOR OPERATOR REVIEW', self.request('/privacy')[2])

    def test_bounded_archive_documentation(self):
        response = self.request('/docs/storage/')
        self.assertEqual(response, self.request('/docs/storage'))
        for item in (b'16 retained history entries', b'at most eight result rows', b'damaged later segment', b'not production private storage'):
            self.assertIn(item, response[2])
        self.assertIn(b'bounded streaming shelf page search', self.request('/status')[2])
        self.assertIn(b'archive-find mt 1 BETA', self.request('/docs/offline')[2])

    def test_selective_history_documentation(self):
        for path in ('/docs/messaging', '/docs/messaging/', '/docs/offline'):
            body = self.request(path)[2]
            for item in (b'Copy to RAM history (may duplicate)', b'Remove one from RAM', b'draft-save-key', b'not secure erase'):
                self.assertIn(item, body)
        self.assertIn(b'reviewed selective inbox-to-history copy', self.request('/status')[2])

    def test_settings_reload_review_documentation(self):
        for path in ('/docs/storage', '/docs/storage/', '/docs/offline'):
            body = self.request(path)[2]
            for item in (b'Keep RAM (safe)', b'Reload saved preferences', b'cannot establish a new write baseline', b'Brightness: 100%'):
                self.assertIn(item, body)
        self.assertIn(b'reviewed settings reload', self.request('/status')[2])

    def test_workspace_reload_documentation(self):
        for path in ('/docs/storage', '/docs/storage/', '/docs/offline'):
            body = self.request(path)[2]
            for item in (b'workspace-reload', b'no unsaved workspace edits', b'Workspace reloaded; no disk write', b'writes locked'):
                self.assertIn(item, body)

    def test_native_storage_dispatch_documentation(self):
        for path in ('/docs/developer', '/docs/developer/', '/docs/offline'):
            body=self.request(path)[2]
            for item in (b'Native notification dispatch candidate', b'non-overwriting FreeRTOS notification', b'not a running FreeRTOS scheduler'):
                self.assertIn(item,body)
        for path in ('/docs/storage', '/docs/offline'):
            self.assertIn(b'occupied wake slot, stale ticket and retired offer',self.request(path)[2])

    def test_executor_publication_documentation(self):
        for path in ('/docs/storage', '/docs/storage/', '/docs/offline'):
            body=self.request(path)[2]
            for item in (b'Executor-owned media verification', b'continuous custody epoch', b'Linux directory surrogate retains'):
                self.assertIn(item,body)
        for path in ('/docs/developer', '/docs/developer/', '/docs/offline'):
            body=self.request(path)[2]
            for item in (b'Executor-owned publication verification', b'without CID, I2C or filesystem I/O', b'No synchronous fallback'):
                self.assertIn(item,body)
        self.assertIn(b'executor-owned media verification',self.request('/status')[2])

    def test_idle_custody_documentation(self):
        for path in ('/docs/storage', '/docs/storage/', '/docs/offline'):
            body=self.request(path)[2]
            for item in (b'Idle custody and recovery', b'even when no save or reload is queued', b'preserves current RAM'):
                self.assertIn(item,body)
        for path in ('/docs/developer', '/docs/developer/', '/docs/offline'):
            body=self.request(path)[2]
            for item in (b'Idle custody guard', b'while a task may own it', b'cannot qualify for native executor publication'):
                self.assertIn(item,body)
        self.assertIn(b'idle custody guard',self.request('/status')[2])

    def test_storage_retirement_documentation(self):
        for path in ('/docs/storage', '/docs/storage/', '/docs/offline'):
            body = self.request(path)[2]
            for item in (b'storage-loss', b'cannot be rolled back', b'not physical hot-removal safety'):
                self.assertIn(item, body)
        self.assertIn(b'terminal media-loss retirement', self.request('/status')[2])

    def test_record_validation_documentation(self):
        for path in ('/docs/storage', '/docs/storage/', '/docs/offline'):
            body = self.request(path)[2]
            for item in (b'correct checksum alone is not enough', b'older valid peer', b'sealing is denied while browsing remains possible'):
                self.assertIn(item, body)
        self.assertIn(b'bounded canonical record validation before restore', self.request('/status')[2])
        self.assertIn(b'"flashing_enabled": false', self.request('/api/v1/releases')[2])

    def test_display_strip_evidence_truth_boundary(self):
        for path, text in (('/docs/controls', b'four-scanline strips'),
                           ('/status', b'four-scanline logical display refresh'),
                           ('/api/v1/capabilities', b'four-scanline bounded pixel updates')):
            status, _, body = self.request(path)
            self.assertEqual(status, '200 OK')
            self.assertIn(text, body)
        self.assertIn(b'Physical refresh latency', self.request('/docs/controls')[2])
        self.assertIn(b'"flashing_enabled": false', self.request('/api/v1/releases')[2])

    def test_display_admission_truth_boundary(self):
        for path, text in (('/docs/controls', b'a pixel strip is deferred'),
                           ('/status', b'shared-bus display deferral'),
                           ('/api/v1/capabilities', b'shared-bus deferral'),
                           ('/docs/developer', b'Light controls must be independent of SPI')):
            status, _, body = self.request(path)
            self.assertEqual(status, '200 OK')
            self.assertIn(text, body)
        self.assertIn(b'"flashing_enabled": false', self.request('/api/v1/releases')[2])

    def test_detached_panel_transport_truth_boundary(self):
        for path, text in (('/docs/controls', b'detached ST7796-family byte transport'),
                           ('/status', b'detached ST7796-family strip transport'),
                           ('/api/v1/capabilities', b'detached ST7796-family transport SDK-double tested'),
                           ('/docs/developer', b'Polling may block')):
            status, _, body = self.request(path)
            self.assertEqual(status, '200 OK')
            self.assertIn(text, body)
        self.assertIn(b'"flashing_enabled": false', self.request('/api/v1/releases')[2])

    def test_native_research_build_and_runtime_guidance(self):
        body = self.request('/build-readiness')[2]
        self.assertIn(b'on Windows use WSL2', body)
        self.assertIn(b'sdkconfig.deck', body)
        body = self.request('/docs/developer')[2]
        self.assertIn(b'rejects late or uncertain I2C reads', body)
        self.assertIn(b'without suppressing reception or independent alerts', body)

    def test_native_stack_evidence_truth_boundary(self):
        for path, text in (('/docs/developer', b'schema 3 native receipt'),
                           ('/support', b'Native receipt rejects a stack report'),
                           ('/status', b'native receipt now requires and verifies')):
            status, _, body = self.request(path)
            self.assertEqual(status, '200 OK')
            self.assertIn(text, body)
        _, _, body = self.request('/api/v1/capabilities')
        self.assertIn(b'receipt-bound six-unit stack report checks', body)
        self.assertIn(b'A build is not a release approval', body)
        self.assertIn(b'"flashing_enabled": false', self.request('/api/v1/releases')[2])
