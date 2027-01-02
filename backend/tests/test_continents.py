"""The continents this website gives to devices and people (v0.1.258)."""
import io
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest import mock

from app import create_app
from app.application import continents


class ContinentTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.portal = create_app()

    def ask(self, path, method='GET', asked=''):
        got = {}

        def start(status, headers):
            got['status'], got['headers'] = status, dict(headers)
        environ = {'PATH_INFO': path, 'REQUEST_METHOD': method, 'wsgi.input': io.BytesIO(), 'wsgi.url_scheme': 'https',
                   'HTTP_HOST': 'meshable.org'}
        if asked:
            environ['HTTP_RANGE'] = asked
        body = self.portal(environ, start)
        data = b''.join(body)
        if hasattr(body, 'close'):
            body.close()
        return got['status'], got['headers'], data

    def test_every_file_is_there_and_within_what_was_promised(self):
        self.assertEqual({c[0] for c in continents.CONTINENTS},
                         {'North America', 'South America', 'Europe', 'Africa', 'Asia', 'Oceania', 'Antarctica'})
        self.assertEqual(len(continents.available()), 7)
        for name, file, size, digest in continents.CONTINENTS:
            data = (continents.FOLDER / file).read_bytes()
            self.assertEqual(data[:8], b'PMTiles\x03')
            self.assertEqual(data[99], 2, 'pictures the device can show')
            self.assertLess(size, 50 * 1024 * 1024)
            self.assertLess(len(name), 41)

    def test_a_device_gets_the_list_and_any_part(self):
        status, headers, data = self.ask('/maps/world/list')
        self.assertEqual((status, headers['Content-Length']), ('200 OK', str(len(data))))
        lines = data.decode('ascii').splitlines()
        self.assertEqual(lines[0], 'MESHABLE-MAPS 1')
        self.assertLess(len(data), 8000)  # what the device has room for
        number, size, name = lines[7].split(' ', 2)
        self.assertEqual(name, 'Antarctica')
        whole = (continents.FOLDER / 'antarctica.pmtiles').read_bytes()
        path = f'/maps/world/map/{number}/{name}'
        status, headers, data = self.ask(path)
        self.assertEqual((status, data), ('200 OK', whole))
        self.assertEqual(headers['Content-Length'], size)
        self.assertIn('filename="Antarctica.pmtiles"', headers['Content-Disposition'])
        for asked, part in (('bytes=0-', whole), ('bytes=700000-', whole[700000:]), ('bytes=5-9', whole[5:10]),
                            (f'bytes={len(whole) - 1}-', whole[-1:]), ('bytes=5-99999999999', whole[5:])):
            status, headers, data = self.ask(path, asked=asked)
            self.assertEqual((status, data), ('206 Partial Content', part), asked)
            self.assertEqual(headers['Content-Length'], str(len(part)))
            start = int(asked.split('=')[1].split('-')[0])
            self.assertEqual(headers['Content-Range'], f'bytes {start}-{start + len(part) - 1}/{len(whole)}')
        self.assertEqual(self.ask(path, asked=f'bytes={len(whole)}-')[0], '416 Range Not Satisfiable')
        self.assertEqual(self.ask(path, asked='bytes=9-5')[0], '416 Range Not Satisfiable')
        for odd in ('bytes=-5', 'lines=1-2', 'bytes=1-2,4-5', 'bytes=' + '9' * 40 + '-'):
            self.assertEqual(self.ask(path, asked=odd)[2], whole, odd)
        status, headers, data = self.ask(path, 'HEAD')
        self.assertEqual((status, headers['Content-Length'], data), ('200 OK', size, b''))
        self.assertEqual(self.ask(path + '.pmtiles')[2], whole)

    def test_a_zip_puts_it_into_its_folders(self):
        with zipfile.ZipFile(io.BytesIO(self.ask('/maps/world/card/6/Antarctica.zip')[2])) as z:
            self.assertEqual(z.namelist(), ['MESHABLE/MAPS/Antarctica.pmtiles'])
            self.assertIsNone(z.testzip())
            self.assertEqual(z.read(z.namelist()[0]), (continents.FOLDER / 'antarctica.pmtiles').read_bytes())
        status, headers, data = self.ask('/maps/world/card/0/North%20America.zip', 'HEAD')
        self.assertEqual((status, data), ('200 OK', b''))
        self.assertIn('North America for the card.zip', headers['Content-Disposition'])
        self.assertEqual(int(headers['Content-Length']), len(self.ask('/maps/world/card/0/North%20America.zip')[2]))
        self.assertEqual(self.ask('/maps/world/card/6/Europe.zip')[0], '404 Not Found')

    def test_nothing_else_is_given_out(self):
        for path in ('/maps/world/map/6/Europe', '/maps/world/map/7/x', '/maps/world/map/6', '/maps/world/map/6/', '/maps/world/',
                     '/maps/world/map/-1/Antarctica', '/maps/world/map/6/../../app/deployment.py', '/maps/world/map/6/%2e%2e',
                     '/maps/world/antarctica.pmtiles', '/continents/antarctica.pmtiles', '/maps/worldwide'):
            self.assertEqual(self.ask(path)[0], '404 Not Found', path)
        self.assertEqual(self.ask('/maps/world/list', 'POST')[0], '405 Method Not Allowed')

    def test_a_file_that_is_not_what_it_should_be_is_not_offered(self):
        with tempfile.TemporaryDirectory() as folder:
            size = 0
            for name, file, size, digest in continents.CONTINENTS[-2:]:
                (Path(folder) / file).write_bytes((continents.FOLDER / file).read_bytes())
            damaged = Path(folder) / 'antarctica.pmtiles'
            data = bytearray(damaged.read_bytes())
            data[5000] ^= 1
            damaged.write_bytes(data)
            with mock.patch.object(continents, 'FOLDER', Path(folder)), mock.patch.dict(continents._checked, clear=True):
                self.assertEqual([a[1] for a in continents.available()], ['Oceania'])
                self.assertEqual(continents.listing().decode().count('\n'), 2)
                self.assertEqual(self.ask('/maps/world/map/6/Antarctica')[0], '404 Not Found')
                page = self.ask('/maps')[2].decode()
                self.assertIn('Oceania', page)
                self.assertNotIn('data-continent="Antarctica"', page)
            with mock.patch.object(continents, 'FOLDER', Path(folder) / 'nowhere'):
                self.assertEqual(continents.listing(), b'MESHABLE-MAPS 1\n')
                self.assertIn('not on this server yet', self.ask('/maps')[2].decode())

    def test_the_page_offers_them_and_the_card_tool(self):
        page = self.ask('/maps')[2].decode()
        for i, name, size, link in continents.available():
            self.assertIn(f'data-continent="{name}" data-bytes="{size}"', page)
            self.assertEqual(self.ask(link, 'HEAD')[0], '200 OK')
        for part in ('id="card-pick"', '/static/card-maps.js', 'Natural Earth', 'Give it to someone'):
            self.assertIn(part, page)
        self.assertNotIn('<!-- CONTINENTS -->', page)


if __name__ == '__main__':
    unittest.main()
