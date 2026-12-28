"""The website's installer end to end in real Chromium (v0.1.244).

The real /install page, its scripts and the vendored esptool-js run against a
simulated ESP32-S3 (tools/sim_esp32s3.js) and an offer built from synthetic
images, or from real ones with --images DIR for the Pager and --deck-images
DIR for the T-Deck Plus (bootloader.bin, partition-table.bin,
meshable_native_probe.bin). After every run the whole 16 MB flash is compared
with what it must hold. An update is also stopped at many points, and each
time ESP-IDF's rules say which version the device would start; with --keep DIR
only updates run and those flash images are left there for tools/emulator.py
--starts DIR, which starts them with the real bootloader. Needs Playwright and
Chromium; called by tools/check_browser.py, or run alone.
"""
import argparse
import datetime
import gzip
import hashlib
import os
import random
import re
import shutil
import struct
import sys
import time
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


def body(rng, size):
    out = bytearray()
    while len(out) < size:
        out += rng.randbytes(700) if rng.random() < .6 else bytes([rng.randrange(256)]) * 900
    return bytes(out[:size])


def program(name, version, size=300_001, seed=244):
    """An image that names itself the way ESP-IDF does, in its first 288 bytes."""
    head = b'\xe9\x05\x02\x4f'.ljust(24, b'\0') + bytes(8)
    says = struct.pack('<II8x32s32s16s16s32s', 0xabcd5432, 0, version.encode(), name.encode(), b'', b'', b'v5.5.6')
    return head + says.ljust(256, b'\0') + body(random.Random(seed), size - 288)


def layout(*rows):
    """A partition table: (type, kind, offset, size, name) rows and their checksum."""
    entries = b''.join(struct.pack('<HBBII16sI', 0x50aa, t, k, o, n, name.encode(), 0) for t, k, o, n, name in rows)
    return (entries + b'\xeb\xeb' + b'\xff' * 14 + hashlib.md5(entries, usedforsecurity=False).digest()).ljust(3072, b'\xff')


# firmware/native-idf/partitions.txt, and the layouts before: one place for the
# program, of 1 MB up to v0.1.255 and of 3 MB in v0.1.256.
SAVED, RADIO = (1, 2, 0x9000, 0x6000, 'nvs'), (1, 1, 0xf000, 0x1000, 'phy_init')
PLACES, RECORD = (0x10000, 0x310000), 0x610000
CURRENT = layout(SAVED, RADIO, (0, 0x10, PLACES[0], 0x300000, 'ota_0'), (0, 0x11, PLACES[1], 0x300000, 'ota_1'),
                 (1, 0, RECORD, 0x2000, 'otadata'))
FORMER = [layout(SAVED, RADIO, (0, 0, 0x10000, size, 'factory')) for size in (0x100000, 0x300000)]
NEW, TRYING, GOOD, INVALID, CALLED_OFF = range(5)


def row(count, state):
    """One row of ESP-IDF's record of which program starts."""
    number = struct.pack('<I', count)
    return number + b'\xff' * 20 + struct.pack('<II', state, zlib.crc32(number, 0xffffffff))


def rows(flash):
    """[(count, state) or None] as the bootloader reads them."""
    found = []
    for at in (RECORD, RECORD + 0x1000):
        count, state, check = struct.unpack_from('<I20xII', flash, at)
        good = count not in (0, 0xffffffff) and check == zlib.crc32(flash[at:at + 4], 0xffffffff)
        found.append((count, state) if good else None)
    return found


def starts(flash, programs, boots):
    """What ESP-IDF's bootloader would start: a key of `programs`, or ''."""
    if not any(flash.startswith(b) for b in boots):
        return ''
    table = flash[0x8000:0x8C00]
    end = table.find(b'\xeb\xeb')
    if end < 0 or hashlib.md5(table[:end], usedforsecurity=False).digest() != table[end + 16:end + 32]:
        return ''
    # One place: that one. Two: the highest number that was not called off, and
    # the other one when it is not a complete program.
    order = [0x10000]
    if table[2 * 32 + 3] == 0x10:
        # A program that was started once and did not say that it runs well.
        known = [r for r in rows(flash) if r and r[1] not in (TRYING, INVALID, CALLED_OFF)]
        first = (max(known)[0] - 1) % 2 if known else 0
        order = [PLACES[first], PLACES[1 - first]]
    for at in order:
        for name, data in programs.items():
            if flash.startswith(data, at):
                return name
    return ''


