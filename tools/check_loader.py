"""The website's installer against Espressif's real loader (v0.1.261).

tools/check_installer.py plays the chip itself, and what it does not know, it
cannot find: v0.1.260 passed there and stopped on the owner's Pager. Here the
real /install page and the vendored esptool-js talk to the ESP32-S3 of
Espressif's emulator in download mode: its real ROM, and the loader program
esptool-js uploads, over a WebSocket in place of USB. Then the whole 16 MB of
flash are compared.

    python tools/check_loader.py [--qemu QEMU] [--images DIR]

--images: a folder with the three real Pager images (bootloader.bin,
partition-table.bin, meshable_native_probe.bin); without it, made-up ones.
Not a test of USB itself, of its timing or of a device.
"""
import argparse
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import check_installer as site
from emulator import find_qemu
from site_browser import backend_on_path, visit

# A Web Serial port that leads to the emulator. One question is answered here:
# esptool-js 0.7.1 asks every chip for the revision of an ESP32 at addresses an
# ESP32-S3 does not have. A device answers 0, the emulator ends.
PORT = '''(() => {
  const url = 'ws://127.0.0.1:%d';
  class Port {
    getInfo() { return {usbVendorId: 0x303a, usbProductId: 0x1001}; }
    async open() {
      const link = this.link = new WebSocket(url, ['binary']);
      link.binaryType = 'arraybuffer';
      await new Promise((yes, no) => { link.onopen = yes; link.onerror = () => no(new DOMException('no emulator', 'NetworkError')); });
      let out;
      this.readable = new ReadableStream({start(c) { out = c; link.onmessage = e => { try { c.enqueue(new Uint8Array(e.data)); } catch {} }; }});
      this.writable = new WritableStream({write(d) {
        if (d.length === 14 && d[2] === 0x0a && d[12] === 0x3f && d[11] >= 0xf4) return out.enqueue(Uint8Array.of(0xc0,1,0x0a,4,0,0,0,0,0,0,0,0,0,0xc0));
        link.send(d);
      }});
    }
    async close() { this.link?.close(); this.readable = this.writable = null; }
    async setSignals() {}
  }
  const port = new Port();
  Object.defineProperty(navigator, 'serial', {value: Object.assign(new EventTarget(),
    {requestPort: async () => port, getPorts: async () => [port]})});
})();'''


class Chip:
    """The emulated ESP32-S3, waiting in download mode, with `flash` in it."""

    def __init__(self, qemu, folder, flash):
        self.file, fuses = Path(folder, 'flash.bin'), Path(folder, 'fuses.bin')
        self.file.write_bytes(flash)
        fuses.write_bytes(bytes(1024))  # as in a Pager: no locks, no memory built in
        with socket.socket() as s:
            s.bind(('127.0.0.1', 0))
            self.port = s.getsockname()[1]
        self.process = subprocess.Popen(
            [str(qemu), '-nographic', '-machine', 'esp32s3', '-m', '8M', '-monitor', 'none',
             '-drive', f'file={self.file},if=mtd,format=raw',
             '-drive', f'file={fuses},if=none,format=raw,id=efuse',
             '-global', 'driver=nvram.esp32s3.efuse,property=drive,value=efuse',
             '-global', 'driver=esp32s3.gpio,property=strap_mode,value=0x07',
             '-chardev', f'socket,id=usb,host=127.0.0.1,port={self.port},server=on,wait=off,websocket=on',
             '-serial', 'chardev:usb'], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    def end(self):
        self.process.terminate()
        self.process.wait(20)
        return self.file.read_bytes()


def install(browser, url, chip, keep):
    """Goes through the page as its user does; (card, log, status)."""
    context = browser.new_context(viewport={'width': 1200, 'height': 900}, bypass_csp=True)
    page, problems = context.new_page(), []
    page.on('pageerror', lambda e: problems.append(str(e)))
    page.add_init_script(PORT % chip.port)
    page.goto(url + '/install')
    page.locator('#keep-data').set_checked(keep)
    for box in page.locator('[data-install-check]').all():
        box.check()
    page.locator('#experimental-connect button').click(timeout=20000)
    status, go, end = page.locator('#experimental-status'), page.locator('#review-go'), time.monotonic() + 300
    card, said = '', ''
    while time.monotonic() < end:
        if go.is_visible():
            card = page.locator('#device-review').inner_text() + '\n' + go.inner_text()
            go.click()
        said = status.inner_text()
        if said.startswith('Installed and verified') or 'Nothing was changed' in said or 'Stopped during' in said:
            break
        page.wait_for_timeout(200)
    log = page.locator('#flash-log').inner_text()
    context.close()
    assert not problems, problems
    return card, log, said


def scenarios(browser, url, qemu, images):
    old = site.program('meshable_native_probe', '0.1.200-pager', 0x50000, 2)
    boot = b'\xe9\x03\x02\x4f' + site.body(site.random.Random(9), 19000)
    one = site.in_use(images, old, site.FORMER[1], boot)
    two = site.in_use(images, old)
    for name, before, keep, want in (
            ('an update from one place of 3 MB for the program', one, True, site.updated(images, one)),
            ('an update from two places', two, True, site.updated(images, two)),
            ('a fresh installation', two, False, site.expected(images))):
        with tempfile.TemporaryDirectory() as folder:
            chip = Chip(qemu, folder, before)
            try:
                card, log, said = install(browser, url, chip, keep)
            finally:
                flash = chip.end()
        assert said.startswith('Installed and verified'), (name, said, log)
        assert 'Asking once more' not in log, (name, log)
        assert 'Meshable 0.1.200' in card and (site.KEEP if keep else site.ERASE) in card, (name, card)
        site.same(flash, want, name)
        yield name


def run(playwright, qemu, images=None):
    backend_on_path()
    import app
    from app.interfaces import http
    images = images or site.synthetic(http.SOURCE_VERSION, 'pager')
    release = site.offer(images, http.SOURCE_VERSION)
    count = 0
    with patch.object(http.Portal, 'experimental_release', lambda self, deck=False: release):
        with visit(app.create_app(), playwright) as (browser, url):
            for name in scenarios(browser, url, qemu, images):
                print('real loader: ' + name, flush=True)
                count += 1
    return count


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--qemu', type=Path, help='qemu-system-xtensa (else PATH or IDF_TOOLS_PATH)')
    parser.add_argument('--images', type=Path, help='folder with the three real Pager images')
    args = parser.parse_args()
    qemu = find_qemu(args.qemu)
    if not qemu or not qemu.is_file():
        parser.error('qemu-system-xtensa not found; install it with idf_tools.py install qemu-xtensa')
    from playwright.sync_api import sync_playwright
    chosen = args.images and tuple((args.images / n).read_bytes() for n in site.NAMES)
    with sync_playwright() as p:
        print(f'{run(p, qemu, chosen)} installations with the real loader passed.')
