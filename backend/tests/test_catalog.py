import unittest
import source_test_bootstrap  # production entry, once per test interpreter
from app.application.catalog import CatalogService
from app.infrastructure.catalog import StaticDeviceRepository


class CatalogTests(unittest.TestCase):
    def test_first_device(self):
        devices = CatalogService(StaticDeviceRepository()).devices()
        self.assertEqual(len(devices), 9)
        self.assertEqual(devices[0].id, 'lilygo-tlora-pager-lr1121')
        self.assertEqual(devices[0].status, 'verified')
        self.assertTrue(devices[0].radio.startswith('LR1121'))
        self.assertEqual([d.id for d in devices if d.status == 'verified'],
                         ['lilygo-tlora-pager-lr1121', 'lilygo-t-deck-plus-915'])

    def test_every_version_has_build_status_and_honest_record(self):
        from app.domain.catalog import VARIANTS, profile, BUILDS
        for key, variant in VARIANTS.items():
            item = profile(key)
            self.assertIn(variant['build'], BUILDS)
            self.assertIn(item['status'], ('verified', 'unverified'))
            self.assertTrue(item['target'].startswith('/install'))
            self.assertIn(item['radio'].split()[0].split('(')[0], item['radio'])
            if item['status'] == 'verified':
                # Only reported physical checks, each with its version, date and source.
                self.assertTrue(item['verified'] and item['verified_on'] and item['verified_by'])
                for what, version in item['verified']:
                    self.assertRegex(version, r'^0\.1\.\d{3}$')
                    self.assertIn(what, item['verification'])
                    self.assertIn('(v' + version + ')', item['verification'])
                self.assertIn('Seen on a real device', item['verification'])
            else:
                self.assertNotIn('verified', item)
                self.assertTrue(item['verification'].startswith('Unverified'))
                self.assertIn('recovery', item['verification'])
        self.assertEqual(len({v['id'] for v in VARIANTS.values()}), len(VARIANTS))

    def test_versions_route_to_their_build(self):
        from test_http import PortalTests
        portal = PortalTests()
        portal.setUp()
        for key, build in [('pager', 'pager'), ('pager-sx1262', 'pager'), ('pager-si4432', 'pager'),
                           ('deck', 'deck'), ('deck-868', 'deck'), ('tdeck', 'deck')]:
            status, _, html = portal.request('/install', query='device=' + key)
            self.assertTrue(status.startswith('200'), key)
            self.assertIn(f'data-board="{build}" data-device="{key}"'.encode(), html)
            self.assertIn(f'value="{key}"'.encode(), html)
            badge = b'<span class="tag">' + (b'Verified' if key in ('pager', 'deck') else b'Unverified') + b'</span>'
            self.assertIn(badge, html)
            self.assertIn(b'device-report.yml', html)
        for query in ('device=bogus', 'device=pager&device=deck', 'device='):
            self.assertTrue(portal.request('/install', query=query)[0].startswith('400'), query)
        page = portal.request('/devices')[2]
        for key in ('pager', 'pager-sx1262', 'pager-sx1280', 'pager-cc1101', 'pager-si4432', 'deck', 'deck-868', 'deck-433', 'tdeck'):
            self.assertIn(f'id="version-{key}"'.encode(), page)
        self.assertIn(b'beta-tester.yml', page)
        self.assertNotIn(b'No device is approved', page)
        guide = portal.request('/getting-started', query='device=pager-cc1101')[2]
        self.assertIn(b'Unverified', guide)
        self.assertIn(b'/install?device=pager-cc1101', guide)

    def test_guide_only_variant_overrides_without_inheriting_flash_target(self):
        from app.domain.catalog import VARIANTS
        from unittest.mock import patch
        from test_http import PortalTests
        portal = PortalTests()
        portal.setUp()
        example = dict(family='pager', manufacturer='Example', model='Variant', variant='A',
                       platform='test', id='example-a', radio='test',
                       instructions={'wake':'Tap <X>', 'buttons':{'CAPS and ALT':None}})
        with patch.dict(VARIANTS, {'example':example}):
            html = portal.request('/getting-started',query='device=example')[2]
            self.assertIn(b'Tap &lt;X&gt;',html)
            self.assertIn(b'Wheel and Enter',html)
            self.assertNotIn(b'CAPS and ALT',html)
            self.assertIn(b'Firmware is unavailable',html)
            self.assertNotIn(b'value="example"',portal.request('/install')[2])
            self.assertNotIn(b'automatic-build-status',portal.request('/install',query='device=example')[2])

    def test_shared_guide_and_installer(self):
        from test_http import PortalTests
        portal = PortalTests()
        portal.setUp()
        for key in ['general','deck','pager','unknown']:
            html=portal.request('/getting-started',query='device='+key)[2]
            self.assertEqual(html.count(b'data-guide="'),1)
            self.assertIn(('data-guide="'+('general' if key=='unknown' else key)+'"').encode(),html)
            self.assertNotIn(b'automatic-build-status',html)
        for query in ['', 'device=deck']:
            html=portal.request('/install',query=query)[2]
            self.assertEqual(html.count(b'id="guide-device"'),1)
            self.assertEqual(html.count(b'id="automatic-build-status"'),1)
            self.assertIn(b'value="deck"',html)
            self.assertIn(b'value="pager"',html)
