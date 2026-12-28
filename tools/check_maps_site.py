"""The big picture on its whole way (v0.1.258): the website gives it out, the
device's own code fetches it over a stream that breaks, and its map page draws
it. Everything here is the shipped code; only TLS and the radio are missing.

    python tools/check_maps_site.py --fetch build/test_idf_wifi --view build/test_continent [--all]
"""
import argparse
import http.client
import socketserver
import subprocess
import sys
import tempfile
import threading
from pathlib import Path
from wsgiref.simple_server import WSGIRequestHandler, WSGIServer, make_server

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'backend'))


class Quiet(WSGIRequestHandler):
    def log_message(self, *args):
        pass


class Many(socketserver.ThreadingMixIn, WSGIServer):
    daemon_threads = True


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--fetch', type=Path, required=True)
    parser.add_argument('--view', type=Path, required=True)
    parser.add_argument('--all', action='store_true', help='every continent, not only the smallest one')
    args = parser.parse_args(argv)
    args.fetch, args.view = args.fetch.resolve(), args.view.resolve()
    from app import create_app
    from app.application import continents
    portal, breaks = create_app(), {'left': 3}

    def site(environ, start_response):
        """Now and then the line breaks in the middle of a map."""
        environ['wsgi.url_scheme'] = 'https'  # as it arrives there; else it is told to come that way
        body = portal(environ, start_response)
        if '/map/' not in environ['PATH_INFO'] or not breaks['left'] or environ.get('REQUEST_METHOD') != 'GET':
            return body
        breaks['left'] -= 1
        return (piece for piece, _ in zip(body, range(3)))
    # A body shorter than its length is what a broken line looks like.
    with make_server('127.0.0.1', 0, site, server_class=Many, handler_class=Quiet) as server:
        threading.Thread(target=server.serve_forever, daemon=True).start()
        there = http.client.HTTPConnection('127.0.0.1', server.server_port)
        there.request('GET', continents.PATH + '/list')
        listed = there.getresponse().read().decode('ascii').splitlines()
        assert listed[0] == 'MESHABLE-MAPS 1' and len(listed) == 1 + len(continents.CONTINENTS), listed
        chosen = continents.CONTINENTS if args.all else [min(continents.CONTINENTS, key=lambda c: c[2])]
        for name, file, size, _ in chosen:
            with tempfile.TemporaryDirectory() as folder:
                got = Path(folder) / 'got.pmtiles'
                breaks['left'] = 3
                run = subprocess.run([args.fetch, '--site', str(server.server_port), name, got], capture_output=True, text=True, timeout=600)
                if run.returncode or got.read_bytes() != (continents.FOLDER / file).read_bytes():
                    print(run.stdout[-2000:], run.stderr[-2000:])
                    raise SystemExit(f'{name} did not arrive')
                view = subprocess.run([args.view, got], capture_output=True, text=True, timeout=300)
                if view.returncode:
                    print(view.stdout[-3000:], view.stderr[-2000:])
                    raise SystemExit(f'{name} is not drawn')
                print(f'{name}: {size} bytes, fetched in spite of three breaks, and drawn')
        server.shutdown()
    return 0


if __name__ == '__main__':
    sys.exit(main())
