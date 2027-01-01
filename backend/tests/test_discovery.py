"""Regression checks against the actual WSGI response, including every public source."""
import json
import re
import unittest
from html import unescape
from urllib.parse import urlsplit
from xml.etree import ElementTree
import test_http
from app.application import discovery
from app.interfaces.http import PAGE_ROUTES, SOURCE_VERSION


def graph(body):
    data, = re.findall(r'<script type="application/ld\+json">(.*?)</script>', body, re.S)
    return json.loads(data)['@graph']


class DiscoveryTests(unittest.TestCase):
    def setUp(self):
        self.portal = test_http.PortalTests()
        self.portal.setUp()
        self.request = self.portal.request

    def test_one_line_of_news_and_its_page(self):
        home = self.request('/')[2].decode()
        line = home[home.index('<a class="news-line"'):]
        line = line[:line.index('</a>')]
        self.assertIn('href="/whats-new"', line)
        self.assertLess(len(re.sub('<[^>]+>', '', line)), 90)  # stays thin
        page = self.request('/whats-new')[2].decode()
        for part in ('<h1>What is new</h1>', 'id="can-do"', 'id="versions"'):
            self.assertIn(part, page)

    def test_portable_profiles_guide(self):
        path = '/portable-profiles'
        home = self.request('/')[2].decode()
        self.assertIn('href="/portable-profiles"', home)
        status, _, data = self.request(path)
        self.assertEqual(status, '200 OK')
        guide = data.decode()
        self.assertIn('<h1>SD card identities</h1>', guide)
        self.assertNotIn('id="automatic-build-status"', guide)
        self.assertNotIn('<!-- ', guide.split('<article class="profiles">')[1].split('</article>')[0])
        self.assertEqual(guide.count('type="radio" name="sample"'), 3)
        for key in ('a', 'b', 'out'):
            self.assertIn(f'for="card-{key}"', guide)
            self.assertIn(f'class="sample-{key}"', guide)
        for anchor in ('setup', 'eject', 'backup'):
            self.assertIn(f'href="#{anchor}"', guide)
            self.assertEqual(guide.count(f'id="{anchor}"'), 1)
        for term in ('base identity', 'first-run setup', 'IDENT0.DAT', 'IDENT1.DAT', 'unencrypted', 'pair Bluetooth contacts again'):
            self.assertIn(term, guide)
        self.assertEqual(self.request(path, method='HEAD')[2], b'')

    def test_bluetooth_contacts_guide(self):
        home = self.request('/')[2].decode()
        self.assertIn('href="/bluetooth"', home)
        status, _, data = self.request('/bluetooth')
        self.assertEqual(status, '200 OK')
        guide = data.decode()
        self.assertIn('<h1>Bluetooth contacts</h1>', guide)
        for anchor in ('pair', 'settings', 'message', 'privacy', 'report'):
            self.assertEqual(guide.count(f'id="{anchor}"'), 1)
        for anchor in ('pair', 'settings', 'message', 'privacy'):
            self.assertIn(f'href="#{anchor}"', guide)
        # Honest scope: the legality warning, no LoRa sending, untested hardware,
        # the install erase and the exact MeshCore preset values.
        for term in ('Only switch if it is legal where you are', 'amateur radio license',
                     'sends over Meshtastic LoRa', 'not yet tested on physical hardware',
                     'Keep contacts and settings', '910.525 MHz, 62.5 kHz, SF7, CR5',
                     'numeric comparison', 'fixed Bluetooth address', 'issues/new?template=device-report.yml'):
            self.assertIn(term, guide)
        self.assertNotIn('<!-- ', guide.split('<article class="profiles bluetooth-guide">')[1].split('</article>')[0])
        support = self.request('/support')[2].decode()
        self.assertIn('id="bluetooth-help"', support)
        self.assertIn('href="/bluetooth"', support)

    def test_join_page(self):
        home = self.request('/')[2].decode()
        self.assertIn('href="/join"', home)
        status, headers, data = self.request('/join')
        self.assertEqual(status, '200 OK')
        page = data.decode()
        self.assertIn('<h1>Join a network</h1>', page)
        for anchor in ('offer', 'pager', 'phone', 'make', 'privacy'):
            self.assertEqual(page.count(f'id="{anchor}"'), 1)
            self.assertIn(f'href="#{anchor}"', page)
        # The invitation lives only in the fragment; the page renders it locally.
        for term in ('never reaches meshable.org', 'Only join if it is legal where you are',
                     'Anyone holding a tag with the key can join and read the network',
                     'Chrome on Android', 'has no NFC reader', 'issues/new?template=device-report.yml',
                     'src="/static/join.js', 'id="join-offer" hidden'):
            self.assertIn(term, page)
        status, _, script = self.request('/static/join.js')
        self.assertEqual(status, '200 OK')
        self.assertIn(b'MeshableJoin', script)
        support = self.request('/support')[2].decode()
        for anchor in ('lora-help', 'nfc-help'):
            self.assertIn(f'id="{anchor}"', support)
        self.assertIn('href="/join"', support)

    def test_canonical_sitemap_and_page_metadata(self):
        xml = ElementTree.fromstring(self.request('/sitemap.xml')[2])
        urls = [loc.text for loc in xml.iter('{http://www.sitemaps.org/schemas/sitemap/0.9}loc')]
        routes = PAGE_ROUTES - set(discovery.UTILITIES) - {'/downloads', '/docs/offline'}
        self.assertCountEqual(urls, ['https://meshable.org' + path for path in routes])
        seen = set()
        for path in sorted(routes):
            with self.subTest(path=path):
                status, headers, body = self.request(path, query='utm_source=discard', HTTP_HOST='example.invalid')
                self.assertEqual(status, '200 OK')
                self.assertNotIn('X-Robots-Tag', headers)
                html = body.decode()
                url = 'https://meshable.org' + path
                self.assertEqual(re.findall(r'rel="canonical" href="(.*?)"', html), [url])
                self.assertNotIn('example.invalid', html)
                self.assertNotIn('utm_source', html)
                title, = re.findall('<title>(.*?)</title>', html)
                desc, = re.findall('name="description" content="(.*?)"', html)
                for text in (title, desc):
                    self.assertTrue(text)
                    self.assertNotIn(text, seen)
                    seen.add(text)
                site, page = graph(html)
                self.assertEqual((page['url'], page['name'], page['description']), (url, unescape(title), unescape(desc)))
                self.assertEqual(page['isPartOf']['@id'], site['@id'])
                self.assertIn('property="og:url" content="' + url + '"', html)
                self.assertIn('name="twitter:card" content="summary_large_image"', html)
                self.assertIn('property="og:image" content="https://meshable.org/static/meshable-hero.webp"', html)
        self.assertIn(b'rel="canonical" href="https://meshable.org/releases"', self.request('/downloads')[2])

    def test_utility_exclusions_and_robots(self):
        for path in ('/admin/setup','/admin','/tools/file-check','/tools/flash-plan',
                     '/tools/deployment-check','/docs/offline','/health/live','/api/v1/status','/unknown'):
            _, headers, body = self.request(path)
            self.assertIn('noindex', headers['X-Robots-Tag'])
            self.assertNotIn(b'application/ld+json', body)
        self.assertIn(b'Sitemap: https://meshable.org/sitemap.xml', self.request('/robots.txt')[2])
        guide = self.request('/llms.txt')[2]
        self.assertIn(SOURCE_VERSION.encode(), guide)
        for private in (b'/admin',b'meshable-private',b'owner-access'):
            self.assertNotIn(private, guide)

    def test_visible_answers_equal_json_and_schema(self):
        page = self.request('/answers')[2].decode()
        visible = page.split('<main ', 1)[1].split('</main>')[0]
        structured = graph(page)[1]
        self.assertEqual(structured['@type'], 'FAQPage')
        catalog = json.loads(self.request('/api/v1/answers')[2])
        self.assertFalse(catalog['flashing_enabled'])
        self.assertEqual(catalog['project_version'], SOURCE_VERSION)
        rows = catalog['answers']
        self.assertEqual(len(rows), len(structured['mainEntity']))
        self.assertGreaterEqual(len(rows), 8)
        for row, item in zip(rows, structured['mainEntity']):
            self.assertEqual(item['name'], row['question'])
            self.assertEqual(item['acceptedAnswer']['text'], row['answer'])
            self.assertEqual(item['acceptedAnswer']['citation'], row['source'])
            self.assertIn(row['question'], unescape(visible))
            self.assertIn(row['answer'], unescape(visible))
            self.assertIn('id="' + row['id'] + '"', visible)
            source = urlsplit(row['source'])
            self.assertIn(source.path, discovery.PAGES)
            if source.fragment:
                self.assertIn('id="' + source.fragment + '"', self.request(source.path)[2].decode())

    def test_finite_events_and_source_consistency(self):
        runs = set()
        for row in discovery.records():
            path = '/api/v1/ag-ui/answers/' + row['id']
            status, headers, body = self.request(path)
            self.assertEqual(status, '200 OK')
            self.assertEqual(headers['Content-Type'], 'text/event-stream; charset=utf-8')
            self.assertEqual(int(headers['Content-Length']), len(body))
            self.assertTrue(body.endswith(b'\n\n'))
            start, state, end = [json.loads(x.removeprefix(b'data: ')) for x in body.strip().split(b'\n\n')]
            self.assertEqual([x['type'] for x in (start, state, end)], ['RUN_STARTED','STATE_SNAPSHOT','RUN_FINISHED'])
            self.assertEqual(start['threadId'], 'meshable-' + row['id'])
            self.assertEqual(dict(start, type='RUN_FINISHED'), end)
            self.assertNotIn(start['runId'], runs)
            runs.add(start['runId'])
            self.assertEqual(state['snapshot'], dict(projectVersion=SOURCE_VERSION, answer=row, flashingEnabled=False))
        for key in ('', 'unknown', 'install/other', 'build/'):
            self.assertEqual(self.request('/api/v1/ag-ui/answers/' + key)[0], '404 Not Found')

    def test_read_only(self):
        for path in ('/sitemap.xml','/robots.txt','/llms.txt','/api/v1/answers','/api/v1/ag-ui/answers/build','/answers'):
            self.assertEqual(self.request(path, 'HEAD')[2], b'')
            self.assertEqual(self.request(path, 'POST')[0], '405 Method Not Allowed')
            self.assertNotIn(b'private-example', self.request(path, query='id=private-example')[2])
