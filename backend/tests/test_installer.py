import hashlib
import re
import unittest
import test_http
from app.interfaces.http import SOURCE_VERSION as VERSION  # one source: CMakeLists.txt


class InstallerTests(unittest.TestCase):
    def setUp(self):
        self.portal = test_http.PortalTests()
        self.portal.setUp()

    def test_the_tracker_page_may_ask_its_tracker(self):
        # Its check over the cable (v0.1.265); the other pages stay without USB.
        _, headers, body = self.portal.request('/tracker')
        self.assertIn('serial=(self)', headers['Permissions-Policy'])
        self.assertIn(b'tracker-check.js', body)
        self.assertIn('serial=()', self.portal.request('/files')[1]['Permissions-Policy'])

    def test_fluid_workspace_is_scoped_to_installer(self):
        for query in ('', 'device=deck'):
            page = self.portal.request('/install',query=query)[2]
            self.assertEqual(page.count(b'class="installer-page"'), 1)
            self.assertEqual(page.count(b'class="installer-screen"'), 1)
            self.assertLess(page.index(b'class="installer-screen"'), page.index(b'<header>'))
            self.assertLess(page.index(b'class="flash-workspace"'), page.index(b'</main></div><footer>'))
        for path in ('/', '/getting-started', '/devices', '/docs'):
            self.assertNotIn(b'class="installer-page"', self.portal.request(path)[2])

    def test_automatic_offer_routes_and_consent(self):
        from unittest.mock import patch
        from app.interfaces.http import Portal
        import json
        base='/api/v1/experimental/'+'a'*64+'/'
        offer=({'version':VERSION,'device':'lilygo-tlora-pager-lr1121',
                'channel':'experimental','manifest':base+'manifest.json'},
               {'builds':[{'chipFamily':'ESP32-S3','parts':[{'path':base+'bootloader.bin','offset':0}]}]},
               {'bootloader.bin':b'fixture-only'})
        with patch.object(Portal,'experimental_release',return_value=offer):
            status,headers,body=self.portal.request('/install')
            self.assertEqual(status,'200 OK')
            self.assertIn('serial=(self)',headers['Permissions-Policy'])
            self.assertIn(b'data-manifest=',body)
            self.assertEqual(body.count(b'data-install-check'),4)
            self.assertIn(b'class="installer-screen"',body)
            self.assertIn(b'experimental-install.js',body)
            self.assertTrue(json.loads(self.portal.request('/api/v1/releases')[2])['flashing_enabled'])
            self.assertEqual(json.loads(self.portal.request(base+'manifest.json')[2]),offer[1])
            self.assertEqual(self.portal.request(base+'bootloader.bin')[2],b'fixture-only')
            self.assertEqual(self.portal.request(base+'other/bootloader.bin')[0],'404 Not Found')
            self.assertEqual(self.portal.request(base+'bootloader.bin','HEAD')[2],b'')
            self.assertEqual(self.portal.request(base+'bootloader.bin','POST')[0],'405 Method Not Allowed')
            self.assertIn(b'Experimental firmware available',self.portal.request('/releases')[2])
            self.assertIn(b'id="new"',self.portal.request('/releases')[2])
        self.assertEqual(self.portal.request(base+'bootloader.bin')[0],'404 Not Found')

    def test_deck_installer_is_separate(self):
        from unittest.mock import patch
        from app.interfaces.http import Portal
        html=self.portal.request('/install',query='device=deck')[2]
        self.assertIn(b'data-board="deck"',html)
        self.assertNotIn(b'data-install-check',html)
        base='/api/v1/experimental/deck/'+'a'*64+'/'
        offer=({'version':VERSION,'manifest':base+'manifest.json'}, {}, {'bootloader.bin':b'deck-only'})
        with patch.object(Portal,'experimental_release',side_effect=lambda deck=False: offer if deck else None):
            status,h,html=self.portal.request('/install',query='device=deck&ready=' + VERSION)
            self.assertIn(b'T-Deck Plus',html)
            self.assertEqual(html.count(b'data-install-check'),4)
            self.assertIn(b'class="installer-screen"',html)
            self.assertIn(('data-version="' + VERSION + '"').encode(),html)
            self.assertIn(b'/experimental/deck/',html)
            self.assertIn('serial=(self)',h['Permissions-Policy'])
            self.assertNotIn(b'data-install-check',self.portal.request('/install')[2])
            self.assertEqual(self.portal.request(base+'bootloader.bin')[2],b'deck-only')
            self.assertEqual(self.portal.request(base.replace('/deck/','/')+'bootloader.bin')[0],'404 Not Found')

    def test_dedicated_installer(self):
        status, headers, body = self.portal.request('/install')
        self.assertEqual(status, '200 OK')
        for text in (b'data-board="pager"', b'id="while-it-builds"', b'/static/installer.js', b'/pager-trial#demo'):
            self.assertIn(text, body)
        self.assertIn('serial=(self)', headers['Permissions-Policy'])
        self.assertNotIn(b'<!-- DEVICE_OPTIONS -->', body)
        self.assertNotIn(b'One device.', body)

    def test_page_while_the_firmware_is_built(self):
        # v0.1.252: until then this page showed an old practice form that said
        # "Installation is locked" and "MeshCore (planned)" while a build ran.
        for query in ('', 'device=pager', 'device=deck', 'device=tdeck'):
            _, headers, page = self.portal.request('/install', query=query)
            for text in (b'While it builds', b'replaces that firmware and its settings', b'/recovery',
                         b'https://flasher.meshcore.io/', b'https://flasher.meshtastic.org/'):
                self.assertIn(text, page, query)
            for text in (b'locked', b'planned', b'<form', b'Connect &amp; install', b'data-install-check', b'<!-- '):
                self.assertNotIn(text, page, query)
            self.assertIn('serial=(self)', headers['Permissions-Policy'])
            self.assertEqual(b'/recovery#deck' in page, 'deck' in query)
            self.assertEqual(b'/pager-trial' in page, 'deck' not in query)
        self.assertIn(b'Meshtastic backup', self.portal.request('/recovery')[2])
        self.assertEqual(self.portal.request('/install', 'POST')[0], '405 Method Not Allowed')

    def test_script_allowlist(self):
        status, headers, body = self.portal.request('/static/installer.js')
        self.assertEqual(status, '200 OK')
        self.assertEqual(headers['Content-Type'], 'application/javascript; charset=utf-8')
        self.assertIn(b'isSecureContext', body)
        self.assertIn(b'fetch("/api/v1/firmware-build"', body)
        for forbidden in (b'requestPort(', b'getPorts(', b'localStorage', b'sessionStorage', b'sendBeacon'):
            self.assertNotIn(forbidden, body)
        self.assertEqual(self.portal.request('/static/other.js')[0], '404 Not Found')

    def test_usb_tool_is_our_own_unmodified_copy(self):
        """v0.1.244: the tool that writes a device comes from this website only,
        byte for byte the reviewed npm release, with its licences beside it."""
        name = '/static/esptool-js-0-7-1.js'
        status, headers, tool = self.portal.request(name)
        self.assertEqual((status, headers['Content-Type']), ('200 OK', 'application/javascript; charset=utf-8'))
        self.assertEqual(hashlib.sha256(tool).hexdigest(),
                         'd6a4b0b7c9b747a7370cfa976164a962f56332d5faa7c3b45cdb95a2a8b1d456')
        status, headers, licences = self.portal.request('/static/esptool-js-licenses.txt')
        self.assertEqual((status, headers['Content-Type']), ('200 OK', 'text/plain; charset=utf-8'))
        for text in (b'Apache License', b'Vitaly Puzrin', b'Jean-loup Gailly', b'atob-lite'):
            self.assertIn(text, licences)
        script = self.portal.request('/static/experimental-install.js')[2].decode()
        self.assertEqual(re.findall(r"\bimport\('([^']+)'\)", script), [name])
        # No page may run a script from another site, whatever a template says.
        for path in ('/install', '/recovery', '/join', '/'):
            _, headers, body = self.portal.request(path)
            policy = dict(part.strip().split(' ', 1) for part in headers['Content-Security-Policy'].split(';'))
            self.assertEqual(policy.get('script-src', policy['default-src']), "'self'", path)
            self.assertEqual(re.findall(rb'<script[^>]+src="(?!/static/)[^"]*"', body), [], path)

    def test_recovery_and_releases(self):
        self.assertIn(b'Recover your device', self.portal.request('/recovery')[2])
        self.assertIn(b'No firmware releases yet', self.portal.request('/downloads')[2])
        self.assertIn(b'No firmware releases yet', self.portal.request('/releases')[2])

    def test_local_file_check(self):
        _, headers, body = self.portal.request('/tools/file-check')
        for item in (b'id="firmware-file"', b'id="expected-sha256"', b'/static/file-check.js', b'No file is uploaded'):
            self.assertIn(item, body)
        self.assertIn('serial=()', headers['Permissions-Policy'])
        status, _, script = self.portal.request('/static/file-check.js')
        self.assertEqual(status, '200 OK')
        self.assertIn(b'crypto.subtle.digest', script)
        for forbidden in (b'fetch(', b'XMLHttpRequest', b'requestPort(', b'localStorage'):
            self.assertNotIn(forbidden, script)
        self.assertIn(b'wiki.lilygo.cc', self.portal.request('/recovery')[2])

    def test_no_file_is_asked_for(self):
        import json
        _, headers, page = self.portal.request('/install')
        self.assertNotIn(b'type="file"', page)
        self.assertNotIn(b'/static/file-check.js', page)
        self.assertIn(b'No manual file selection or upload required', page)
        release = json.loads(self.portal.request('/api/v1/releases')[2])
        self.assertEqual(release, {'releases': [], 'flashing_enabled': False})
        self.assertIn('serial=(self)', headers['Permissions-Policy'])
        self.assertEqual(self.portal.request('/tools/file-check', 'POST')[0], '405 Method Not Allowed')

    def test_readiness_is_not_install_approval(self):
        _, headers, page = self.portal.request('/install')
        self.assertNotIn(b'data-install-check', page)
        self.assertIn('serial=(self)', headers['Permissions-Policy'])
        _, _, releases = self.portal.request('/releases')
        for label in (b'Compiled twice by this website', b'Not reported yet', b'not validated on every board', b'Approved releases</dt><dd>None'):
            self.assertIn(label, releases)
        self.assertIn(b'"flashing_enabled": false', self.portal.request('/api/v1/releases')[2])

    def test_complete_private_preflight(self):
        status, headers, body = self.portal.request('/tools/flash-plan')
        self.assertEqual(status,'200 OK')
        for value in (b'plan-file',b'plan-binaries',b'No flash approval',b'/static/flash-plan.js'):
            self.assertIn(value,body)
        self.assertIn('serial=()', headers['Permissions-Policy'])
        status, _, js = self.portal.request('/static/flash-plan.js')
        self.assertEqual(status,'200 OK')
        for forbidden in (b'requestPort(',b'fetch(',b'XMLHttpRequest',b'localStorage'):
            self.assertNotIn(forbidden,js)
        self.assertEqual(self.portal.request('/flash-plan.json')[0], '404 Not Found')
        self.assertEqual(self.portal.request('/bootloader.bin')[0], '404 Not Found')
        self.assertIn(b'https://xinyuan-lilygo.github.io/LilyGoLib/web-flasher/', self.portal.request('/install')[2])

