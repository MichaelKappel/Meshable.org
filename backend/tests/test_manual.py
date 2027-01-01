"""Public documentation is discoverable, versioned and has no broken internal links."""
from html import unescape
from html.parser import HTMLParser
from pathlib import Path
from urllib.parse import urlsplit
import re
import unittest
import source_test_bootstrap  # production entry, once per test interpreter
from app import create_app
from app.interfaces.http import PAGE_ROUTES, MANUAL_CHAPTERS, SOURCE_VERSION

ROOT = Path(__file__).resolve().parents[2]


class Page(HTMLParser):
    def __init__(self, body):
        super().__init__(); self.ids = []; self.links = []; self.headings = 0
        self.feed(body)
    def handle_starttag(self, tag, attrs):
        a = dict(attrs)
        if 'id' in a: self.ids.append(a['id'])
        if tag == 'h1': self.headings += 1
        if tag in ('a', 'link', 'script'):
            link = a.get('href', a.get('src', ''))
            if link: self.links.append(link)


class ManualTests(unittest.TestCase):
    def setUp(self): self.portal = create_app()
    def test_routes_links_and_anchors(self):
        pages = {route: Page(self.portal.page(route)) for route in PAGE_ROUTES | {'/admin/setup'}}
        pages["/pager-trial"] = Page(self.portal.trial.decode("utf-8"))
        for route, page in pages.items():
            with self.subTest(route=route):
                self.assertEqual(page.headings, 1)
                self.assertEqual(len(page.ids), len(set(page.ids)))
                self.assertIn('main', page.ids)
                for link in page.links:
                    target = urlsplit(link)
                    if target.scheme or target.netloc: continue
                    path = target.path or route
                    self.assertTrue(path in pages or path in self.portal.static or path in ('/admin', '/health/live', '/health/ready') or path.startswith(('/api/v1/', '/maps/world/')), (route, link))
                    if target.fragment and path in pages:
                        self.assertIn(target.fragment, pages[path].ids, (route, link))
    def test_reception_health_manual(self):
        chapter = self.portal.page('/docs/controls')
        for item in ('id="reception-health"', 'MeshCore RX', 'Alert queue', 'uncertain active release', 'do not measure RF packet loss'):
            self.assertIn(item, chapter)
        self.assertIn('reception-health', self.portal.page('/docs/offline'))

    def test_network_triage_manual(self):
        chapter = self.portal.page('/docs/messaging')
        for item in ('id="network-triage"', 'view-network', 'independent of the active network', 'clear-all history is unavailable'):
            self.assertIn(item, chapter)
        self.assertIn('network-triage', self.portal.page('/docs/offline'))

    def test_manual_navigation_and_version(self):
        home = self.portal.page('/docs')
        self.assertIn('id="manual-query"', home)
        self.assertEqual(len(MANUAL_CHAPTERS), 7)
        for slug, title, _ in MANUAL_CHAPTERS:
            path = '/docs/' + slug
            self.assertIn(f'href="{path}"', home)
            chapter = self.portal.page(path)
            self.assertIn(f'<h1>{title}</h1>', chapter)
            self.assertIn(f'href="{path}" aria-current="page"', chapter)
            self.assertIn(SOURCE_VERSION, chapter)
            self.assertEqual('Host simulator only' in chapter, slug not in ('device', 'private-networks', 'developer'))
            self.assertEqual(title.startswith('Simulator: '), slug in ('getting-started', 'messaging', 'controls', 'storage'))
            self.assertNotIn('<!-- MANUAL_', chapter)
    def test_way_channels_and_developer_start(self):
        # v0.1.250: what the device says stands in the manual as it is written there.
        chapter = self.portal.page('/docs/private-networks')
        for anchor in ('way', 'meshcore-farther', 'meshcore-channels'):
            self.assertEqual(chapter.count(f'id="{anchor}"'), 1)
        app = (ROOT / 'firmware/core/include/meshable/contacts/app.hpp').read_text(encoding='utf-8')
        for words in ('Show the way', 'unknown device', 'Find a new way', 'New private channel', 'Invite to my channel',
                      'Show as a QR code', 'My MeshCore contact as QR code', 'MeshCore channels', 'No answer'):
            self.assertIn(words, chapter)
            self.assertIn(words, app)
        self.assertNotIn('MeshCore has no private channels', chapter)
        developer = self.portal.page('/docs/developer')
        for anchor in ('start-here', 'where', 'testing-radio', 'sdk', 'before-you-send', 'reference'):
            self.assertEqual(developer.count(f'id="{anchor}"'), 1)
        for path in ('tools/format_cpp.py', 'tools/check_project.py', 'tools/check_browser.py', 'tools/coverage.py',
                     'tools/mutate.py', 'tools/ui_screens.py', 'backend/run.py', 'firmware/tests/mesh_bench.hpp',
                     'firmware/tests/phone_sim.hpp', 'firmware/tests/test_mesh_relay.cpp', 'firmware/tests/test_trace.cpp',
                     'firmware/tests/test_meshtastic.cpp', 'firmware/tests/test_meshcore.cpp'):
            self.assertIn(path.rsplit('/', 1)[-1].replace('.cpp', ''), developer)
            self.assertTrue((ROOT / path).is_file(), path)
        # The reference table names files and tests that exist (v0.1.253).
        table = developer[developer.index('id="reference"'):]
        files = re.findall(r'<code title="([^"]+)">([^<]+)</code>', table)
        self.assertGreater(len(files), 20)
        for path, name in files:
            self.assertTrue((ROOT / path).is_file(), path)
            self.assertEqual(path.rsplit('/', 1)[-1], name)
        tests = set(re.findall(r'<code>([a-z0-9_]+)</code>', table))
        self.assertGreater(len(tests), 25)
        cmake = (ROOT / 'CMakeLists.txt').read_text(encoding='utf-8')
        for name in tests:
            self.assertIn(name, cmake)
        # Newest first, and the version on this page is the newest.
        listed = re.findall(r'<dt>v(0\.1\.\d+)</dt>', self.portal.page('/whats-new'))
        self.assertEqual(listed[0], SOURCE_VERSION)
        self.assertEqual(listed, sorted(listed, key=lambda v: [int(n) for n in v.split('.')], reverse=True))

    def test_device_chapter(self):
        # v0.1.246: the chapter about real devices comes first, with the
        # device's own chimes and the symbols printed on the Pager's keys.
        self.assertEqual(MANUAL_CHAPTERS[0][0], 'device')
        chapter = self.portal.page('/docs/device')
        body = chapter.split('<article class="panel prose">')[1].split('</article>')[0]
        for anchor in ('keys', 'typing', 'first-start', 'talk', 'sounds', 'light', 'networks', 'cards', 'trouble'):
            self.assertEqual(body.count(f'id="{anchor}"'), 1)
        self.assertEqual(sorted(re.findall('data-chime="([a-z]+)"', body)), ['alarm', 'astray', 'channel', 'message', 'paired', 'pairing', 'timer'])
        self.assertIn('src="/static/sounds.js', chapter)
        self.assertIn('has only been tested on a computer', chapter)
        # The key map matches the firmware's table, key by key.
        shown = {unescape(k): unescape(s) for k, s in re.findall('<span class="key"><b>(.*?)</b><i>(.*?)</i></span>', body)}
        source = (ROOT / 'firmware/native-idf/main/pager_panel_startup.hpp').read_text(encoding='utf-8')
        symbols = re.search(r'symbols\[\] = "((?:[^"\\]|\\.)*)";', source)[1].replace('\\"', '"').split('\\0')
        table = dict(zip('QWERTYUIOPASDFGHJKL', symbols[0])) | dict(zip('ZXCVBNM', symbols[-1]))
        self.assertEqual(len(table), 26)
        self.assertEqual(shown, table)
        # Offline: the words and the key map stay, pictures and buttons go.
        guide = self.portal.page('/docs/offline')
        self.assertIn('id="chapter-device--sounds"', guide)
        self.assertIn('Three calls. Someone is waiting for your answer.', guide)
        self.assertNotIn('data-chime', guide)
        self.assertNotIn('sound-volume"', guide)

    def test_time_section(self):
        # v0.1.253: what the manual tells people to choose is what the device
        # and the installer page show, and the numbers are the program's.
        page = self.portal.page('/docs/device')
        section = page[page.index('id="time"'):page.index('id="sounds"')]
        firmware = ROOT / 'firmware/core/include/meshable'
        pages = (firmware / 'contacts/time_pages.hpp').read_text(encoding='utf-8')
        for words in ('Time zone', 'Set it by hand'):
            self.assertIn(f'<strong>{words}</strong>', section)
            self.assertIn(f'"{words}"', pages)
        self.assertIn('digits = 12', pages)
        self.assertIn('twelve numbers', section)
        self.assertIn('<strong>Monitor USB</strong>', section)
        self.assertIn('Monitor USB', self.portal.page('/install'))
        self.assertIn('from your computer', (firmware / 'clock/words.hpp').read_text(encoding='utf-8'))
        zones = (firmware / 'clock/zones.hpp').read_text(encoding='utf-8')
        rows = re.findall(r'^    \{"[^"]+", \{-?\d+, Summer::\w+\}\},$', zones, re.M)
        self.assertIn(f'{len(rows)} time zones', self.portal.page('/whats-new'))
        self.assertIn('not to this website', section)
        self.assertIn('this website does not receive them', self.portal.page('/privacy'))

    def test_device_check(self):
        # v0.1.254: the firmware's report, the installer page that reads it and
        # the manual that explains it use the same words.
        firmware = ROOT / 'firmware/core/include/meshable'
        report = (firmware / 'check/report.hpp').read_text(encoding='utf-8')
        script = (ROOT / 'backend/app/static/device-health.js').read_text(encoding='utf-8')
        def words(name):
            return re.findall(r'"(\w+)"', report.split(f'{name}[')[1].split('{', 1)[1].split('}')[0])
        parts, results = words('part_keys'), words('result_keys')
        self.assertEqual(len(parts), 16)
        shown = script.split('const parts')[1].split('}));')[0]
        # A tracker says the same kind of lines over its cable (v0.1.265).
        tracker = (ROOT / 'firmware/core/include/meshable/tracker/check.hpp').read_text(encoding='utf-8')
        own = set(re.findall(r'part\([^"]*?"([a-z]+)"', tracker))
        self.assertTrue({'gps', 'motion', 'warmth', 'routes'} < own)
        listed = re.findall(r"\b(\w+): '", shown)
        self.assertEqual([name for name in listed if name in parts], parts)
        self.assertEqual(set(listed), set(parts) | own)
        told = script.split('const results')[1].split('}));')[0]
        self.assertEqual(sorted(re.findall(r'\b(\w+): \[', told)), sorted(set(results) - {'none'}))
        request = re.search(r'check\[\] = "([^"]+)"', (firmware / 'clock/usb_line.hpp').read_text(encoding='utf-8'))
        self.assertIn(f"request: '{request[1]}\\n'", script)
        page = self.portal.page('/docs/device')
        section = page[page.index('id="check"'):page.index('id="trouble"')]
        pages = ''.join((firmware / 'contacts' / name).read_text(encoding='utf-8') for name in ('app.hpp', 'check_pages.hpp'))
        for name in ('Check this device', 'Start the check'):
            self.assertIn(f'<strong>{name}</strong>', section)
            self.assertIn(f'"{name}"', pages)
        self.assertIn('sentence = "Hi 12?!"', pages)
        self.assertIn('Hi 12?!', section)
        self.assertIn('targets = 3', pages)
        self.assertIn('Tap three places', section)
        installer = self.portal.page('/install')
        for name in ('How your device is doing', 'Copy this report', 'Monitor USB'):
            self.assertIn(f'<strong>{name}</strong>', section)
            self.assertIn(name, installer)
        self.assertIn('id="health"', installer)
        self.assertIn('hidden', installer.split('id="health"')[1].split('>')[0])

    def test_private_networks_chapter(self):
        chapter = self.portal.page('/docs/private-networks')
        body = chapter.split('<article class="panel prose">')[1].split('</article>')[0]
        for anchor in ('marks', 'lora', 'farther', 'meshcore-farther', 'start', 'protection', 'invite', 'leave', 'limits'):
            self.assertEqual(body.count(f'id="{anchor}"'), 1)
        self.assertIn('not tried on a device yet', chapter)
        # What the chapter tells people to choose is what the device shows.
        app = ''.join((ROOT / 'firmware/core/include/meshable/contacts' / name).read_text(encoding='utf-8') for name in ('app.hpp', 'radio_settings.hpp'))
        for words in ('My network and tags', 'Start a private network', 'Yes, for all Meshtastic devices', 'with tamper protection',
                      'Tamper protection', 'Help relay messages', 'USA/Canada, no repeaters', 'Region and radio settings', 'Invite to my network', 'Yes, send the invitation', 'Join', 'Go back to the public channel'):
            self.assertIn(f'<strong>{words}</strong>', body)
            self.assertRegex(app, '"(Yes, )?' + re.escape(words) + '"')
        self.assertIn('Passed on for others: %u', app)
        guide = self.portal.page('/docs/offline')
        self.assertIn('id="chapter-private-networks--marks"', guide)

    def test_home_offers_the_installer_only_with_a_build(self):
        waiting = self.portal.page('/')
        self.assertIn('The firmware is being built', waiting)
        self.assertNotIn('Install it from your browser', waiting)
        self.portal.experimental_release = lambda deck=False: ({'manifest': '/x/manifest.json'}, None, {}) if deck else None
        ready = self.portal.page('/')
        self.assertNotIn('The firmware is being built', ready)
        self.assertIn('Install it from your browser', ready)
        for page in (waiting, ready):
            self.assertEqual(page.count('id="install"'), 1)
            self.assertNotIn('INSTALL_', page)

    def test_support_no_upload(self):
        body = self.portal.page('/support')
        self.assertIn('Project version: ' + SOURCE_VERSION, body)
        self.assertNotIn('<form', body)
        self.assertNotIn('type="file"', body)
        self.assertIn('Do not flash', body)
        self.assertIn('Devices and compatibility', self.portal.page('/devices'))
        self.assertNotIn('Different networks.', self.portal.page('/devices'))
    def test_search_local_and_release_lock(self):
        kind, source = self.portal.static['/static/manual.js']
        self.assertEqual(kind, 'application/javascript')
        for forbidden in (b'fetch(', b'XMLHttpRequest', b'localStorage', b'innerHTML'):
            self.assertNotIn(forbidden, source)
        self.assertEqual(self.portal.release_status(), {'releases': [], 'flashing_enabled': False})

    def test_public_readme_onboarding(self):
        body = self.portal.page('/contribute')
        self.assertIn('id="start-contributing"', body)
        self.assertIn('From first visit to first contribution', body)
        self.assertIn('https://github.com/MichaelKappel/Meshable.org#readme', body)
        self.assertIn('https://github.com/MichaelKappel/Meshable.org/security', body)
        self.assertIn('git clone https://github.com/MichaelKappel/Meshable.org.git', self.portal.page('/docs/getting-started'))
        self.assertIn('repository-root README', self.portal.page('/status'))
        self.assertIn('href="/contribute#start-contributing"', self.portal.page('/'))

    def test_queued_correction_discoverable(self):
        page=self.portal.page('/docs/messaging')
        self.assertIn('id="edit-queued"', page)
        self.assertIn('does not freeze the queue', page)
        self.assertIn('href="/learn#lesson-edit-queued"', page)
        self.assertIn('href="/docs/messaging#edit-queued"', self.portal.page('/support'))
        self.assertIn('reviewed return of still-queued messages',self.portal.page('/status'))
        self.assertEqual(self.portal.release_status(), {'releases': [], 'flashing_enabled': False})

    def test_read_cleanup_discoverable(self):
        page=self.portal.page('/docs/messaging')
        self.assertIn('id="read-cleanup"',page)
        self.assertIn('href="/learn#lesson-cleanup"',page)
        self.assertIn('does not clear the missed counter',page)
        self.assertIn('href="/docs/messaging#read-cleanup"',self.portal.page('/support'))
        self.assertIn('reviewed cleanup of exact already-read inbox matches',self.portal.page('/status'))
        self.assertIn('safe inbox cleanup',self.portal.page('/'))
        self.assertIn('chapter-messaging--read-cleanup',self.portal.page('/docs/offline'))
        self.assertEqual(self.portal.release_status(),{'releases':[],'flashing_enabled':False})

    def test_contact_workflow_discoverable(self):
        self.assertIn('href="/learn#lesson-contact"',self.portal.page('/docs/storage'))
        self.assertIn('href="/docs/storage#sender-label"',self.portal.page('/docs/messaging'))
        self.assertIn('chapter-storage--sender-label',self.portal.page('/docs/offline'))

    def test_contact_conversation_discoverable(self):
        self.assertIn('id="contact-conversation"',self.portal.page('/docs/messaging'))
        self.assertIn('href="/docs/messaging#contact-conversation"',self.portal.page('/docs/storage'))
        self.assertIn('chapter-messaging--contact-conversation',self.portal.page('/docs/offline'))

    def test_conversation_draft_discoverable(self):
        self.assertIn('id="conversation-draft"',self.portal.page('/docs/messaging'))
        self.assertIn('href="/docs/messaging#conversation-draft"',self.portal.page('/docs/storage'))
        self.assertIn('chapter-messaging--conversation-draft',self.portal.page('/docs/offline'))
        self.assertEqual(self.portal.release_status(),{'releases':[],'flashing_enabled':False})

    def test_prepared_i2c_guidance_discoverable(self):
        controls=self.portal.page('/docs/controls')
        self.assertIn('id="power-transport"',controls)
        self.assertIn('Power transport unavailable; battery unknown',controls)
        self.assertIn('href="/docs/developer#i2c-continuity"',controls)
        self.assertIn('id="i2c-continuity"',self.portal.page('/docs/developer'))
        self.assertIn('href="/docs/controls#power-transport"',self.portal.page('/docs'))
        self.assertIn('chapter-controls--power-transport',self.portal.page('/docs/offline'))
        self.assertIn('shared prepared I2C continuity',self.portal.page('/status'))
        self.assertEqual(self.portal.release_status(),{'releases':[],'flashing_enabled':False})

    def test_sd_detect_continuity_discoverable(self):
        storage=self.portal.page('/docs/storage')
        self.assertIn('id="sd-detect-continuity"',storage)
        self.assertIn('presence is unknown, not an empty or unformatted card',storage)
        self.assertIn('href="/docs/developer#i2c-continuity"',storage)
        self.assertIn('chapter-storage--sd-detect-continuity',self.portal.page('/docs/offline'))
        self.assertEqual(self.portal.release_status(),{'releases':[],'flashing_enabled':False})

    def test_sd_clock_custody_discoverable(self):
        storage=self.portal.page('/docs/storage')
        self.assertIn('id="sd-clock-custody"',storage)
        self.assertIn('a refusal accompanied by lost ownership locks the session',storage)
        self.assertIn('href="/docs/developer#sd-clock-custody"',storage)
        self.assertIn('chapter-storage--sd-clock-custody',self.portal.page('/docs/offline'))
        self.assertIn('id="sd-clock-custody"',self.portal.page('/docs/developer'))
        self.assertEqual(self.portal.release_status(),{'releases':[],'flashing_enabled':False})

    def test_sealed_workspace_candidate_discoverable(self):
        storage = self.portal.page('/docs/storage')
        self.assertIn('id="sealed-workspace"', storage)
        self.assertIn('href="/docs/developer#sealed-workspace"', storage)
        self.assertIn('not available in the normal simulator or installer', storage)
        self.assertIn('chapter-storage--sealed-workspace', self.portal.page('/docs/offline'))
        self.assertIn('sealed_workspace_integration', self.portal.page('/docs/developer'))
        self.assertIn('native_sealed_workspace_stub_integration', self.portal.page('/docs/developer'))
        self.assertIn('use OpenSSL in place of the library on the device', self.portal.page('/docs/developer'))
        self.assertIn('no production provisioning', storage)
        self.assertEqual(self.portal.release_status(), {'releases': [], 'flashing_enabled': False})

    def test_tx_grant_continuity_discoverable(self):
        page=self.portal.page('/docs/messaging')
        for text in ('id="tx-grant-continuity"', 'tx-grant-change mt', 'tx-grant-drift mc', 'one rejected stale review'):
            self.assertIn(text,page)
        self.assertIn('chapter-messaging--tx-grant-continuity',self.portal.page('/docs/offline'))
        self.assertIn('id="tx-grant-contract"',self.portal.page('/docs/developer'))
        self.assertIn('post-submission authorization revalidation',self.portal.page('/status'))
        self.assertEqual(self.portal.release_status(),{'releases':[],'flashing_enabled':False})

    def test_task_return_discoverable(self):
        storage=self.portal.page('/docs/storage')
        self.assertIn('id="task-return"',storage)
        self.assertIn('storage-join',storage)
        self.assertIn('href="/docs/developer#task-return-contract"',storage)
        self.assertIn('chapter-storage--task-return',self.portal.page('/docs/offline'))
        self.assertIn('id="task-return-contract"',self.portal.page('/docs/developer'))
        self.assertEqual(self.portal.release_status(),{'releases':[],'flashing_enabled':False})
