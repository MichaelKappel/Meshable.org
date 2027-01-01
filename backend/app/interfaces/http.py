"""Small WSGI interface with private candidate intake. Use a hosting-managed WSGI server in production."""
from dataclasses import asdict
from html import escape
from html.parser import HTMLParser
import re
import json
from urllib.parse import quote, parse_qs
from pathlib import Path
from app.domain.catalog import VARIANTS, checked_text, profile, REPORT_URL, TESTER_URL
from app.application import continents, discovery
from app.application.catalog import CatalogService
from app.application.capabilities import CAPABILITIES, MATURITY_LABELS
from app.deployment import SCREEN_ASSETS, inspect_identity, read_expected
from hashlib import sha256
from app.tour_captures import CAPTURES, LESSON_CAPTURES
from app.handbook import render as render_handbook, POLICY as HANDBOOK_POLICY

ROOT = Path(__file__).resolve().parents[1]
SOURCE_VERSION = "0.1.267"
PREVIEW_VERSION = SOURCE_VERSION
# Shown while the Pager's firmware is being built: what can be tried meanwhile.
PAGER_PRACTICE = ('<li><strong>Try it here.</strong> <a href="/pager-trial#demo">Two simulated Pagers</a> exchange messages, '
                  'and the <a href="/pager-trial">USB check</a> shows whether your cable works, without writing anything.</li>')
MANUAL_CHAPTERS = (
    ('device', 'Using your device', 'Everyday use of a Pager or T-Deck Plus: keys, typing symbols and capitals, messages, sounds, light, networks and identities on microSD.'),
    ('private-networks', 'Messages and private networks', 'What the marks beside a message mean, LoRa without Bluetooth, how other devices pass messages on, and private networks you invite people to.'),
    ('getting-started', 'Simulator: getting started', 'Build and run the simulator, understand versions and choose a safe starting point.'),
    ('messaging', 'Simulator: messages and networks', 'Compose contextual fixed-recipient replies, pause, resume, review, correct queued messages, reopen matching saved conversation drafts, browse unread and clean up reviewed read matches, and manage network selection.'),
    ('controls', 'Simulator: controls, power and alerts', 'Learn logical controls, countdowns, Saver, background messaging, reception health, alert lifecycle and unknown battery status.'),
    ('storage', 'Simulator: storage, contacts and backups', 'Explicit saves, local history, SD-surrogate boundaries and recovery.'),
    ('developer', 'Developer build and testing', 'ESP-IDF SDK compile-only prerequisites, evidence and contribution boundaries.'),
)
PAGE_ROUTES = frozenset(('/', '/join', '/bluetooth', '/portable-profiles', '/maps', '/files', '/tracker', '/whats-new', '/getting-started', '/answers', '/install', '/devices', '/downloads', '/releases', '/recovery', '/docs', '/status', '/contribute', '/disclaimer', '/terms', '/privacy', '/tools/file-check', '/tools/flash-plan', '/support', '/tour', '/deployment', '/learn', '/docs/offline', '/tools/deployment-check', '/build-readiness')) | frozenset('/docs/' + slug for slug, _, _ in MANUAL_CHAPTERS)
ADMIN_PAGE_ALIASES = {'/admin/': '/admin', '/admin/setup/': '/admin/setup'}
HEADERS = (
    ('X-Content-Type-Options', 'nosniff'),
    ('Referrer-Policy', 'no-referrer'),
    ('Content-Security-Policy', "default-src 'self'; object-src 'none'; base-uri 'none'; frame-ancestors 'none'; form-action 'none'"),
    ('Permissions-Policy', 'camera=(), microphone=(), geolocation=(), serial=()'),
    ('Cache-Control', 'no-store'),
)


class Topics(HTMLParser):
    """Extract only the explicit section anchors and titles in trusted manual files."""
    def __init__(self, body):
        super().__init__(); self.items = []; self.anchor = None; self.text = []
        self.feed(body)
    def handle_starttag(self, tag, attrs):
        if tag == 'h2':
            self.anchor = dict(attrs).get('id'); self.text = []
    def handle_data(self, data):
        if self.anchor is not None:
            self.text.append(data)
    def handle_endtag(self, tag):
        if tag == 'h2' and self.anchor is not None:
            self.items.append((self.anchor, ''.join(self.text)))
            self.anchor = None


def capture_screen(frame):
    keys = '<span></span>' * 24
    return ('<div class="pager-shell"><div class="pager-top"><span>LOGICAL DISPLAY</span>'
            '<span class="pager-led" aria-hidden="true"></span></div>'
            f'<pre class="screen-capture">{escape(frame)}</pre>'
            f'<div class="pager-bottom" aria-hidden="true"><div class="pager-keys">{keys}</div><div class="pager-wheel"></div></div></div>')


