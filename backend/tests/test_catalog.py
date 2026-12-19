import unittest
import source_test_bootstrap  # production entry, once per test interpreter
from app.application.catalog import CatalogService
from app.infrastructure.catalog import StaticDeviceRepository


class CatalogTests(unittest.TestCase):
    def test_first_device(self):
        devices = CatalogService(StaticDeviceRepository()).devices()
        self.assertEqual(len(devices), 2)
        self.assertEqual(devices[0].id, 'lilygo-tlora-pager-lr1121')
        self.assertEqual(devices[0].status, 'development')
        self.assertEqual(devices[0].radio, 'LR1121')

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
