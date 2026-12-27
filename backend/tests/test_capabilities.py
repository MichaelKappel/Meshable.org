import io
import json
import unittest
from dataclasses import asdict
from wsgiref.util import setup_testing_defaults
import source_test_bootstrap  # production entry, once per test interpreter
from app import create_app
from app.application.capabilities import CAPABILITIES, MATURITY_LABELS
from app.interfaces.http import SOURCE_VERSION


class CapabilityTests(unittest.TestCase):
    def setUp(self):
        self.portal = create_app()

    def request(self, path, method='GET', query=''):
        env = {}; setup_testing_defaults(env)
        env.update(PATH_INFO=path, REQUEST_METHOD=method, QUERY_STRING=query, **{'wsgi.input': io.BytesIO()})
        response = []
        body = b''.join(self.portal(env, lambda s, h: response.extend([s, dict(h)])))
        return *response, body

    def test_registry_links_and_boundaries(self):
        ids = [c.id for c in CAPABILITIES]
        self.assertEqual(len(ids), len(set(ids)))
        self.assertEqual(set(c.maturity for c in CAPABILITIES), set(MATURITY_LABELS))
        status = self.portal.page('/status')
        contribute = self.portal.page('/contribute')
        for c in CAPABILITIES:
            self.assertIn('id="cap-' + c.id + '"', status)
            self.assertIn(c.title, status)
            if c.maturity != 'locked':
                self.assertIn('/status#cap-' + c.id, contribute)
        self.assertNotIn('/status#cap-release', contribute)
        self.assertEqual(next(c for c in CAPABILITIES if c.id == 'release').maturity, 'locked')

    def test_words_match_what_was_seen(self):
        # v0.1.254: the table is for people who own a device. "Seen" is only
        # what the owner reported (.uai/progress.uai); all else says plainly
        # that nobody has tried it, and nothing is written in workshop terms.
        for c in CAPABILITIES:
            if c.maturity == 'seen':
                self.assertIn(c.id, ('messaging', 'controls', 'board', 'native-build'))
            elif c.id not in ('portal', 'security', 'release'):
                self.assertRegex(c.evidence, 'device yet|not on a device|untested on', c.id)
            text = ' '.join((c.title, c.evidence, c.next_step, c.contribution))
            self.assertLess(len(c.evidence), 460, c.id)
            for word in ('SDK', 'double', 'receipt-bound', 'epoch', 'synthetic', 'host-tested', 'detached', 'custody', 'G0', 'G1'):
                self.assertNotIn(word, text)
            page, _, anchor = c.guide.partition('#')
            self.assertIn(f'id="{anchor}"' if anchor else '<main', self.portal.page(page))

    def test_radio_evidence_is_not_physical_support(self):
        # v0.1.215: a real LR1121 driver and Meshtastic node replace the
        # detached probe, but nothing has been observed over the air.
        radio = next(c for c in CAPABILITIES if c.id == 'radio')
        self.assertEqual(radio.maturity, 'unvalidated')
        self.assertIn('untested on hardware', radio.evidence)
        self.assertIn('official Meshtastic classes', radio.evidence)
        self.assertIn('MeshCore\'s own code', radio.evidence)
        self.assertIn('one network at a time', radio.evidence)
        self.assertIn('untested on air', radio.evidence)
        self.assertIn('SX1262', radio.evidence)
        self.assertIn('untested on hardware', radio.evidence)
        self.assertIn('exclusive SPI reservation', self.portal.page('/docs/controls'))
        self.assertFalse(self.portal.release_status()['flashing_enabled'])

    def test_registry_api_contract(self):
        route = '/api/v1/capabilities'
        status, headers, body = self.request(route)
        self.assertEqual(status, '200 OK')
        self.assertEqual(headers['Content-Type'], 'application/json; charset=utf-8')
        self.assertEqual(json.loads(body), {'project_version': SOURCE_VERSION, 'capabilities': [asdict(c) for c in CAPABILITIES], 'flashing_enabled': False})
        self.assertEqual(self.request(route, 'HEAD')[2], b'')
        self.assertEqual(self.request(route, 'POST')[0], '405 Method Not Allowed')
        self.assertEqual(self.portal.release_status(), {'releases': [], 'flashing_enabled': False})

    def test_report_stays_local(self):
        status, headers, body = self.request('/support', query='secret=synthetic-not-reflected')
        self.assertEqual(status, '200 OK')
        self.assertIn(b'data-version="' + SOURCE_VERSION.encode() + b'"', body)
        self.assertIn(b'id="report-controls" hidden', body)
        self.assertNotIn(b'synthetic-not-reflected', body)
        self.assertIn("form-action 'none'", headers['Content-Security-Policy'])
        self.assertEqual(self.request('/support', 'POST')[0], '405 Method Not Allowed')
        self.assertEqual(self.request('/api/v1/report', 'POST')[0], '405 Method Not Allowed')
        self.assertNotIn(b'<form', body)
        self.assertNotIn(b'type="file"', body)
        script = self.portal.static['/static/support.js'][1]
        for forbidden in (b'fetch(', b'XMLHttpRequest', b'localStorage', b'sessionStorage', b'innerHTML', b'sendBeacon', b'navigator.clipboard', b'window.open'):
            self.assertNotIn(forbidden, script)

    def test_compile_contribution_route_is_not_release_approval(self):
        body = self.portal.page('/docs/developer')
        self.assertIn('id="compile-check"', body)
        self.assertIn('tools/public_native_summary.py', body)
        self.assertIn('Nothing runs on GitHub', body)
        self.assertIn('/docs/developer#compile-check', self.portal.page('/contribute'))
        self.assertEqual(self.portal.release_status(), {'releases': [], 'flashing_enabled': False})

    def test_complete_flagship_vision_is_not_install_support(self):
        page = self.portal.page('/devices')
        self.assertIn('id="flagship-vision"', page)
        for i in range(1,21):
            self.assertEqual(page.count(f'id="cap-vision-{i:02d}"'), 1)
        self.assertIn('none of these capabilities has passed its formal test', page)
        self.assertIn('/devices#flagship-vision', self.portal.page('/'))
        self.assertFalse(self.portal.release_status()['flashing_enabled'])
