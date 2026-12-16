import unittest
import test_http


class InstallerTests(unittest.TestCase):
    def setUp(self):
        self.portal = test_http.PortalTests()
        self.portal.setUp()

    def test_dedicated_installer(self):
        status, headers, body = self.portal.request('/install')
        self.assertEqual(status, '200 OK')
        for text in (b'id="device"', b'lilygo-tlora-pager-lr1121', b'id="prep-progress"', b'/static/installer.js', b'button type="button" disabled'):
            self.assertIn(text, body)
        self.assertIn('serial=()', headers['Permissions-Policy'])
        self.assertNotIn(b'<!-- DEVICE_OPTIONS -->', body)
        self.assertNotIn(b'One device.', body)

    def test_risk_review_precedes_usb_and_cannot_unlock_it(self):
        _, headers, page = self.portal.request('/install')
        self.assertLess(page.index(b'id="backup"'), page.index(b'id="risk"'))
        self.assertLess(page.index(b'id="risk"'), page.index(b'USB CONNECTION'))
        for text in (b'Disclaimer and risk waiver', b'Proposed waiver', b'Windows',
                     b'id="risk" disabled', b'id="cancel-review" disabled', b'/disclaimer',
                     b'button type="button" disabled>Connect &amp; install', b'/terms'):
            self.assertIn(text, page)
        self.assertNotIn(b'<form', page)
        self.assertIn('serial=()', headers['Permissions-Policy'])
        self.assertIn(b'Meshtastic backup', self.portal.request('/recovery')[2])
        self.assertEqual(self.portal.request('/install', 'POST')[0], '405 Method Not Allowed')

    def test_script_allowlist(self):
        status, headers, body = self.portal.request('/static/installer.js')
        self.assertEqual(status, '200 OK')
        self.assertEqual(headers['Content-Type'], 'application/javascript; charset=utf-8')
        self.assertIn(b'isSecureContext', body)
        self.assertIn(b'fetch("/api/v1/releases"', body)
        self.assertIn(b'id="refresh-releases"', self.portal.request('/install')[2])
        for forbidden in (b'requestPort(', b'getPorts(', b'localStorage', b'sessionStorage', b'sendBeacon'):
            self.assertNotIn(forbidden, body)
        self.assertEqual(self.portal.request('/static/other.js')[0], '404 Not Found')

    def test_recovery_and_releases(self):
        self.assertIn(b'Protect your device', self.portal.request('/recovery')[2])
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

    def test_official_release_first(self):
        import json
        _, headers, page = self.portal.request('/install')
        self.assertIn(b'id="firmware-version" disabled', page)
        self.assertIn(b'No published releases', page)
        self.assertIn(b'/tools/file-check', page)
        self.assertNotIn(b'type="file"', page)
        self.assertNotIn(b'/static/file-check.js', page)
        self.assertIn(b'No manual file selection or upload required', page)
        self.assertIn(b'https://flasher.meshcore.io/', page)
        self.assertIn(b'https://flasher.meshtastic.org/', page)
        release = json.loads(self.portal.request('/api/v1/releases')[2])
        self.assertEqual(release, {'releases': [], 'flashing_enabled': False})
        self.assertIn(b'<dt>Published releases</dt><dd>0</dd>', page)
        self.assertIn('serial=()', headers['Permissions-Policy'])
        self.assertEqual(self.portal.request('/tools/file-check', 'POST')[0], '405 Method Not Allowed')

    def test_readiness_is_not_install_approval(self):
        _, headers, page = self.portal.request('/install')
        self.assertIn(b'Blocked by this preview', page)
        self.assertIn('serial=()', headers['Permissions-Policy'])
        _, _, releases = self.portal.request('/releases')
        for label in (b'Native tests only', b'ESP32 compilation', b'Physical recovery', b'Locked'):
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