class TrialTests(unittest.TestCase):
    def test_isolated_trial(self):
        import hashlib, base64
        portal = test_http.PortalTests()
        portal.setUp()
        status, headers, page = portal.request('/pager-trial')
        self.assertEqual(status, '200 OK')
        self.assertIn('serial=(self)', headers['Permissions-Policy'])
        self.assertIn('noindex', headers['X-Robots-Tag'])
        policy = headers['Content-Security-Policy']
        for directive in ("connect-src 'none'", "frame-ancestors 'none'", "default-src 'none'"):
            self.assertIn(directive, policy)
        for tag in (b'script', b'style'):
            content = page.split(b'<'+tag+b'>')[1].split(b'</'+tag+b'>')[0]
            match = b"sha256-" + base64.b64encode(hashlib.sha256(content).digest())
            self.assertIn(match, page)
            self.assertIn(match.decode(), policy)
        self.assertIn(b'href="/pager-trial"', portal.request('/install')[2])
        self.assertEqual(portal.request('/pager-trial','HEAD')[2], b'')
        for path, verb in [('/pager-trial','POST'),('/pager-trial/','GET')]:
            self.assertIn('serial=()', portal.request(path,verb)[1]['Permissions-Policy'])
        from unittest.mock import patch
        with patch.object(test_http.Portal,'deployment_acceptance',return_value=({'package_match':False},{})):
            status, headers, page = portal.request('/pager-trial')
            self.assertTrue(status.startswith('503'))
            self.assertIn('serial=()', headers['Permissions-Policy'])
            self.assertNotIn(b'requestPort',page)