class Portal:
    def __init__(self, catalog: CatalogService, *, isolated_preview=False):
        self.isolated_preview = isolated_preview
        self.catalog = catalog
        self.discovery_docs = discovery.documents(SOURCE_VERSION)
        self.identity, self.startup_detail = inspect_identity(ROOT.parent, SOURCE_VERSION, isolated_preview=self.isolated_preview)
        self.build_id = self.identity['build_id']
        expected = read_expected(ROOT.parent) or {}
        from app import IMPORT_GENERATION, python_generation, __loader__ as app_loader
        files = expected.get('files', {})
        expected_python = {k: v for k, v in files.items() if k.startswith('app/') and k.endswith('.py')} if isinstance(files, dict) else {}
        self.import_source_generation_matches = bool(IMPORT_GENERATION and IMPORT_GENERATION == expected_python == python_generation())
        expected_snapshot = dict(expected_python)
        if isinstance(files, dict):
            expected_snapshot['source_bootstrap.py'] = files.get('source_bootstrap.py')
        snapshot = getattr(app_loader, 'source_digests', None)
        self.source_snapshot_matches_manifest = bool(snapshot is not None and dict(snapshot) == expected_snapshot)
        self.loaded_content_matches_manifest = True
        def load(path):
            raw = path.read_bytes()
            files = expected.get('files')
            if not isinstance(files, dict) or files.get(path.relative_to(ROOT.parent).as_posix()) != sha256(raw).hexdigest():
                self.loaded_content_matches_manifest = False
            return raw
        self.template = load(ROOT / 'templates/index.html').decode('utf-8').replace('<!-- PREVIEW_VERSION -->', PREVIEW_VERSION).replace('<!-- SOURCE_VERSION -->', SOURCE_VERSION)
        self.trial = load(ROOT / 'templates/pager-trial.html')
        self.static = {f'/static/{name}': (kind, load(ROOT / 'static' / name))
                       for name, kind in [('site.css', 'text/css'), ('getting-started.js', 'application/javascript'), ('installer.js', 'application/javascript'), ('card-maps.js', 'application/javascript'), ('map-tiles.js', 'application/javascript'), ('map-maker.js', 'application/javascript'), ('device-files.js', 'application/javascript'), ('tracker-check.js', 'application/javascript'), ('meshable-t1000e.uf2', 'application/octet-stream'), ('t1000e-licenses.txt', 'text/plain'), ('device-health.js', 'application/javascript'), ('device-time.js', 'application/javascript'), ('flash-console.js', 'application/javascript'), ('device-check.js', 'application/javascript'), ('experimental-install.js', 'application/javascript'), ('esptool-js-0-7-1.js', 'application/javascript'), ('esptool-js-licenses.txt', 'text/plain'), ('answers.js', 'application/javascript'), ('file-check.js', 'application/javascript'), ('flash-plan.js', 'application/javascript'), ('admin.js', 'application/javascript'), ('owner-access.js', 'application/javascript'), ('diagnostic-access.js', 'application/javascript'), ('manual.js', 'application/javascript'), ('sounds.js', 'application/javascript'), ('support.js', 'application/javascript'), ('learn.js', 'application/javascript'), ('join.js', 'application/javascript'), ('deployment-check.js', 'application/javascript'), ('meshable-logo.png', 'image/png'), ('favicon-16.png', 'image/png'), ('favicon-32.png', 'image/png'), ('meshable-hero.webp', 'image/webp')] + [(Path(asset).name, 'image/png') for asset in SCREEN_ASSETS]}
        self.sections = {name: load(ROOT / 'templates' / f'{name}.html').decode('utf-8')
                         for name in ('join', 'bluetooth', 'portable-profiles', 'maps', 'files', 'tracker', 'whats-new', 'getting-started', 'answers', 'install', 'install-experimental', 'install-build', 'install-practice', 'device-guide', 'recovery', 'releases', 'file-check', 'flash-plan', 'admin', 'admin-setup', 'docs', 'status', 'contribute', 'disclaimer', 'terms', 'privacy', 'devices', 'support', 'tour', 'deployment', 'learn', 'deployment-check', 'build-readiness', *('doc-' + slug for slug, _, _ in MANUAL_CHAPTERS))}

        after, after_detail = inspect_identity(ROOT.parent, SOURCE_VERSION, isolated_preview=self.isolated_preview)
        self.startup_snapshot_consistent = (after == self.identity and after_detail == self.startup_detail)
        self.identity['package_match'] = bool(self.identity['package_match'] and self.loaded_content_matches_manifest and self.startup_snapshot_consistent and self.import_source_generation_matches
                                              and self.source_snapshot_matches_manifest)

    def deployment_acceptance(self):
        # A startup snapshot is not ongoing integrity evidence. Recheck only
        # explicit operational endpoints, not every ordinary content request.
        current, detail = inspect_identity(ROOT.parent, SOURCE_VERSION, isolated_preview=self.isolated_preview)
        detail['current_file_build_id'] = current['build_id']
        detail['import_source_generation_matches'] = self.import_source_generation_matches
        detail['source_snapshot_matches_manifest'] = self.source_snapshot_matches_manifest
        detail['loaded_content_matches_manifest'] = self.loaded_content_matches_manifest
        detail['startup_snapshot_consistent'] = self.startup_snapshot_consistent
        detail['loaded_identity_matches_current'] = self.identity == current
        detail['loaded_layout_matches_current'] = self.startup_detail['layout'] == detail['layout']
        accepted = bool(self.identity['package_match'] and current['package_match']
                        and detail['loaded_identity_matches_current'] and detail['loaded_layout_matches_current'])
        identity = dict(self.identity, package_match=accepted)
        return identity, detail

    def decorate(self, html, identity=None):
        identity = self.identity if identity is None else identity
        html = html.replace('<!-- SOURCE_VERSION -->', SOURCE_VERSION).replace('<!-- PREVIEW_VERSION -->', PREVIEW_VERSION)
        html = html.replace('<!-- BUILD_ID -->', self.build_id).replace('<!-- BUILD_SHORT -->', self.build_id[:12])
        html = html.replace('<!-- BUILD_MATCH -->', 'true' if identity['package_match'] else 'false')
        html = html.replace('<!-- BUILD_CLASS -->', 'good' if identity['package_match'] else 'bad')
        html = html.replace('<!-- BUILD_STATE -->', 'Package files match the loaded version' if identity['package_match'] else 'Package mismatch or missing deployment identity')
        # Each URL changes when any deployable file changes; no browser storage required.
        return re.sub(r'"(/static/[a-z0-9-]+\.(?:css|js|png|webp))"',
                      lambda m: '"' + m[1] + '?v=' + self.build_id + '"', html)

    def experimental_release(self, *, deck=False):
        # Only a matching accepted project deployment may expose the current build.
        if self.isolated_preview:
            return None
        from app.application.experimental_release import current
        offer = current(ROOT.parent.parent, SOURCE_VERSION, self.build_id, deck=deck)
        return offer if offer and self.diagnostics_accepted() else None

    def release_status(self):
        release = self.experimental_release()
        return {'releases': [release[0]] if release else [], 'flashing_enabled': bool(release)}

    @staticmethod
    def acceptance_panel(detail):
        # Reviewed public filenames only; never expose private paths or raw errors.
        labels = (
            ('manifest_matches_disk', 'Canonical backend files'),
            ('layout_requirements_match', 'Expected deployment layout'),
            ('import_source_generation_matches', 'Interpreter import-time source observation'),
            ('source_snapshot_matches_manifest', 'Source-only executable generation'),
            ('loaded_version_matches_disk', 'Loaded version versus disk'),
            ('loaded_identity_matches_current', 'Startup snapshot versus current files'),
            ('startup_snapshot_consistent', 'Startup snapshot consistency'),
            ('loaded_content_matches_manifest', 'Loaded templates and assets'),
            ('root_loader_matches', 'Project root launcher'),
            ('root_guard_matches', 'Root portable Apache guard'),
            ('backend_guard_matches', 'Backend portable Apache guard'),
        )
        def cell(value):
            return 'Matches' if value is True else 'Mismatch' if value is False else 'Not applicable'
        rows = ''.join(f'<dt>{label}</dt><dd>{cell(detail.get(key))}</dd>' for key,label in labels)
        overlays = 'Present; independent hosting review required' if any(detail.get(k) is True for k in ('root_host_overlay_present','backend_host_overlay_present')) else 'None detected; independent hosting review still required'
        repairs = detail.get('file_repairs', {})
        repair_html = ''
        if repairs:
            repair_html = '<h3>Files to review in File Manager</h3>'
            for key, label in (('unexpected_files', 'Unexpected retired public files (remove after backup)'), ('missing_files', 'Missing files (restore)'), ('changed_files', 'Changed files (restore; preserve hosting directives)'), ('unsafe_files', 'Unsafe paths (inspect)')):
                if repairs.get(key):
                    repair_html += '<h4>' + label + '</h4><ul>' + ''.join('<li><code>' + escape(name) + '</code></li>' for name in repairs[key]) + '</ul>'
            if repairs.get('unlisted_unexpected_count'):
                repair_html += '<p>Additional unexpected filenames withheld; compare the public application tree with the ZIP in File Manager.</p>'
            if not repairs.get('inventory_complete'):
                repair_html += '<p>Inventory incomplete; inspect missing or unsafe entries before retrying.</p>'
            repair_html += '<p>' + escape(repairs['instructions']) + '</p>'
        return '<h3>Local acceptance detail</h3><dl class="acceptance-detail">'+rows+'<dt>Host configuration overlays</dt><dd>'+overlays+'</dd></dl><p class="small">This checks local files and startup observations, including the source-only application generation when selected; not interpreter or entry-script attestation, effective Apache/Passenger routing, TLS, upstream logs or native acceptance. Restart the worker after a source update.</p>'+repair_html

    def hardware_content(self, section, key, ready):
        installing = section == 'install'
        choices = {}
        links = []
        for slug, variant in VARIANTS.items():
            if installing and not variant.get('target'):
                continue
            item = profile(slug)
            url = item.get('target') if installing else '/getting-started?device=' + slug
            group = item['manufacturer'] + ' ' + item['model']
            selected = ' selected' if slug == key else ''
            label = item['title'] + ' — ' + item['status_label']
            choices.setdefault(group, []).append(
                f'<option value="{escape(slug)}" data-url="{escape(url)}" data-status="{escape(item["status"])}"{selected}>{escape(label)}</option>')
            links.append(f'<a href="{escape(url)}">{escape(item["title"])}</a>')
        options = '' if installing else '<option value="general" data-url="/getting-started">General instructions</option>'
        options += ''.join(f'<optgroup label="{escape(group)}">{"".join(items)}</optgroup>'
                           for group, items in choices.items())
        picker = ('<label for="guide-device">Which device are you using?</label>'
                  f'<select id="guide-device" autocomplete="off" data-mode="{section}">{options}</select>'
                  '<noscript>' + ' · '.join(links) + '</noscript>')
        content = self.sections[section].replace('<!-- PICKER -->', picker)
        if key not in VARIANTS:
            return content
        item = profile(key)
        if installing:
            stage = self.sections['install-experimental' if ready else 'install-build']
            content = content.replace('<!-- STAGE -->', stage)
            content = content.replace('<!-- PRACTICE -->', self.sections['install-practice'])
            content = content.replace('<!-- TRY_IT -->', PAGER_PRACTICE if item.get('practice') else '')
            content = content.replace('<!-- TRIAL -->', '<p><a href="/pager-trial">Check USB connection without installing</a></p>' if item.get('practice') else '')
            item['recovery'] = item.get('recovery_url', '/recovery')
        else:
            start = content.index('<section data-guide="general"')
            end = content.index('</section>', start) + len('</section>')
            content = content[:start] + self.sections['device-guide'] + content[end:]
            for field in ('display', 'control', 'keyboard'):
                content = content.replace('<!-- '+field.upper()+' -->', '<br>'.join(map(escape, item[field])))
            buttons = ''.join(f'<dt>{escape(k)}</dt><dd>{escape(v)}</dd>' for k,v in item['buttons'].items() if v)
            content = content.replace('<!-- BUTTONS -->', buttons)
            link = (f'<a class="secondary" href="{escape(item["target"])}">Open installer →</a>'
                    if item.get('target') else 'Firmware is unavailable for this variant.')
            content = content.replace('<!-- INSTALL_LINK -->', link)
        content = content.replace('<!-- VERIFICATION -->', self.verification_panel(item))
        for name, value in dict(item, key=key).items():
            if isinstance(value, str):
                content = content.replace('<!-- '+name.upper()+' -->', escape(value))
        return content

    @staticmethod
    def verification_panel(item):
        """Verified/Unverified badge with what was tested and how to report."""
        status = item.get('status', 'unverified')
        links = (f'<a href="{escape(REPORT_URL, quote=True)}" rel="noopener">Report how it worked</a>'
                 f' · <a href="{escape(TESTER_URL, quote=True)}" rel="noopener">Become a beta tester</a>')
        return (f'<div class="verification {escape(status)}" data-status="{escape(status)}">'
                f'<span class="tag">{escape(item.get("status_label", "Unverified"))}</span>'
                f'<p>{escape(item.get("verification", ""))}</p><p class="small">{links}</p></div>')

    @staticmethod
    def support_matrix():
        """Every published device version with its build and verification state."""
        rows = []
        for slug in VARIANTS:
            item = profile(slug)
            tested = checked_text(item) or 'No reports yet'
            install = (f'<a href="{escape(item["target"], quote=True)}">Install</a>' if item.get('target')
                       else 'No build')
            rows.append(f'<tr id="version-{escape(slug)}" data-status="{escape(item["status"])}">'
                        f'<th scope="row">{escape(item["model"])} · {escape(item["variant"])}</th>'
                        f'<td>{escape(item["radio"])}</td><td>{escape(item["build_label"])}</td>'
                        f'<td><span class="tag {escape(item["status"])}">{escape(item["status_label"])}</span></td>'
                        f'<td>{escape(tested)}</td><td>{install} · '
                        f'<a href="/getting-started?device={escape(slug)}">Guide</a></td></tr>')
        return ('<div class="table-wrap"><table class="support-matrix"><caption>Published device versions</caption>'
                '<thead><tr><th scope="col">Device and version</th><th scope="col">Radio</th><th scope="col">Firmware</th>'
                '<th scope="col">Status</th><th scope="col">What has been tested</th><th scope="col">Links</th></tr></thead>'
                '<tbody>' + ''.join(rows) + '</tbody></table></div>')

    def page(self, path: str = "/", identity=None, *, deck=False, guide='general') -> str:
        if path == '/docs/offline':
            return render_handbook(self.page, MANUAL_CHAPTERS, SOURCE_VERSION, self.build_id, self.identity['package_match'])
        cards = []
        devices = self.catalog.devices()
        for d in devices:
            status, manufacturer, name, platform, radio = map(escape, (d.status, d.manufacturer, d.name, d.platform, d.radio))
            label = 'Verified' if d.status == 'verified' else 'Unverified'
            build_note = ('LoRa with Meshtastic or MeshCore, NFC join tags, Bluetooth.' if d.radio.startswith(('LR1121', 'SX1262')) and 'Pager' in d.name
                          else 'Bluetooth only: this radio has no driver yet.' if 'Pager' in d.name
                          else 'LoRa with Meshtastic or MeshCore, Bluetooth. No NFC reader.')
            cards.append(f'<article class="panel"><div class="tag {status}">{label}</div><h3>{manufacturer} {name}</h3><p>{platform} &middot; {radio}</p><p>{build_note}</p></article>')
        template = self.template.replace('<!-- DISCOVERY_HEAD -->', discovery.head(path))
        if path == '/install':
            # Keep the footer in normal flow below the viewport-sized installer.
            template = (template.replace('<body ', '<body class="installer-page" ', 1)
                        .replace('<div class="release-bar">', '<div class="installer-screen"><div class="release-bar">', 1)
                        .replace('</main>', '</main></div>', 1))
        if path != '/':
            current = '/docs' if path.startswith('/docs/') else path
            template = template.replace(f'<a href="{current}">', f'<a href="{current}" aria-current="page">', 1)
        section = {'/join': 'join', '/bluetooth': 'bluetooth', '/portable-profiles': 'portable-profiles', '/maps': 'maps', '/files': 'files', '/tracker': 'tracker', '/whats-new': 'whats-new', '/getting-started': 'getting-started', '/answers': 'answers', '/install': 'install', '/recovery': 'recovery', '/releases': 'releases', '/downloads': 'releases', '/tools/file-check': 'file-check', '/tools/flash-plan': 'flash-plan', '/admin': 'admin', '/admin/setup': 'admin-setup', '/docs': 'docs', '/status': 'status', '/contribute': 'contribute', '/disclaimer': 'disclaimer', '/terms': 'terms', '/privacy': 'privacy', '/devices': 'devices', '/support': 'support', '/tour': 'tour', '/learn': 'learn', '/deployment': 'deployment', '/tools/deployment-check': 'deployment-check', '/build-readiness': 'build-readiness'}.get(path)
        if path in {'/docs/' + slug for slug, _, _ in MANUAL_CHAPTERS}:
            section = 'doc-' + path.split('/')[-1]
        nav = '<ul>' + ''.join(f'<li><a href="/docs/{slug}"' + (' aria-current="page"' if path == '/docs/' + slug else '') + f'>{escape(title)}</a></li>' for slug, title, _ in MANUAL_CHAPTERS) + '</ul>'
        def topic_links(slug, full=False):
            base = '/docs/' + slug if full else ''
            return ''.join(f'<li><a href="{base}#{escape(anchor, quote=True)}">{escape(title)}</a></li>'
                           for anchor, title in Topics(self.sections['doc-' + slug]).items)
        chapter_cards = ''.join(f'<article class="panel chapter"><p class="eyebrow">CHAPTER {i+1:02d}</p><h3><a href="/docs/{slug}">{escape(title)}</a></h3><p>{escape(desc)}</p><ul class="chapter-topic-list">{topic_links(slug, True)}</ul></article>' for i, (slug, title, desc) in enumerate(MANUAL_CHAPTERS))
        if section and section.startswith('doc-'):
            slug = section[4:]
            nav += '<div class="on-page"><h2>On this page</h2><ul>' + topic_links(slug) + '</ul></div>'
        tour = ''.join(f'<article class="panel tour-card" id="tour-{key}"><p class="eyebrow">SCREEN {i+1:02d} / SIMULATION</p><h2>{escape(title)}</h2><p>{escape(desc)}</p>{capture_screen(frame)}<details><summary>Reproduce this screen</summary><pre>{escape(commands)}</pre><p><a href="{escape(guide, quote=True)}">Read the relevant manual topic</a></p></details></article>' for i, (key, title, desc, guide, commands, frame) in enumerate(CAPTURES))
        if section:
            lessons = ''
            if section == 'learn':
                for key, title, guide, steps, question, correct, incorrect in LESSON_CAPTURES:
                    panels = ''.join(f'<section class="lesson-stage" data-stage="{i}"><h3>Step {i+1}: {escape(heading)}</h3><p>{escape(note)}</p><div class="lesson-grid"><div><h4>Simulator commands</h4><pre>{escape(commands)}</pre></div><div>{capture_screen(frame)}</div></div></section>' for i, (heading, commands, note, frame) in enumerate(steps))
                    lessons += (f'<article class="panel lesson" id="lesson-{key}"><h2>{escape(title)}</h2>'
                                '<div class="lesson-controls" hidden><button type="button" data-prev>Previous step</button><p role="status" data-progress></p><button type="button" data-next>Next step</button><button type="button" data-reset>Restart lesson</button></div>'
                                + panels + f'<section class="lesson-quiz"><h3>Check your understanding</h3><p>{escape(question)}</p>'
                                f'<details><summary>{escape(incorrect)}</summary><p>Not quite. {escape(correct)}</p></details><details><summary>{escape(correct)}</summary><p>Correct. Keep the host and physical-device boundaries separate.</p></details>'
                                f'<p><a href="{escape(guide, quote=True)}">Read the corresponding manual section →</a></p></section></article>')
            rows = ''.join(
                f'<tr id="cap-{escape(c.id)}"><th scope="row"><a href="{escape(c.guide, quote=True)}">{escape(c.title)}</a></th>'
                f'<td>{escape(MATURITY_LABELS[c.maturity])}</td><td>{escape(c.evidence)}</td><td>{escape(c.next_step)}</td></tr>'
                for c in CAPABILITIES)
            tasks = ''.join(
                f'<article class="panel"><h3>{escape(c.title)}</h3><p>{escape(c.contribution)}</p>'
                f'<a href="/status#cap-{escape(c.id)}">What is known so far</a></article>'
                for c in CAPABILITIES if c.maturity != 'locked')
            options = ''.join(f'<option value="{escape(d.id, quote=True)}">{escape(d.manufacturer)} {escape(d.name)}</option>' for d in devices)
            active_release = (self.experimental_release(deck=True) if deck else self.experimental_release()) if section in ('install', 'releases') else None
            content = self.sections[section]
            if section == 'install':
                key = guide if guide in VARIANTS and VARIANTS[guide].get('target') else ('deck' if deck else 'pager')
                content = self.hardware_content(section, key, bool(active_release))
            elif section == 'getting-started':
                content = self.hardware_content(section, guide, False)
            content = content.replace('<!-- SUPPORT_MATRIX -->', self.support_matrix()).replace('<!-- DEVICE_OPTIONS -->', options).replace('<!-- RELEASE_COUNT -->', str(int(bool(active_release)))).replace('<!-- MANUAL_NAV -->', nav).replace('<!-- MANUAL_CARDS -->', chapter_cards).replace('<!-- DEVICE_CARDS -->', ''.join(cards)).replace('<!-- CAPABILITY_ROWS -->', rows).replace('<!-- CONTRIBUTION_TASKS -->', tasks).replace('<!-- TOUR_CARDS -->', tour).replace('<!-- LESSON_CARDS -->', lessons)
            if path == '/maps':
                content = content.replace('<!-- CONTINENTS -->', continents.cards(lambda t: escape(t, quote=True)))
            if path == '/tracker':
                content = content.replace('<!-- TRACKER-SHA -->', sha256(self.static['/static/meshable-t1000e.uf2'][1]).hexdigest())
            if path == '/answers':
                content = content.replace('<!-- PUBLIC_ANSWERS -->', discovery.answer_html())
            if path == '/support':
                content = content.replace('<!-- ANSWER_OPTIONS -->', discovery.options())
            if section.startswith('doc-'):
                index = [slug for slug, _, _ in MANUAL_CHAPTERS].index(section[4:])
                previous = MANUAL_CHAPTERS[index-1] if index else None
                following = MANUAL_CHAPTERS[index+1] if index+1 < len(MANUAL_CHAPTERS) else None
                chapter_next = '<div class="chapter-next">' + (f'<a href="/docs/{previous[0]}">← {escape(previous[1])}</a>' if previous else '<a href="/docs">← Manual index</a>') + (f'<a href="/docs/{following[0]}">{escape(following[1])} →</a>' if following else '<a href="/support">Support →</a>') + '</div>'
                content = content.replace('</article></div>', chapter_next + '</article></div>', 1)
            if active_release:
                release = active_release[0]
                if section == 'install':
                    content = content.replace('<!-- EXP_VERSION -->', escape(release['version'])).replace('<!-- EXP_MANIFEST -->', escape(release['manifest'], quote=True))
                elif section == 'releases':
                    # v0.1.250: what is new stays, also once there is something to install.
                    content = ('<section class="page-head"><h1>Experimental firmware available</h1><p>Meshable OS ' + escape(release['version'])
                               + ' is built and ready to install. It is not an approved release.</p><a class="action" href="/install">Install from the website</a></section>'
                               + content[content.index('<section class="panel step" id="new">'):])
            start, _, tail = template.partition('<!-- MAIN_START -->')
            _, _, end = tail.partition('<!-- MAIN_END -->')
            return self.decorate(start + content + end, identity)
        ready = bool(self.experimental_release() or self.experimental_release(deck=True))
        template = re.sub(r'<!-- INSTALL_%s -->.*?<!-- /INSTALL -->' % ('LOCKED' if ready else 'OPEN'), '', template, flags=re.S)
        template = re.sub(r'<!-- /?INSTALL(?:_[A-Z]+)? -->', '', template)
        return self.decorate(template.replace('<!-- DEVICE_CARDS -->', ''.join(cards) or '<p>No registered devices.</p>').replace('<!-- HERO_CAPTURE -->', capture_screen(CAPTURES[2][-1])))

    def diagnostics_accepted(self):
        return not self.isolated_preview and self.deployment_acceptance()[0]['package_match']

    def diagnostic_setup(self, environ):
        from app.interfaces.diagnostics import automatic_refresh
        return automatic_refresh(environ, accepted=self.diagnostics_accepted)

    def owner_setup_page(self, identity, detail):
        from app.interfaces.admin import owner_configured
        owner = ('<p>Owner access uses a separate private file. No password generation or environment variable is required for the dashboard.</p>'
                 '<ol><li>In hosting File Manager, open <code>meshable-diagnostics/owner-access.private</code> and visit its current single-use HTTPS URL yourself. Never share this owner link. No review marker or enablement step is required for owner access.</li><li>Successful redemption rotates the owner link and opens a 15-minute owner session. Sign out when finished. Refresh this setup page if the link expired.</li></ol>'
                 '<p>Only the separate read-only diagnostic link is intended for sharing. Candidate storage still needs its own reviewed private directory; no SDK or build operation is enabled.</p>')
        if owner_configured():
            owner += '<p>Existing legacy credentials remain supported. <a href="/admin">Sign in to owner administration</a> using the browser authentication prompt, or use the private owner link above.</p>'
        if not identity['package_match']:
            owner += '<p>Restore the verified deployment and restart before using owner access.</p>'
        return self.page('/admin/setup', identity).replace('<!-- ACCEPTANCE_DETAILS -->', self.acceptance_panel(detail)).replace('<!-- OWNER_SETUP_STATE -->', owner)

    def __call__(self, environ, start_response):
        path = environ.get('PATH_INFO', '/')
        method = environ.get('REQUEST_METHOD', 'GET')
        query = environ.get('QUERY_STRING', '')
        # API calls name the firmware build (device=deck); pages name a device
        # version, which maps to its build through the catalog.
        deck = query in ('device=deck','device=deck&ready=1')
        selection = parse_qs(query, keep_blank_values=True).get('device', []) if path.rstrip('/') in ('/install','/getting-started') else []
        install_key = 'pager'
        if path.rstrip('/') == '/install':
            valid = len(selection) == 1 and bool(VARIANTS.get(selection[0], {}).get('target'))
            install_key = selection[0] if valid else 'pager'
            deck = VARIANTS[install_key].get('build') == 'deck'
        selected_offer = (lambda: self.experimental_release(deck=True)) if deck else self.experimental_release
        # Trust the managed WSGI scheme, not client-supplied proxy headers.
        # Redirect only safe navigation on the canonical host. Never reflect
        # credentials, diagnostic tokens, or replay insecure mutations.
        if (environ.get('HTTP_HOST', '').lower() in ('meshable.org', 'meshable.org:80')
                and environ.get('wsgi.url_scheme') == 'http'):
            query = environ.get('QUERY_STRING', '')
            sensitive = (bool(environ.get('HTTP_AUTHORIZATION')) or path.startswith(('/admin/access', '/admin/owner-access'))
                         or (path.startswith('/admin') and bool(query)))
            valid = (path.startswith('/') and not path.startswith('//')
                     and all(33 <= ord(c) < 127 for c in query) and '#' not in query
                     and all(32 <= ord(c) <= 255 and ord(c) != 127 for c in path))
            headers = list(HEADERS) + [('Content-Type', 'text/plain; charset=utf-8'), ('Content-Length', '0')]
            if method in ('GET', 'HEAD') and valid and not sensitive:
                target = 'https://meshable.org' + quote(ADMIN_PAGE_ALIASES.get(path, path), safe="/!$&'()*+,;=:@-._~", encoding='latin-1')
                if query:
                    target += '?' + query
                start_response('308 Permanent Redirect', headers + [('Location', target)])
            else:
                start_response('403 Forbidden', headers)
            return [b'']
        # Canonicalize only the two browser-facing admin pages. Never redirect
        # access capabilities, private downloads, API requests or mutations.
        if path in ADMIN_PAGE_ALIASES:
            from app.interfaces.admin import secure
            query = environ.get('QUERY_STRING', '')
            headers = list(HEADERS) + [('Content-Type', 'text/plain; charset=utf-8'), ('Content-Length', '0')]
            if not secure(environ):
                status = '403 Forbidden'
            elif method not in ('GET', 'HEAD'):
                status = '405 Method Not Allowed'
                headers.append(('Allow', 'GET, HEAD'))
            elif not all(33 <= ord(c) < 127 for c in query) or '#' in query:
                status = '400 Bad Request'
            else:
                status = '308 Permanent Redirect'
                headers.append(('Location', ADMIN_PAGE_ALIASES[path] + ('?' + query if query else '')))
            start_response(status, headers)
            return [b'']
        # Maps for devices (v0.1.258): large, so read and sent in pieces.
        if path.startswith(continents.PATH + '/') and method in ('GET', 'HEAD'):
            answer = continents.respond(path, environ.get('HTTP_RANGE', ''), head=method == 'HEAD')
            if answer:
                status, extra, body = answer
                start_response(status, [h for h in HEADERS if h[0] != 'Cache-Control'] + [('Cache-Control', 'no-cache'), ('X-Robots-Tag', 'noindex')] + extra)
                return body
        # Accept one trailing slash only for known public pages. Apache may
        # add it when the project root has a physical docs/ directory.
        if path.endswith('/') and path != '/' and path[:-1] in PAGE_ROUTES:
            path = path[:-1]
        status = '200 OK'
        headers = list(HEADERS)
        content_type = 'application/json; charset=utf-8'
        setup = 'not_attempted'
        if path in ('/deployment', '/admin/setup') and environ.get('QUERY_STRING') != 'build=' + self.build_id:
            setup = self.diagnostic_setup(environ)
            headers.append(('X-Meshable-Diagnostics-Setup', setup))
        if re.search(r'(?i)\.private(?:$|[./~])', path) or re.search(r'(?i)(?:^|/)(?:admin-access\.txt|query-reviewed\.txt)(?:$|/)|(?:^|/)\.access-', path):
            status, data = '404 Not Found', {'error': 'not_found'}
        elif path in ('/admin/owner-access', '/admin/logout'):
            from app.interfaces import owner_access
            operation = owner_access.handle if path == '/admin/owner-access' else owner_access.logout
            status, content_type, data, extra = operation(environ, self.diagnostics_accepted, self.build_id)
            headers.extend(extra)
        elif path == '/admin/access':
            from app.interfaces.diagnostics import handle
            from app.application.diagnostic_report import smoke
            status, content_type, data, extra = handle(environ, lambda: smoke(self, SOURCE_VERSION, ROOT.parent, delegated_env=environ), accepted=self.diagnostics_accepted)
            headers = [(key, val) for key, val in headers if key != 'Content-Security-Policy']
            headers.append(('Content-Security-Policy', "default-src 'none'; frame-ancestors 'none'; base-uri 'none'; form-action 'none'" + ("; script-src 'self'; connect-src 'self'" if content_type.startswith('text/html') else '')))
            headers.extend(extra)
        elif path == '/admin/setup' and method in ('GET', 'HEAD'):
            from app.interfaces.diagnostics import SETUP_MESSAGES
            identity, detail = self.deployment_acceptance()
            content_type = 'text/html; charset=utf-8'
            data = self.owner_setup_page(identity, detail).replace(SETUP_MESSAGES['not_attempted'], SETUP_MESSAGES[setup], 1).encode('utf-8')
        elif path == '/admin' or path.startswith('/admin/'):
            from app.interfaces.admin import handle
            from app.application.diagnostic_report import smoke
            def setup_page():
                from app.interfaces.diagnostics import SETUP_MESSAGES
                result = self.diagnostic_setup(environ)
                identity, detail = self.deployment_acceptance()
                page = self.owner_setup_page(identity, detail)
                return page.replace(SETUP_MESSAGES['not_attempted'], SETUP_MESSAGES[result], 1), result
            status, content_type, data, extra = handle(environ, self.page('/admin'), lambda: smoke(self, SOURCE_VERSION, ROOT.parent), setup_page=setup_page, build_accepted=self.diagnostics_accepted, build_id=self.build_id)
            headers.extend(extra)
        elif path == '/api/v1/firmware-build' and method in ('GET','HEAD'):
            from app.interfaces.admin import public_firmware_status
            data=public_firmware_status(build_id=self.build_id,offer=selected_offer,deck=deck)
        elif path == '/api/v1/ensure-firmware':
            from app.interfaces.admin import public_firmware_request
            status, content_type, data, extra = public_firmware_request(
                environ, build_accepted=self.diagnostics_accepted, build_id=self.build_id,
                offer=selected_offer,deck=deck)
            headers.extend(extra)
        elif method not in ('GET', 'HEAD'):
            status, data = '405 Method Not Allowed', {'error': 'method_not_allowed'}
            headers.append(('Allow', 'GET, HEAD'))
        elif path == '/pager-trial':
            # Only this self-contained page may request serial permission.
            # Preserve default denial on every failure, including source drift.
            accepted, _ = self.deployment_acceptance()
            if not accepted['package_match']:
                status, data = '503 Service Unavailable', {'error': 'deployment_identity_mismatch'}
            else:
                from base64 import b64encode
                def source_hash(tag):
                    block = self.trial.split(b'<' + tag + b'>', 1)[1].split(b'</' + tag + b'>', 1)[0]
                    return "'sha256-" + b64encode(sha256(block).digest()).decode('ascii') + "'"
                policy = ("default-src 'none'; connect-src 'none'; base-uri 'none'; form-action 'none'; "
                          "frame-ancestors 'none'; script-src " + source_hash(b'script') +
                          "; style-src " + source_hash(b'style'))
                headers = [(k, v) for k, v in headers if k not in ('Permissions-Policy', 'Content-Security-Policy')]
                headers.extend([('Content-Security-Policy', policy),
                                ('Permissions-Policy', 'camera=(), microphone=(), geolocation=(), serial=(self)'),
                                ('Cross-Origin-Opener-Policy', 'same-origin')])
                content_type, data = 'text/html; charset=utf-8', self.trial
        elif path in self.discovery_docs:
            mime, data = self.discovery_docs[path]
            content_type = mime + '; charset=utf-8'
        elif path == '/api/v1/answers':
            data = {'project_version': SOURCE_VERSION, 'flashing_enabled': False,
                    'answers': discovery.records()}
        elif path.startswith('/api/v1/ag-ui/answers/') and path.removeprefix('/api/v1/ag-ui/answers/') in discovery.QUESTIONS:
            content_type = 'text/event-stream; charset=utf-8'
            data = discovery.answer_events(path.rsplit('/', 1)[-1], SOURCE_VERSION)
        elif path == '/install' and selection and not (len(selection) == 1 and VARIANTS.get(selection[0], {}).get('target')):
            status, content_type = '400 Bad Request', 'text/html; charset=utf-8'
            data = b'<p>Unknown or ambiguous firmware target. <a href="/getting-started">Check your device</a></p>'
        elif path in PAGE_ROUTES:
            identity, detail = self.deployment_acceptance() if path in ('/deployment', '/tools/deployment-check') else (None, None)
            if path == '/getting-started':
                guide = selection[0] if len(selection) == 1 else 'general'
                page = self.page(path, identity, guide=guide)
            else:
                page = self.page(path, identity, deck=deck and path=="/install", guide=install_key)
            if path == '/deployment' and environ.get('QUERY_STRING') != 'build=' + self.build_id:
                page = page.replace('<!-- ACCEPTANCE_DETAILS -->', self.acceptance_panel(detail))
            if path == '/deployment' and setup != 'not_attempted':
                from app.interfaces.diagnostics import SETUP_MESSAGES
                page = page.replace(SETUP_MESSAGES['not_attempted'], SETUP_MESSAGES[setup], 1)
            content_type, data = 'text/html; charset=utf-8', page.encode('utf-8')
            if b'id="cable-check"' in data or (path == '/install' and b'id="flash-log"' in data):
                headers = [(k,v) for k,v in headers if k != 'Permissions-Policy']
                headers.append(('Permissions-Policy','camera=(), microphone=(), geolocation=(), serial=(self)'))
            if path == '/install' and b'id="experimental-connect"' in data:
                headers = [(key, val) for key, val in headers if key not in ('Content-Security-Policy','Permissions-Policy')]
                headers.extend([('Content-Security-Policy', "default-src 'self'; script-src 'self'; connect-src 'self'; style-src 'self'; img-src 'self' data:; object-src 'none'; base-uri 'none'; frame-ancestors 'none'; form-action 'none'"),
                                ('Permissions-Policy','camera=(), microphone=(), geolocation=(), serial=(self)')])
            if path == '/maps':
                # The one page that talks to another site, once the visitor asks
                # it to: a map service, which wants to know which site it serves.
                headers = [(key, val) for key, val in headers if key not in ('Content-Security-Policy', 'Permissions-Policy', 'Referrer-Policy')]
                headers.extend([('Content-Security-Policy', "default-src 'self'; connect-src 'self' https://tiles.openfreemap.org; object-src 'none'; base-uri 'none'; frame-ancestors 'none'; form-action 'none'"),
                                ('Permissions-Policy', 'camera=(), microphone=(), geolocation=(self), serial=()'),
                                ('Referrer-Policy', 'strict-origin-when-cross-origin')])
            if path == '/docs/offline':
                headers = [(key, val) for key, val in headers if key != 'Content-Security-Policy']
                headers.append(('Content-Security-Policy', HANDBOOK_POLICY + "; frame-ancestors 'none'"))
        elif path in self.static or path == '/favicon.ico':
            kind, data = self.static['/static/favicon-32.png' if path == '/favicon.ico' else path]
            content_type = kind if kind.startswith('image/') or kind.endswith('octet-stream') else kind + '; charset=utf-8'
        elif path == '/api/v1/devices':
            data = {'devices': [asdict(d) for d in self.catalog.devices()]}
        elif path.startswith('/api/v1/experimental/'):
            release = self.experimental_release(deck=True) if path.startswith('/api/v1/experimental/deck/') else self.experimental_release()
            if release and path == release[0]['manifest']:
                data = release[1]
            elif release and path == release[0]['manifest'].removesuffix('manifest.json') + path.rsplit('/',1)[1] and path.rsplit('/',1)[1] in release[2]:
                content_type, data = 'application/octet-stream', release[2][path.rsplit('/',1)[1]]
            else:
                status, data = '404 Not Found', {'error':'not_found'}
        elif path == '/api/v1/releases':
            if deck:
                release=selected_offer()
                data={'releases':[release[0]] if release else [],'flashing_enabled':bool(release)}
            else:
                data = self.release_status()
        elif path == '/api/v1/capabilities':
            data = {'project_version': SOURCE_VERSION, 'capabilities': [asdict(c) for c in CAPABILITIES], 'flashing_enabled': False}
        elif path == '/api/v1/deployment':
            data, _ = self.deployment_acceptance()
        elif path == '/api/v1/deployment/acceptance':
            identity, detail = self.deployment_acceptance()
            data = {'identity': identity, 'detail': detail, 'scope': 'local source and startup snapshot; effective hosting not certified', 'flashing_enabled': False}
        elif path == '/api/v1/status':
            data = {'portal_version': PREVIEW_VERSION, 'kind': 'development-preview', 'documented_source_version': SOURCE_VERSION}
        elif path == '/health/live':
            data = {'status': 'ok'}
        elif path == '/health/ready':
            accepted, _ = self.deployment_acceptance()
            if accepted['package_match']:
                data = {'status': 'ready'}
            else:
                status, data = '503 Service Unavailable', {'status': 'not_ready', 'reason': 'deployment_identity_mismatch'}
        else:
            status, data = '404 Not Found', {'error': 'not_found'}
        # Attach only public repair facts to existing identity errors, without
        # changing token redemption, authorization or status codes.
        if path in ('/admin/access', '/admin/owner-access', '/admin/api/build-host', '/health/ready') and status == '503 Service Unavailable':
            obj = json.loads(data) if isinstance(data, bytes) else data
            if obj.get('error') in ('deployment_identity_mismatch', 'deployment_not_accepted') or obj.get('reason') == 'deployment_identity_mismatch':
                _, detail = self.deployment_acceptance()
                obj['deployment_acceptance'] = '/api/v1/deployment/acceptance'
                obj['file_repairs'] = detail.get('file_repairs', {})
                obj['message'] = 'Restore the listed public files or remove confirmed retired files, then restart Passenger. If no file discrepancy is listed, inspect worker identity and hosting layout.'
                data = obj
        if (path.startswith(('/admin', '/api/', '/health/')) or path in discovery.UTILITIES
                or path in ('/docs/offline', '/pager-trial') or status != '200 OK'):
            headers.append(('X-Robots-Tag', 'noindex, nofollow, nosnippet'))
        body = data if isinstance(data, bytes) else json.dumps(data).encode('utf-8')
        headers += [('X-Meshable-Version', SOURCE_VERSION), ('X-Meshable-Build', self.build_id), ('Content-Type', content_type), ('Content-Length', str(len(body)))]
        start_response(status, headers)
        return [b'' if method == 'HEAD' else body]
