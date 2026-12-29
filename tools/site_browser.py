"""The website on this computer and a real Chromium to look at it (v0.1.262).

What every browser check needs first. Nothing leaves this computer; Playwright
and Chromium are not installed by this. CHROMIUM_PATH names another browser.
"""
from contextlib import contextmanager
import os
from pathlib import Path
import runpy
import shutil
import sys
from threading import Thread
from wsgiref.simple_server import WSGIRequestHandler, make_server

ROOT = Path(__file__).resolve().parents[1]


class Quiet(WSGIRequestHandler):
    def log_message(self, *_):
        pass


def application():
    """The site as the host starts it."""
    return runpy.run_path(str(ROOT/'backend/passenger_wsgi.py'))['application']


def backend_on_path():
    """For checks that replace a part of the site before they create it."""
    if str(ROOT/'backend') not in sys.path:
        sys.path.insert(0, str(ROOT/'backend'))


@contextmanager
def visit(site, playwright=None):
    """(browser, address) while the site runs."""
    from playwright.sync_api import sync_playwright
    if playwright is None:
        with sync_playwright() as playwright, visit(site, playwright) as both:
            yield both
        return
    executable = os.environ.get('CHROMIUM_PATH') or shutil.which('chromium') or shutil.which('google-chrome')
    with make_server('127.0.0.1', 0, site, handler_class=Quiet) as server:
        Thread(target=server.serve_forever, daemon=True).start()
        try:
            browser = playwright.chromium.launch(**({'executable_path': executable} if executable else {}))
            try:
                yield browser, f'http://127.0.0.1:{server.server_port}'
            finally:
                browser.close()
        finally:
            server.shutdown()
