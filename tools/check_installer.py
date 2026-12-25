"""The website's installer end to end in real Chromium (v0.1.244).

The real /install page, its scripts and the vendored esptool-js run against a
simulated ESP32-S3 (tools/sim_esp32s3.js) and an offer built from synthetic
images, or from real ones with --images DIR (bootloader.bin,
partition-table.bin, meshable_native_probe.bin). After every run the whole
16 MB flash is compared with what it must hold. Needs Playwright and Chromium;
called by tools/check_browser.py, or run alone.
"""
import argparse
import hashlib
import os
import random
import re
import shutil
import sys
import zlib
from pathlib import Path
from threading import Thread
from wsgiref.simple_server import WSGIRequestHandler, make_server

ROOT = Path(__file__).resolve().parents[1]
NAMES = ('bootloader.bin', 'partition-table.bin', 'meshable_native_probe.bin')
OFFSETS = (0, 0x8000, 0x10000)
FLASH = 16 * 1024 * 1024


class Quiet(WSGIRequestHandler):
    def log_message(self, *args):
        pass


def synthetic(seed=244):
    """Three images that look like the real ones to the flasher: magic byte, mixed content."""
    rng = random.Random(seed)
    def body(size):
        out = bytearray()
        while len(out) < size:
            out += rng.randbytes(700) if rng.random() < .6 else bytes([rng.randrange(256)]) * 900
        return bytes(out[:size])
    boot = b'\xe9\x03\x02\x4f' + body(20476)
    table = (b'\xaa\x50\x01\x02' + b'\x00\x90\x00\x00\x00\x60\x00\x00nvs'.ljust(28, b'\0')).ljust(3072, b'\xff')
    return boot, table, b'\xe9\x05\x02\x4f' + body(300_000 - 4 + 1)


def offer(images, version, deck=False):
    path = '/api/v1/experimental/' + ('deck/' if deck else '') + 'ab' * 32 + '/'
    parts = [{'path': path + n, 'offset': o, 'bytes': len(d), 'sha256': hashlib.sha256(d).hexdigest(),
              'md5': hashlib.md5(d, usedforsecurity=False).hexdigest()}
             for n, o, d in zip(NAMES, OFFSETS, images)]
    manifest = {'name': 'test', 'version': version, 'builds': [{'chipFamily': 'ESP32-S3', 'parts': parts}]}
    return {'version': version, 'device': 'test', 'channel': 'experimental',
            'manifest': path + 'manifest.json', 'parts': parts}, manifest, dict(zip(NAMES, images))