def synthetic(version, board):
    """Three images that look like the real ones to the installer."""
    boot = b'\xe9\x03\x02\x4f' + body(random.Random(1), 20476)
    return boot, CURRENT, program('meshable_native_probe', f'{version}-{board}')


def offer(images, version, deck=False):
    path = '/api/v1/experimental/' + ('deck/' if deck else '') + 'ab' * 32 + '/'
    parts = [{'path': path + n, 'offset': o, 'bytes': len(d), 'sha256': hashlib.sha256(d).hexdigest(),
              'md5': hashlib.md5(d, usedforsecurity=False).hexdigest()}
             for n, o, d in zip(NAMES, OFFSETS, images)]
    manifest = {'name': 'test', 'version': version, 'builds': [{'chipFamily': 'ESP32-S3', 'parts': parts}]}
    return {'version': version, 'device': 'test', 'channel': 'experimental',
            'manifest': path + 'manifest.json', 'parts': parts}, manifest, dict(zip(NAMES, images))


def written(flash, *files):
    flash = bytearray(flash)
    for at, d in files:
        end = -(-(at + len(d)) // 4096) * 4096
        flash[at:end] = d.ljust(end - at, b'\xff')
    return bytes(flash)


def expected(images):
    """After an installation that erases everything."""
    return written(b'\xff' * FLASH, *zip(OFFSETS, images))


def updated(images, before):
    """After an update of a device that holds `before`: the new program beside
    the one that runs, and a row that has the bootloader try it."""
    known = rows(before)
    proven = [i for i, r in enumerate(known) if r and r[1] == GOOD]
    if proven:
        mine = max(proven, key=lambda i: known[i])
        runs, sector = (known[mine][0] - 1) % 2, 1 - mine
    else:
        runs, sector = 0, max((0, 1), key=lambda i: (known[i] or (0,))[0])
    count = max((r[0] for r in known if r), default=0) + 1
    count += (count - 1) % 2 == runs
    return written(before, (PLACES[1 - runs], images[2]), (0, images[0]), (RECORD + sector * 0x1000, row(count, NEW)),
                   (0x8000, images[1]))


class Bench:
    def __init__(self, browser, url, **settings):
        self.url, self.problems, self.outside, self.card = url, [], [], ''
        self.context = browser.new_context(viewport={'width': 1200, 'height': 900}, **settings)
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

    def connect(self, keep=True):
        """Up to the installer's findings: the card, its button, and an untouched flash."""
        self.ready(keep)
        before = self.chip('erases'), self.chip('writes')
        self.page.locator('#experimental-connect button').click()
        self.card, go = '', self.page.locator('#review-go')
        for _ in range(300):
            busy = self.page.evaluate('flashConsole.busy')
            if go.is_visible() or not busy:
                break
            self.page.wait_for_timeout(100)
        assert before == (self.chip('erases'), self.chip('writes')), 'written before the decision'
        card = self.page.locator('#device-review')
        self.card = card.inner_text() if card.is_visible() else ''
        return go.inner_text() if go.is_visible() else ''

    def install(self, keep=True, go=True):
        button = self.connect(keep)
        if button:
            self.page.locator('#review-go' if go else '#review-cancel').click()
        # Polled from outside: the page's policy forbids the string evaluation
        # that wait_for_function needs.
        for _ in range(900):
            if self.page.evaluate('!flashConsole.busy && !document.querySelector("[data-install-check]:checked")'):
                return button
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


def leave(folder, number, starts, flash):
    """For tools/emulator.py --starts: 16 MB, most of it empty."""
    Path(folder, f'{number:03}-{starts}.bin.gz').write_bytes(gzip.compress(flash, 1))


def same(got, want, what):
    if got != want:
        at = next(i for i in range(len(want)) if got[i] != want[i])
        raise AssertionError(f'{what}: flash differs from 0x{at:x}')


KEEP, ERASE = 'Update and keep my data', 'Erase everything and install'


def in_use(images, app, table=None, boot=None):
    """The flash of a device in use: a layout, saved data and a program that was
    installed first, so that the bootloader wrote the first row itself."""
    used = bytearray(b'\xff' * FLASH)
    boot, table = boot or images[0], table or images[1]
    used[:len(boot)] = boot
    used[0x8000:0x8000 + len(table)] = table
    used[0x9000:0xF000] = random.Random(1).randbytes(0x6000)  # contacts, keys and settings
    used[0x10000:0x10000 + len(app)] = app
    if table == images[1]:
        used[RECORD:RECORD + 32] = row(1, GOOD)
    return bytes(used)


def scenarios(browser, url, sets, version, keep=None, former=None):
    """Yields the name of each scenario after it passed."""
    images, deck = sets['pager'], sets['deck']
    # A program from before v0.1.249 does not say its version.
    first = sets.get('old') or program('meshable_native_probe', '1', 0x50000, 2)
    second = program('meshable_native_probe', version.rsplit('.', 1)[0] + '.201-pager', 0x60000, 3)
    used = in_use(images, first)
    other = used[:0x8000] + layout((1, 2, 0x9000, 0x5000, 'nvs'), (1, 0, 0xe000, 0x2000, 'otadata'),
                                   (0, 0x10, 0x10000, 0x640000, 'app0')) + used[0x8C00:]

    def bench(**settings):
        return Bench(browser, url, **settings)

    b = bench()
    b.open(before=used)
    assert b.install() == KEEP
    same(b.flash(), updated(images, used), 'update')
    assert b.chip('erases') == 0 and [w[0] for w in b.chip('writes')] == [PLACES[1], RECORD + 0x1000], b.chip('writes')
    for words in ('Right for the T-LoRa Pager', '16 MB', 'Stay on the device', 'The device goes back to Meshable'):
        assert words in b.card, (words, b.card)
    if 'old' not in sets:
        assert 'Meshable before v0.1.249' in b.card, b.card
    assert b.chip('mode') == 'app' and b.chip('resets')[-1] == 'usb:app', b.chip('resets')
    # Started once and not again: a second reset would use up one of its starts.
    assert b.chip('running') == 1, b.chip('resets')
    assert b.status().startswith('Installed and verified; contacts and settings are unchanged'), b.status()
    assert 'half a minute' in b.status(), b.status()
    log = b.log()
    assert log.count('chip checksum matched') == 3 and 'Contacts and settings · unchanged' in log and 'Meshable display ready' in log
    assert not re.search(r'(?:[0-9a-f]{2}:){5}[0-9a-f]{2}', log), 'a MAC address is in the log'
    assert b.page.locator('#install-outcome').is_visible()
    assert f'firmware={version}' in b.page.locator('#report-started').get_attribute('href')
    b.done()
    yield 'update keeps contacts and settings, proves it, restarts the device'

    b = bench()
    b.open(before=other)
    assert b.install() == ERASE
    same(b.flash(), expected(images), 'other layout')
    assert b.chip('erases') == 1 and 'the memory is divided differently' in b.card, b.card
    b.done()
    yield 'another layout is erased only after the button says so'

    # The device goes on: the update after this one takes the first place again,
    # and one that was called off or never tried is written over, never the
    # program that runs.
    for name, record, target in (
            ('the second place runs', (row(1, GOOD), row(2, GOOD)), PLACES[0]),
            ('the first one again', (row(3, GOOD), row(2, GOOD)), PLACES[1]),
            ('the last update was called off', (row(1, GOOD), row(2, CALLED_OFF)), PLACES[1]),
            ('it was never started', (row(1, GOOD), row(2, NEW)), PLACES[1]),
            ('it is on trial', (row(1, GOOD), row(2, TRYING)), PLACES[1]),
            ('called off in the first place', (row(3, CALLED_OFF), row(2, GOOD)), PLACES[0]),
            ('no record at all', (b'\xff' * 32, b'\xff' * 32), PLACES[1])):
        before = written(used, (PLACES[1], second), (RECORD, record[0]), (RECORD + 0x1000, record[1]))
        b = bench()
        b.open(before=before)
        assert b.install() == KEEP
        same(b.flash(), updated(images, before), name)
        assert b.chip('writes')[0][0] == target, (name, b.chip('writes'))
        runs = first if target == PLACES[1] else second
        assert b.flash()[PLACES[target == PLACES[0]]:].startswith(runs), name
        assert ('0.1.201' in b.card) == (runs == second), (name, b.card)
        b.done()
    yield 'an update goes into the place that is not in use, after seven different histories'

    # Wherever the cable is pulled: the device starts the old version, or the
    # new one once it is complete, and the page says so. Only the moments in
    # which another bootloader or a new layout is written leave it without a
    # start; the next try finds contacts and settings in every case.
    count = 0
    boot = former or b'\xe9\x03\x02\x4f' + body(random.Random(9), 19000)
    for name, before in (
            ('update', used), ('update with another bootloader', in_use(images, first, boot=boot)),
            ('from one place of 1 MB', in_use(images, first, FORMER[0], boot)),
            ('from one place of 3 MB', in_use(images, first, FORMER[1], boot))):
        step = before[0x8000:0x8C00] != images[1]
        want = updated(images, before)
        writes = [PLACES[1], *([0] if before.startswith(boot) else []), RECORD + (0 if step else 0x1000), *([0x8000] if step else [])]
        b = bench()
        b.open(before=before, pullAfter=1000)
        assert b.install() == KEEP and ('second place for the program' in b.card) == step, b.card
        same(b.flash(), want, name)
        assert b.chip('erases') == 0 and [w[0] for w in b.chip('writes')] == writes, b.chip('writes')
        assert b.status().startswith('Installed and verified; contacts and settings are unchanged'), b.status()
        blocks = 1000 - b.chip('pullAfter')
        b.done()
        programs, boots, seen = {'old': first, 'new': images[2]}, (boot, images[0]), []
        assert (starts(before, programs, boots), starts(want, programs, boots)) == ('old', 'new'), name
        # The first block, the middle of the program and each of the last ones:
        # everything after the program is one block or two. The layout of
        # v0.1.256 only differs at its end.
        some = {0, blocks // 2, *range(blocks - len(writes), blocks)}
        if before[0x8000:0x8C00] == FORMER[1]:
            some = {0, blocks // 2, blocks - 1}
        if keep:
            some = {*range(0, blocks, 8), *range(blocks - 8, blocks)}
        for after in sorted(some):
            b = bench()
            b.open(before=before, pullAfter=after)
            b.install()
            torn, said = b.flash(), b.status()
            will = starts(torn, programs, boots)
            seen.append(will)
            assert 'Stopped during write' in said, (name, after, said)
            assert ('still has Meshable' in said) == (will != ''), (name, after, will, said)
            assert ('cannot start until' in said) == (will == ''), (name, after, will, said)
            assert torn[0x9000:0xF000] == used[0x9000:0xF000] and torn[0x10000:].startswith(first), (name, after)
            if keep:
                count += 1
                leave(keep, count, will or 'nothing', torn)
                b.done()
                continue
            b.page.evaluate('simChip.replug(true); simChip.bootButton = false')
            assert b.install() == KEEP and 'Stay on the device' in b.card, (name, after, b.card)
            same(b.flash(), updated(images, torn), f'{name}: retry after {after} blocks')
            assert b.status().startswith('Installed and verified; contacts and settings are unchanged'), b.status()
            b.done()
        # Never while the program is written, by far the longest part.
        assert ('' in seen) == (len(writes) > 2) and seen[:2] == ['old'] * 2, (name, seen)
        if keep:
            count += 1
            leave(keep, count, 'new', want)
    yield 'a cable pulled at any point of four kinds of update: the old or the new version starts, as the page says'
    if keep:
        return  # the rest has nothing to leave

    b = bench()
    b.open(before=used)
    assert b.install(keep=False) == ERASE and 'Erased, as you chose' in b.card
    same(b.flash(), expected(images), 'fresh')
    assert b.chip('erases') == 1 and b.chip('mode') == 'app' and len(b.chip('writes')) == 3
    b.done()
    yield 'fresh install'

    b = bench()
    b.open(before=used)
    b.page.evaluate('simChip.powerOn(true); simChip.bootButton = false')  # BOOT held at power-on, then released
    b.install()
    same(b.flash(), updated(images, used), 'manual download mode')
    assert b.chip('mode') == 'app' and b.chip('resets')[-1] == 'watchdog:app', b.chip('resets')
    b.done()
    yield 'a device put into download mode by hand also restarts'

    # What is on the device now (v0.1.249) decides what the page offers.
    ours, major = 'meshable_native_probe', version.rsplit('.', 1)[0]
    for name, app, button, words in (
            ('the version before', program(ours, major + '.200-pager'), KEEP, f'Meshable {major}.200'),
            ('a newer version', program(ours, major + '.999-pager'), KEEP, 'going back to an older version'),
            ('the other board\'s firmware', program(ours, version + '-deck'), KEEP, 'for the T-Deck Plus'),
            ('an interrupted installation', b'\xff' * 0x50000, KEEP, 'as after an interrupted installation'),
            ('another program', program('weather_station', '2.1'), ERASE, 'Another program (weather_station)')):
        b = bench()
        before = in_use(images, app)
        b.open(before=before)
        assert b.install() == button and words in b.card, (name, b.card)
        same(b.flash(), updated(images, before) if button == KEEP else expected(images), name)
        b.done()
    yield 'installed now: older, newer, wrong board, interrupted and another program'

    # Chips that must not be written to, and the wrong device: before the
    # decision nothing is written, whatever the box says.
    for name, chip, words in (
            ('development encryption', {'cryptCount': 1}, 'flash encryption'),
            ('release encryption', {'cryptCount': 7}, 'flash encryption'),
            ('secure boot', {'flags': 1}, 'secure boot'),
            ('restricted downloads', {'flags': 4}, 'restricted downloads'),
            ('too little flash', {'flashId': 0x1740ef}, 'needs 16 MB'),
            ('flash without an answer', {'flashId': 0}, 'No answer'),
            ('a T-Deck Plus on the Pager page', {'psram': 1}, 'Looks like a T-Deck Plus')):
        for keep in (True, False):
            b = bench()
            b.open(before=used, **chip)
            assert b.install(keep) == '' and words in b.card, (name, b.card)
            same(b.flash(), used, name)
            assert 'Nothing was changed' in b.status() and b.chip('erases') == 0, (name, b.status())
            b.done()
    yield 'locked chips, too little memory and the wrong device: refused, flash untouched'

    b = bench()
    b.open(before=used, cryptCount=3)  # switched on and off again: open
    assert b.install() == KEEP and 'Chip lock\nNone' in b.card, b.card
    b.done()
    b = bench()
    b.open(before=used, lies=True)
    assert b.install() == '' and 'contradicting answers' in b.log() and 'Nothing was changed' in b.status()
    same(b.flash(), used, 'bad cable')
    b.done()
    b = bench()
    b.open(before=used, spoilAt=0x9123)
    b.install()
    assert 'but contacts and settings changed' in b.status() and 'changed during the update' in b.log(), b.status()
    b.done()
    yield 'fuses switched off again, contradicting answers and changed saved data are told apart'

    for name, chip, words in (
            ('no port chosen', {'noPort': True}, 'USB selection cancelled'),
            ('port in use elsewhere', {'openFails': True}, 'Nothing was changed'),
            ('another chip', {'chipId': 5}, 'Nothing was changed'),
            ('cancelled', {}, 'Nothing was changed')):
        for keep in (True, False):
            b = bench()
            b.open(before=used, **chip)
            assert bool(b.install(keep, go=False)) == (name == 'cancelled')
            same(b.flash(), used, name)
            assert words in b.status(), (name, b.status())
            assert not b.page.locator('#install-outcome').is_visible()
            b.done()
        yield name + ': flash untouched'

    b = bench()
    b.open(before=used)
    for keep in (True, False):
        assert b.connect(keep)
        b.page.evaluate('simChip.unplug()')
        b.page.locator('#review-go').click()
        for _ in range(200):
            if not b.page.evaluate('flashConsole.busy'):
                break
            b.page.wait_for_timeout(100)
        assert 'Nothing was changed' in b.status(), b.status()
        b.page.evaluate('simChip.replug(true); simChip.bootButton = false')
    same(b.flash(), used, 'unplugged at the question')
    b.done()
    yield 'cable pulled while the question waits: nothing changed'

    # A bit that does not take the write: the old version goes on, is started
    # again by itself, and the row that would start the new one is not written.
    b = bench()
    b.open(before=used, flipAt=PLACES[1] + 77777)
    b.install()
    assert 'Readback mismatch for Meshable OS' in b.log() and 'Installed' not in b.status(), b.status()
    assert 'still has Meshable' in b.status() and b.chip('mode') == 'app', b.status()
    assert b.flash()[RECORD:RECORD + 0x2000] == used[RECORD:RECORD + 0x2000]
    b.done()
    b = bench()
    b.open(before=used, flipAt=RECORD + 0x1000)  # nor is a row that is wrong believed
    b.install()
    assert 'Readback mismatch for Switch' in b.log() and 'still has Meshable' in b.status(), b.status()
    assert starts(b.flash(), {'old': first, 'new': images[2]}, images[:1]) == 'old'
    b.done()
    b = bench()
    b.open(before=used, flipAt=0x10000 + 77777)
    b.install(keep=False)
    assert 'Readback mismatch for Meshable OS' in b.log() and 'cannot start until' in b.status(), b.status()
    assert b.chip('running') == 0
    b.done()
    yield 'one wrong bit in flash is caught before the device restarts'

    b = bench()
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

    used_deck = in_use(deck, program(ours, major + '.200-deck'))
    b = bench()
    b.open(before=used_deck, query='?device=deck&ready=1', psram=1)
    assert b.install() == KEEP and 'Right for the T-Deck Plus' in b.card
    same(b.flash(), updated(deck, used_deck), 'T-Deck')
    b.done()
    b = bench()
    b.open(before=used_deck, query='?device=deck&ready=1')
    assert b.install(go=False) == KEEP and 'Go on only if the device in your hand is one' in b.card, b.card
    same(b.flash(), used_deck, 'Pager on the T-Deck page')
    b.done()
    yield 'T-Deck Plus page, and a Pager on it'

    # v0.1.245: a device that keeps restarting after the install (the owner's
    # Pager on a nearly empty battery) is followed, and the page says why.
    b = bench()
    b.open(before=used, bootLog=boot_log('power on or RST button'))
    b.connect()
    b.page.locator('#review-go').click()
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
    same(b.flash(), updated(images, used), 'restarting device')
    b.done()
    yield 'a device that keeps restarting: followed, reason shown, advice given once'

    # Monitor USB alone follows a restart too, and a pulled cable ends it.
    b = bench()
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

    # v0.1.253: the device asks for the time at its start and gets this
    # computer's, once per connection and over USB only.
    asks = ['I (400) meshable: Clock: not set (the clock chip is there)']
    b = bench(timezone_id='America/Chicago', locale='en-US')
    b.open(before=used, bootLog=boot_log('power on or RST button') + asks)
    b.connect()
    b.page.locator('#review-go').click()
    b.wait('from your computer')
    told = re.fullmatch(r'\nMESHABLE-TIME 1 (\d+) -360 1 12\nMESHABLE-CHECK 1\n', b.chip('heard'))
    assert told and abs(int(told[1]) - time.time()) < 30, b.chip('heard')
    assert b.log().count('Sent the time and time zone') == 1
    b.page.evaluate('log => { simChip.heard = ""; simChip.restart(log); }', boot_log('restart by software') + ['I (90) meshable: Clock kept: x'])
    b.wait('from your computer', 2)
    assert b.chip('heard').count('MESHABLE-TIME') == 1
    b.page.locator('#monitor-usb').click()
    b.wait('Monitor stopped.')
    b.done()
    yield 'the device gets the time and zone of this computer when it asks'

    b = bench()
    b.open(before=used)
    b.page.evaluate('simChip.powerOn(false)')
    b.page.locator('#monitor-usb').click()
    b.wait('from your computer')  # it started long ago and is quiet
    b.page.locator('#monitor-usb').click()
    b.wait('Monitor stopped.')
    b.done()
    b = bench()
    b.open(before=used, bootLog=boot_log('power on or RST button'))  # firmware that does not ask
    b.page.evaluate('simChip.powerOn(false)')
    b.page.locator('#monitor-usb').click()
    b.wait('Listening at 115200 baud')
    b.page.evaluate('log => simChip.restart(log)', boot_log('power on or RST button'))
    b.wait('Meshable display ready')
    b.page.wait_for_timeout(3500)
    assert b.chip('heard').count('MESHABLE-TIME') <= 1 and 'from your computer' not in b.log().split('Meshable display ready')[1]
    b.page.evaluate('log => { simChip.heard = ""; simChip.stuck = true; simChip.restart(log); }', asks)
    b.wait('not set (the clock chip')
    b.page.locator('#monitor-usb').click()  # a port that takes nothing does not keep it from closing
    b.wait('Monitor stopped.')
    b.page.evaluate('simChip.stuck = false')
    b.page.locator('#monitor-usb').click()
    b.wait('from your computer')
    b.done()
    yield 'a quiet device gets the time, older firmware is left alone, a stuck port closes'

    # v0.1.254: the device's report of what works becomes a card, worst first.
    def check(*lines):
        return [f'I (61000) meshable: Check: {x}' for x in lines]
    whole = check('Meshable 0.1.254 on a T-LoRa Pager, running for 60 s', 'radio untried: 2 sent, 0 heard',
                  'bluetooth works: on, 1 in the list', 'sound fails: not heard; volume 60%',
                  'keys look: <img src=x onerror=alert(1)>', 'card off: no card in', 'teleporter works: far', 'gps splendid',
                  'start works: power on or RST button', 'end, 2 work, 1 to look at, 1 fail, 1 not tried')
    b = bench(timezone_id='America/Chicago', locale='en-US')
    b.open(before=used, bootLog=boot_log('power on or RST button') + asks)
    b.page.evaluate('x => { simChip.health = x; }', whole[:-1])
    card = b.page.locator('#health')
    assert card.is_hidden()
    b.connect()
    b.page.locator('#review-go').click()
    b.wait('start works: power on')
    assert card.is_hidden(), 'half a report'
    say = 'lines => simChip.say(lines)'
    b.page.evaluate(say, whole[-1:])
    b.page.wait_for_function('!document.getElementById("health").hidden')
    rows = lambda: b.page.locator('#health-parts').evaluate('x => [...x.children].map(e => e.textContent)')
    assert rows() == ['Sound', 'Does not work: not heard; volume 60%', 'Keys', 'Worth a look: <img src=x onerror=alert(1)>',
                      'LoRa radio', 'Not tried yet: 2 sent, 0 heard', 'Bluetooth', 'Works: on, 1 in the list',
                      'Last start', 'Works: power on or RST button', 'Memory card', 'None in: no card in'], rows()
    assert b.page.locator('#health img').count() == 0
    assert b.page.locator('#health-device').inner_text() == 'Meshable 0.1.254 on a T-LoRa Pager'
    summary = b.page.locator('#health-summary')
    assert summary.inner_text() == 'Of 6 parts, 1 does not work, 1 is worth a look, 1 was not tried yet.'
    assert b.page.locator('#health-walk').is_visible()
    phase = b.page.locator('#flash-phase').inner_text()
    assert 'fault' not in phase, phase  # a part that fails is no failed installation
    link = b.page.locator('#report-problems').get_attribute('href')
    assert 'details=Meshable+0.1.254+on+a+T-LoRa+Pager%0ASound%3A+Does+not+work' in link, link
    # The user goes through the check: single lines, then all of it again.
    b.page.evaluate(say, check('radio works: a contact answered, heard at 6 dB; 3 sent, 1 heard'))
    b.wait('a contact answered')
    assert rows()[4:6] == ['LoRa radio', 'Works: a contact answered, heard at 6 dB; 3 sent, 1 heard'] and b.page.locator('#health-walk').is_hidden()
    text = b.page.evaluate('deviceHealth.report()')
    assert text.splitlines()[:2] == ['Meshable 0.1.254 on a T-LoRa Pager', 'Sound: Does not work (not heard; volume 60%)'], text
    b.page.evaluate(say, check('Meshable 0.1.254 on a T-LoRa Pager, running for 200 s', 'sound works: heard', 'keys works', 'end, 2 work, 0 to look at, 0 fail, 0 not tried'))
    b.page.wait_for_function('document.getElementById("health-summary").textContent === "All 2 parts are fine."')
    assert rows() == ['Sound', 'Works: heard', 'Keys', 'Works']
    b.page.locator('#monitor-usb').click()
    b.wait('Monitor stopped.')
    assert card.is_visible()  # what was read stays to be copied
    b.page.locator('#monitor-usb').click()
    b.wait('Listening at 115200 baud')
    assert card.is_hidden()  # it may be another device now
    b.done()
    yield 'the device says what works: a card, worst first, that follows the check'

    # What the page makes of a computer's zone; the device has the same rules.
    for zone, want in {
            'America/Chicago': (-360, 1), 'America/St_Johns': (-210, 1), 'America/Phoenix': (-420, 0),
            'America/Vancouver': (-420, 0), 'Europe/Berlin': (60, 2), 'Europe/London': (0, 2), 'Europe/Dublin': (0, 2),
            'Atlantic/Azores': (-60, 2), 'Asia/Kolkata': (330, 0), 'Asia/Kathmandu': (345, 0), 'Etc/UTC': (0, 0),
            'Australia/Sydney': (600, 3), 'Australia/Adelaide': (570, 3), 'Australia/Brisbane': (600, 0),
            'Pacific/Auckland': (720, 4), 'Pacific/Honolulu': (-600, 0)}.items():
        b = bench(timezone_id=zone, locale='de-DE')
        b.page.goto(b.url + '/install')
        # Every month of two years: the answer may not depend on the season.
        for month in range(24):
            now = datetime.datetime(2026 + (11 + month) // 12, (11 + month) % 12 + 1, 17, 9, 30, tzinfo=datetime.timezone.utc)
            got = b.page.evaluate('t => deviceTime.zone(t)', now.timestamp() * 1000)
            assert (got['minutes'], got['summer']) == want, (zone, now, got)
        assert b.page.evaluate('deviceTime.line(1798335352000)') == f'MESHABLE-TIME 1 1798335352 {want[0]} {want[1]} 24\n'
        b.done()
    # A country with rules of its own is right today.
    b = bench(timezone_id='America/Santiago')
    b.page.goto(b.url + '/install')
    assert b.page.evaluate('deviceTime.zone(Date.UTC(2027, 0, 10))') == {'minutes': -180, 'summer': 0}
    assert b.page.evaluate('deviceTime.zone(Date.UTC(2027, 6, 10))') == {'minutes': -240, 'summer': 0}
    b.done()
    yield 'the summer time rule of a computer is recognised in 17 time zones, in every month'


def boot_log(reason):
    return ['ESP-ROM:esp32s3-20210327', f'I (300) meshable: Start reason: {reason}', 'Meshable display ready: Pager']


def run(playwright, images=None, deck_images=None, old=None, former=None, keep=None):
    sys.path.insert(0, str(ROOT / 'backend'))
    from unittest.mock import patch
    import app
    from app.interfaces import http
    version = http.SOURCE_VERSION
    sets = {'pager': images or synthetic(version, 'pager'), 'deck': deck_images or synthetic(version, 'deck')}
    if old:
        sets['old'] = old
    offers = {deck: offer(sets['deck' if deck else 'pager'], version, deck) for deck in (False, True)}
    executable = os.environ.get('CHROMIUM_PATH') or shutil.which('chromium') or shutil.which('google-chrome')
    count = 0
    with patch.object(http.Portal, 'experimental_release', lambda self, deck=False: offers[deck]):
        with make_server('127.0.0.1', 0, app.create_app(), handler_class=Quiet) as server:
            Thread(target=server.serve_forever, daemon=True).start()
            browser = playwright.chromium.launch(**({'executable_path': executable} if executable else {}))
            try:
                for name in scenarios(browser, f'http://127.0.0.1:{server.server_port}', sets, version, keep, former):
                    print('installer: ' + name, flush=True)
                    count += 1
            finally:
                browser.close()
                server.shutdown()
    return count


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--images', type=Path, help='folder with the three real Pager images')
    parser.add_argument('--deck-images', type=Path, help='folder with the three real T-Deck Plus images')
    parser.add_argument('--old', type=Path, help='the program of the Pager before the update')
    parser.add_argument('--former', type=Path, help='and its bootloader, when that is another one')
    parser.add_argument('--keep', type=Path, help='leaves the flash of interrupted updates in this folder, and ends after them')
    args = parser.parse_args()
    if args.keep:
        args.keep.mkdir(parents=True)
    from playwright.sync_api import sync_playwright
    chosen = [d and tuple((d / n).read_bytes() for n in NAMES) for d in (args.images, args.deck_images)]
    chosen += [f and f.read_bytes() for f in (args.old, args.former)] + [args.keep]
    with sync_playwright() as p:
        print(f'{run(p, *chosen)} installer scenarios passed.')
