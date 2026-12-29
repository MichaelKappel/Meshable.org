"""Local identity workstation integration, not full HTTP verification."""
import json
import re
import unittest
import source_test_bootstrap  # production entry, once per test interpreter
from app import create_app
from app.deployment import BRAND_ASSETS
from app.interfaces.http import SOURCE_VERSION

class DeploymentCheckTests(unittest.TestCase):
    def test_local_tool_matches_public_identity(self):
        app = create_app()
        page = app.page('/tools/deployment-check')
        self.assertIn(f'data-version="{SOURCE_VERSION}"', page)
        self.assertIn(f'data-build="{app.build_id}"', page)
        self.assertIn('data-match="true"', page)
        self.assertIn('id="expected-file"', page)
        self.assertIn('id="pair-archives"', page)
        self.assertIn('id="pair-verify"', page)
        self.assertIn('update-preflight', app.static['/static/deployment-check.js'][1].decode())
        self.assertIn('id="observed-identity"', page)
        self.assertIn('id="clear-identities"', page)
        self.assertIn('No upload', page)
        self.assertIn('not installation or full verification', page)
        self.assertNotIn('<form', page)
        self.assertIn('<noscript>', page)
        self.assertIn('/static/deployment-check.js?v='+app.build_id, page)
        self.assertIn('/tools/deployment-check', app.page('/deployment'))
        self.assertIn('/tools/deployment-check', app.page('/support'))
        self.assertIn('browser-local identity comparison', app.page('/privacy'))
        self.assertNotIn('<!-- BUILD_MATCH -->', page)
        source = app.static['/static/deployment-check.js'][1]
        for token in (b'fetch(',b'XMLHttpRequest',b'localStorage',b'sessionStorage',b'innerHTML',b'navigator.sendBeacon'):
            self.assertNotIn(token, source)
        # The browser page takes every picture that the server and the package list.
        pictures = re.search(r'const pictures = /(.+)/;', source.decode())[1].replace(r'\/', '/')
        for asset in BRAND_ASSETS:
            self.assertRegex(asset, pictures)
        for other in ('app/static/screen-.png', 'app/static/screen-a/b.png', 'app/static/other.png', 'app/screen-a.png'):
            self.assertNotRegex(other, pictures)
        self.assertEqual(app.release_status(), {'releases': [], 'flashing_enabled': False})

    def test_reported_mixed_state_is_preserved(self):
        app = create_app()
        app.identity['package_match'] = False
        self.assertIn('data-match="false"', app.page('/tools/deployment-check'))
        result=[]
        body=b''.join(app({'PATH_INFO':'/api/v1/deployment','REQUEST_METHOD':'GET'},lambda s,h:result.append(s)))
        self.assertEqual(result,['200 OK'])
        self.assertFalse(json.loads(body)['package_match'])

    def test_read_only_route(self):
        app=create_app()
        for method,status in [('GET','200 OK'),('HEAD','200 OK'),('POST','405 Method Not Allowed')]:
            response=[]
            body=b''.join(app({'PATH_INFO':'/tools/deployment-check','REQUEST_METHOD':method},lambda s,h:response.extend([s,dict(h)])))
            self.assertEqual(response[0],status)
            self.assertEqual(response[1]['X-Meshable-Version'],SOURCE_VERSION)
            if method=='HEAD': self.assertEqual(body,b'')