def expected(images, before=None):
    flash = bytearray(before or b'\xff' * FLASH)
    for at, d in zip(OFFSETS, images):
        end = -(-(at + len(d)) // 4096) * 4096
        flash[at:end] = d.ljust(end - at, b'\xff')
    return bytes(flash)


class Bench:
    def __init__(self, browser, url, images):
        self.images, self.url, self.problems, self.outside = images, url, [], []
        self.context = browser.new_context(viewport={'width': 1200, 'height': 900})
        self.page = self.context.new_page()
        self.page.on('pageerror', lambda e: self.problems.append(str(e)))
        self.page.on('console', lambda m: self.problems.append(m.text) if m.type == 'error' else None)
        self.page.on('request', lambda r: None if r.url.startswith((url, 'blob:', 'data:')) else self.outside.append(r.url))
        self.page.expose_function('simMd5', lambda b: hashlib.md5(bytes(b), usedforsecurity=False).hexdigest())
        self.page.add_init_script(path=str(ROOT / 'tools/sim_esp32s3.js'))

    def open(self, before=None, query='', **chip):
        self.page.goto(self.url + '/install' + query)
        self.page.wait_for_selector('#experimental-connect', state='attached')
        if before is not None:
            self.load(before)
        self.set(**chip)

    def set(self, **chip):
        self.page.evaluate('c => Object.assign(simChip, c)', chip)

    # Flash images cross to the page compressed: 16 MB of JSON would be slow.
    def load(self, flash):
        self.page.evaluate('''async z => {
          const s = new Blob([Uint8Array.from(atob(z), c => c.charCodeAt(0))]).stream().pipeThrough(new DecompressionStream('deflate'));
          simChip.flash.set(new Uint8Array(await new Response(s).arrayBuffer())); }''', b64(zlib.compress(flash, 1)))

    def flash(self):
        z = self.page.evaluate('''async () => {
          const s = new Blob([simChip.flash]).stream().pipeThrough(new CompressionStream('deflate'));
          const b = new Uint8Array(await new Response(s).arrayBuffer());
          let t = ''; for (let i = 0; i < b.length; i += 32768) t += String.fromCharCode(...b.subarray(i, i + 32768));
          return btoa(t); }''')
        import base64
        return zlib.decompress(base64.b64decode(z))

    def chip(self, name):
        return self.page.evaluate('n => simChip[n]', name)

    def log(self):
        return self.page.locator('#flash-log').inner_text()

    def ready(self, keep=True):
        keep_box = self.page.locator('#keep-data')
        if keep_box.is_checked() != keep:
            keep_box.set_checked(keep)
        for box in self.page.locator('[data-install-check]').all():
            box.check()
        self.page.locator('#experimental-connect button').wait_for(state='visible', timeout=20000)

    def install(self, keep=True):
        self.ready(keep)
        self.page.locator('#experimental-connect button').click()
        # Polled from outside: the page's policy forbids the string evaluation
        # that wait_for_function needs.
        for _ in range(900):
            if self.page.evaluate('!flashConsole.busy && !document.querySelector("[data-install-check]:checked")'):
                return
            # Installed: the page follows the boot log until someone stops it.
            if 'Meshable display ready' in self.log():
                stop = self.page.locator('#monitor-usb')
                if stop.is_enabled() and stop.inner_text() == 'Stop monitor':
                    stop.click()
            self.page.wait_for_timeout(100)
        raise AssertionError('the installer did not finish: ' + self.status() + '\n' + self.log())

    def wait(self, text, times=1, timeout=15):
        for _ in range(timeout * 10):
            if self.log().count(text) >= times:
                return
            self.page.wait_for_timeout(100)
        raise AssertionError(f'never saw {text!r}:\n' + self.log())

    def status(self):
        return self.page.locator('#experimental-status').inner_text()

    def done(self):
        assert not self.problems, self.problems
        assert not self.outside, self.outside  # the installer loads nothing from other sites
        self.context.close()


def b64(d):
    import base64
    return base64.b64encode(d).decode()


def same(got, want, what):
    if got != want:
        at = next(i for i in range(len(want)) if got[i] != want[i])
        raise AssertionError(f'{what}: flash differs from 0x{at:x}')


def scenarios(browser, url, images, version):
    """Yields the name of each scenario after it passed."""
    used = bytearray(b'\xff' * FLASH)                      # a device in use:
    used[0x8000:0x8000 + len(images[1])] = images[1]       # same layout,
    used[0x9000:0xF000] = random.Random(1).randbytes(0x6000)  # contacts, keys and settings,
    used[0x10000:0x60000] = random.Random(2).randbytes(0x50000)  # an older app
    used = bytes(used)
    other = used[:0x8000] + b'\xaa\x50' + bytes(3070) + used[0x8C00:]  # other firmware's layout

    b = Bench(browser, url, images)
    b.open(before=used)
    b.install()
    same(b.flash(), expected(images, used), 'update')
    assert b.chip('erases') == 0 and 'keep contacts' in b.chip('confirms')[0]
    assert b.chip('mode') == 'app' and b.chip('resets')[-1] == 'usb:app', b.chip('resets')
    assert b.status().startswith('Installed and verified'), b.status()
    log = b.log()
    assert 'Same layout' in log and log.count('chip checksum matched') == 3 and 'Meshable display ready' in log
    assert not re.search(r'(?:[0-9a-f]{2}:){5}[0-9a-f]{2}', log), 'a MAC address is in the log'
    assert b.page.locator('#install-outcome').is_visible()
    assert f'firmware={version}' in b.page.locator('#report-started').get_attribute('href')
    b.done()
    yield 'update keeps contacts and settings, restarts the device'

    b = Bench(browser, url, images)
    b.open(before=other)
    b.install()
    same(b.flash(), expected(images), 'other layout')
    assert b.chip('erases') == 1 and 'Erase the entire flash' in b.chip('confirms')[0]
    b.done()
    yield 'another layout is erased only after the question says so'

    b = Bench(browser, url, images)
    b.open(before=used)
    b.install(keep=False)
    same(b.flash(), expected(images), 'fresh')
    assert b.chip('erases') == 1 and b.chip('mode') == 'app'
    b.done()
    yield 'fresh install'

    b = Bench(browser, url, images)
    b.open(before=used)
    b.page.evaluate('simChip.powerOn(true); simChip.bootButton = false')  # BOOT held at power-on, then released
    b.install()
    same(b.flash(), expected(images, used), 'manual download mode')
    assert b.chip('mode') == 'app' and b.chip('resets')[-1] == 'watchdog:app', b.chip('resets')
    b.done()
    yield 'a device put into download mode by hand also restarts'

    for name, chip, words in (
            ('refused at the question', {'refuse': True}, 'No erase started'),
            ('no port chosen', {'noPort': True}, 'USB selection cancelled'),
            ('port in use elsewhere', {'openFails': True}, 'No erase started'),
            ('another chip', {'chipId': 5}, 'No erase started')):
        for keep in (True, False):
            b = Bench(browser, url, images)
            b.open(before=used, **chip)
            b.install(keep)
            same(b.flash(), used, name)
            assert words in b.status(), (name, b.status())
            assert not b.page.locator('#install-outcome').is_visible()
            b.done()
        yield name + ': flash untouched'

    b = Bench(browser, url, images)
    b.open(before=used, pullAfter=5)
    b.install()
    assert 'Stopped during write' in b.status(), b.status()
    kept = b.flash()
    assert kept[0x9000:0xF000] == used[0x9000:0xF000]
    b.page.evaluate('simChip.replug(true); simChip.bootButton = false')
    b.install()
    same(b.flash(), expected(images, kept), 'retry')
    assert b.status().startswith('Installed and verified') and b.chip('mode') == 'app'
    b.done()
    yield 'cable pulled while writing: told so, saved data intact, retry works'

    b = Bench(browser, url, images)
    b.open(before=used, flipAt=0x10000 + 77777)
    b.install()
    assert 'Readback mismatch for Meshable OS' in b.log() and 'Installed' not in b.status(), b.status()
    assert b.chip('running') == 0
    b.done()
    yield 'one wrong bit in flash is caught before the device restarts'

    b = Bench(browser, url, images)
    b.page.route('**/meshable_native_probe.bin', lambda r: r.fulfill(body=images[2][:-1] + b'\0'))
    b.open(before=used)
    for box in b.page.locator('[data-install-check]').all():
        box.check()
    b.page.locator('#retry-installer').wait_for(state='visible', timeout=20000)
    assert 'Download mismatch' in b.status() and not b.page.locator('#experimental-connect button').count()
    b.page.unroute('**/meshable_native_probe.bin')
    b.page.locator('#retry-installer').click()
    b.page.locator('#experimental-connect button').wait_for(state='visible', timeout=20000)
    b.done()
    yield 'a damaged download never reaches USB; retry works'

    b = Bench(browser, url, images)
    b.open(before=used, query='?device=deck&ready=1')
    b.install()
    same(b.flash(), expected(images, used), 'T-Deck')
    assert 'T-Deck' in b.chip('confirms')[0]
    b.done()
    yield 'T-Deck Plus page'


    # v0.1.245: a device that keeps restarting after the install (the owner's
    # Pager on a nearly empty battery) is followed, and the page says why.
    b = Bench(browser, url, images)
    b.open(before=used, bootLog=boot_log('power on or RST button'))
    b.ready()
    b.page.locator('#experimental-connect button').click()
    b.wait('Start reason: power on')
    phase = b.page.locator('#flash-phase')
    assert 'display ready' in phase.inner_text() and 'HELP' not in b.log()
    for n in (1, 2, 3):
        b.page.evaluate('log => simChip.restart(log)', boot_log(
            f'the supply voltage dropped too low (brownout), while the LoRa radio started, 5 s after start, {n} in a row'))
        b.wait(f'{n} in a row')
    b.wait('Meshable display ready', 4)
    log = b.log()
    assert log.count('restarted, lost power or was unplugged') == 3 and log.count('charge the battery') == 1, log
    assert 'Running again after a restart' in phase.inner_text(), phase.inner_text()
    b.page.locator('#monitor-usb').click()
    b.wait('Monitor stopped.')
    assert b.status().startswith('Installed and verified'), b.status()
    same(b.flash(), expected(images, used), 'restarting device')
    b.done()
    yield 'a device that keeps restarting: followed, reason shown, advice given once'

    # Monitor USB alone follows a restart too, and a pulled cable ends it.
    b = Bench(browser, url, images)
    b.open(before=used, bootLog=boot_log('power on or RST button'))
    b.page.evaluate('simChip.powerOn(false)')
    b.page.locator('#monitor-usb').click()
    b.wait('Listening at 115200 baud')
    b.page.evaluate('log => simChip.restart(log)', boot_log('power on or RST button'))
    b.wait('Meshable display ready')
    assert 'charge the battery' not in b.log()  # pressing RST is not a problem
    b.page.evaluate('simChip.unplug()')
    b.wait('USB did not reconnect by itself', timeout=25)
    assert b.page.locator('#monitor-usb').inner_text() == 'Monitor USB' and b.chip('erases') == 0
    b.done()
    yield 'Monitor USB follows a restart and ends when the cable is pulled'


def boot_log(reason):
    return ['ESP-ROM:esp32s3-20210327', f'I (300) meshable: Start reason: {reason}', 'Meshable display ready: Pager']


def run(playwright, images=None):
    sys.path.insert(0, str(ROOT / 'backend'))
    from unittest.mock import patch
    import app
    from app.interfaces import http
    images = images or synthetic()
    offers = {deck: offer(images, http.SOURCE_VERSION, deck) for deck in (False, True)}
    executable = os.environ.get('CHROMIUM_PATH') or shutil.which('chromium') or shutil.which('google-chrome')
    count = 0
    with patch.object(http.Portal, 'experimental_release', lambda self, deck=False: offers[deck]):
        with make_server('127.0.0.1', 0, app.create_app(), handler_class=Quiet) as server:
            Thread(target=server.serve_forever, daemon=True).start()
            browser = playwright.chromium.launch(**({'executable_path': executable} if executable else {}))
            try:
                for name in scenarios(browser, f'http://127.0.0.1:{server.server_port}', images, http.SOURCE_VERSION):
                    print('installer: ' + name, flush=True)
                    count += 1
            finally:
                browser.close()
                server.shutdown()
    return count


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--images', type=Path, help='folder with the three real images')
    args = parser.parse_args()
    from playwright.sync_api import sync_playwright
    chosen = tuple((args.images / n).read_bytes() for n in NAMES) if args.images else None
    with sync_playwright() as p:
        print(f'{run(p, chosen)} installer scenarios passed.')
