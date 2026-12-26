"""Every link on every public page leads somewhere: the page answers and the place on it exists."""
import re
import unittest
from html.parser import HTMLParser
from io import BytesIO
from urllib.parse import urljoin, urlsplit
from xml.etree import ElementTree

import source_test_bootstrap  # production entry, once per test interpreter
from app import create_app
from app.interfaces.http import PAGE_ROUTES

# Answered by the site but not pages a visitor reads.
OTHER = ('/admin', '/admin/setup')


class Page(HTMLParser):
    def __init__(self, text):
        super().__init__(convert_charrefs=True)
        self.links, self.ids, self.headings, self.unnamed = [], [], [], []
        self.feed(text)

    def handle_starttag(self, tag, attrs):
        values = dict(attrs)
        if 'id' in values:
            self.ids.append(values['id'])
        if tag in ('h1', 'h2', 'h3', 'h4'):
            self.headings.append(int(tag[1]))
        if tag == 'a' and values.get('href') is not None:
            self.links.append(values['href'])
        if tag == 'img' and 'alt' not in values:
            self.unnamed.append(values.get('src'))
        for name in ('src', 'action'):
            if values.get(name) and tag in ('img', 'script', 'form'):
                self.links.append(values[name])
        if tag == 'link' and values.get('href') and values.get('rel') in ('stylesheet', 'icon'):
            self.links.append(values['href'])


class LinkTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.portal = create_app()
        cls.pages = {}

    def get(self, path, query=''):
        said = []
        env = {'REQUEST_METHOD': 'GET', 'PATH_INFO': path, 'QUERY_STRING': query, 'SERVER_NAME': 'localhost',
               'SERVER_PORT': '80', 'HTTP_HOST': 'localhost', 'wsgi.url_scheme': 'http',
               'wsgi.input': BytesIO(), 'CONTENT_LENGTH': '0', 'REMOTE_ADDR': '127.0.0.1'}
        body = b''.join(self.portal(env, lambda status, headers, exc=None: said.extend([status, dict(headers)])))
        return said[0], said[1], body

    def page(self, path):
        if path not in self.pages:
            status, headers, body = self.get(path)
            self.assertEqual(status, '200 OK', path)
            self.pages[path] = Page(body.decode()) if 'html' in headers['Content-Type'] else None
        return self.pages[path]

    def test_every_link_leads_somewhere(self):
        checked = 0
        for route in sorted(PAGE_ROUTES):
            for link in self.page(route).links:
                target = urlsplit(urljoin('http://localhost' + route, link))
                if target.scheme not in ('http', 'https') or target.netloc != 'localhost':
                    self.assertIn(target.scheme, ('https', 'mailto', 'data'), (route, link))
                    continue
                with self.subTest(page=route, link=link):
                    if target.path in OTHER:
                        continue
                    found = self.page(target.path)
                    if target.fragment and found is not None:
                        self.assertIn(target.fragment, found.ids)
                    checked += 1
        self.assertGreater(checked, 500)

    def test_every_page_can_be_found_and_read(self):
        """One title, no skipped level, no picture without words, no name given twice."""
        for route in sorted(PAGE_ROUTES):
            with self.subTest(page=route):
                page = self.page(route)
                self.assertEqual(page.headings.count(1), 1)
                self.assertEqual(page.unnamed, [])
                self.assertEqual(sorted(page.ids), sorted(set(page.ids)))
                for before, after in zip(page.headings, page.headings[1:]):
                    self.assertLessEqual(after - before, 1, page.headings)

    def test_the_sitemap_names_pages_that_exist(self):
        status, _, body = self.get('/sitemap.xml')
        self.assertEqual(status, '200 OK')
        places = [e.text for e in ElementTree.fromstring(body).iter() if e.tag.endswith('loc')]
        self.assertGreater(len(places), 10)
        for place in places:
            path = urlsplit(place).path or '/'
            self.assertIn(path, PAGE_ROUTES)
        self.assertFalse([p for p in places if re.search(r'/admin', p)])


if __name__ == '__main__':
    unittest.main()
