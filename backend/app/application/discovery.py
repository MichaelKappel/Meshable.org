"""Canonical public metadata and one reviewed answer registry for every representation."""
from html import escape
import json
from uuid import uuid4

ORIGIN = 'https://meshable.org'
PAGES = {
    '/join': ('Join a Meshable network from a tag or link', 'Tap a Meshable NFC tag or open a join link to see the network and the person who invited you, join with a Pager or the Meshtastic app, or make a network tag for a group.'),
    '/bluetooth': ('Bluetooth contacts for Pager and T-Deck Plus', 'Pair two Meshable devices side by side, compare their radio settings and send messages over Bluetooth. Learn what pairing protects and its current limits.'),
    '/portable-profiles': ('SD card identities for Pager and T-Deck Plus', 'Carry a whole Meshable identity on a microSD card: contacts, keys and network settings. Swap cards to switch identities and back up your files.'),
    '/getting-started': ('Getting started with Meshable OS', 'Choose a LILYGO T-LoRa Pager or T-Deck Plus to learn how to wake the screen, use the keyboard, restart and recover after installation.'),
    '/': ('Offline mesh messaging for the LILYGO Pager', 'Explore Meshable OS, an offline-first messaging project for the LILYGO T-LoRa Pager LR1121. Try the simulator while hardware validation continues.'),
    '/answers': ('Firmware, network and compatibility questions', 'Find answers about Pager LR1121 support, Meshtastic, MeshCore, firmware, recovery and what you can try without a radio.'),
    '/devices': ('LILYGO T-LoRa Pager LR1121 compatibility', 'Identify the flagship development target, distinguish the LR1121 from the SX1262 and see which hardware features still need testing.'),
    '/install': ('Installer status and USB preparation', 'Check firmware availability for the LR1121 Pager and review backups, recovery and installation risks. Experimental builds only; there is no approved release.'),
    '/releases': ('Firmware release status', 'See why the Meshable website version and private test builds differ from a firmware release. Review the remaining approval requirements.'),
    '/recovery': ('Pager recovery and Meshtastic backups', 'Prepare a private backup, find LR1121 recovery references and learn what reinstalling firmware alone cannot restore.'),
    '/docs': ('User manual and offline field guide', 'Browse the Meshable manual for messaging, controls, storage and developer testing, or save the field guide for offline use.'),
    '/docs/device': ('Using a Pager or T-Deck Plus every day', 'Keys, typing symbols and capitals, messages, chimes you can listen to, keyboard light, networks and microSD identities on a device that runs Meshable.'),
    '/docs/private-networks': ('Private mesh networks on a Pager or T-Deck Plus', 'Start an encrypted Meshtastic network, invite people over Bluetooth or LoRa, choose tamper protection, and read what the delivery marks mean.'),
    '/docs/getting-started': ('Getting started with the simulator', 'Build and run the host simulator, explore synthetic data and learn which workflows you can test without connecting a Pager.'),
    '/docs/messaging': ('Messages, drafts and outgoing queues', 'Practice selecting a network, replying to messages, managing drafts and correcting queued messages in the Meshable simulator.'),
    '/docs/controls': ('Pager controls, power and alerts', 'Explore controls, countdowns, mute, Energy Saver and reception indicators in the simulator. Physical battery life is unverified.'),
    '/docs/storage': ('Contacts, history and storage', 'Learn when the simulator saves changes, how to manage contacts and how to practice recovery using disposable data.'),
    '/docs/developer': ('Developer guide to builds and tests', 'Review ESP-IDF prerequisites, simulator tests and the evidence required before physical testing on the LILYGO Pager.'),
    '/status': ('Project status and hardware validation', 'See which features work in the simulator, what the ESP32-S3 build demonstrated and which hardware and radio tests remain open.'),
    '/build-readiness': ('ESP32-S3 build and hardware readiness', 'Review the private build process, repeat compilation evidence and the power, recovery and release requirements for the LR1121 Pager.'),
    '/tour': ('Pager simulator interface tour', 'Explore recorded simulator screens for messaging, contacts and power controls. See the steps to reproduce each example.'),
    '/learn': ('Guided messaging exercises', 'Practice managing the outbox, drafts, contacts, message history and power settings with recorded examples and self-checks.'),
    '/support': ('Support and troubleshooting', 'Find answers to Meshable questions, diagnose website version mismatches and prepare a reproducible report without sharing private data.'),
    '/contribute': ('Contribute to the project', 'Find documentation, testing and development tasks. Review the repository and evidence requirements before contributing.'),
    '/disclaimer': ('Safety and experimental software disclaimer', 'Read the limits of this experimental communications project, including radio use, data loss and emergency communication risks.'),
    '/privacy': ('Draft privacy notice', 'Review how Meshable handles browser tools, support reports, administrative access and website hosting data.'),
    '/terms': ('Draft terms of use', 'Read the proposed website terms covering permitted use, software licensing, third-party resources and limitations.'),
}
UTILITIES = {
    '/tools/file-check': 'Local file check', '/tools/flash-plan': 'Flash plan check',
    '/deployment': 'Deployment check', '/tools/deployment-check': 'Compare deployment identities',
    '/admin': 'Private administration', '/admin/setup': 'Administration setup',
}
QUESTIONS = {
    'project': ('What is Meshable OS?',
                'Meshable OS is a pre-alpha, offline-first messaging project for mesh communicators. You can explore it today in a host simulator without connecting a radio.', '/tour', 'Tour the simulator'),
    'install': ('Can I install Meshable OS on my Pager today?',
                'Only as an experiment. When this website has finished building the current version, the installer page offers it for the T-LoRa Pager and the T-Deck Plus; until then it shows the progress. No build is an approved release. Installation can fail, so keep a backup and a way back to your previous firmware.', '/install', 'Check installer status'),
    'device': ('Which LILYGO Pager is the first target?',
               'The first development target is the LILYGO T-LoRa Pager with the LR1121 radio. The SX1262 version is a different model. The ESP32-S3 chip alone cannot identify the radio.', '/devices', 'Check device compatibility'),
    'networks': ('Can Meshable use Meshtastic and MeshCore together?',
                 'Both are built in from v0.1.232, one at a time: My radio settings has LoRa uses: Meshtastic or MeshCore, and the network you set up last is the one the radio runs. Live interoperability remains unverified on air. Meshable never bridges messages between the two and does not receive both at once on one radio.', '/docs/messaging', 'Read the messaging guide'),
    'backup': ('What should I save before replacing Meshtastic?',
               'Keep a private backup of your configuration, channel settings and device keys. Record the firmware version, region and radio variant. Reinstalling firmware alone may not restore your identity. Never upload keys or backups to a support report.', '/recovery', 'Review backup and recovery'),
    'build': ('What did the v192 native build demonstrate?',
              'The owner reported two ESP32-S3 compilations and a private candidate awaiting review. The diagnostic runs a synthetic self-test with radio and board I/O disabled. Physical boot, charging safety and recovery remain unverified.', '/build-readiness#current-native-assurance', 'Review the build evidence'),
    'practice': ('How can I try Meshable without changing my device?',
                 'Use the guided lessons in your browser or run the simulator on a computer. The examples use synthetic messages and do not transmit over the air.', '/learn', 'Try guided practice'),
    'offline': ('Can I read the manual offline?',
                'Yes. Open the offline field guide from the manual and save the HTML file. The chapters and recordings work offline. External links and current release checks require a connection.', '/docs', 'Open the manual'),
}


def record(key):
    question, answer, path, label = QUESTIONS[key]
    return dict(id=key, question=question, answer=answer, source=ORIGIN + path,
                label=label, url=ORIGIN + '/answers#' + key)


def records():
    return [record(key) for key in QUESTIONS]


def answer_html():
    return ''.join(
        f'<section id="{key}" class="panel step"><h2>{escape(q)}</h2><p>{escape(a)}</p>'
        f'<a href="{path}">{escape(label)}</a></section>'
        for key, (q, a, path, label) in QUESTIONS.items())


def options():
    return ''.join(f'<option value="{key}">{escape(data[0])}</option>' for key, data in QUESTIONS.items())


def head(path):
    if path == '/downloads':
        path = '/releases'
    if path not in PAGES:
        return ('<title>' + escape(UTILITIES[path]) + ' | Meshable OS</title>'
                '<meta name="robots" content="noindex, nofollow, nosnippet">')
    name, description = PAGES[path]
    title = name + ' | Meshable OS'
    url = ORIGIN + path
    image = ORIGIN + '/static/meshable-hero.webp'
    alt = 'Meshable concept artwork with mesh nodes over a mountain landscape'
    site = {'@id': ORIGIN + '/#website', '@type': 'WebSite', 'url': ORIGIN + '/', 'name': 'Meshable OS'}
    page = {'@type': 'WebPage', '@id': url + '#page', 'name': title, 'url': url,
            'description': description, 'isPartOf': {'@id': site['@id']}, 'inLanguage': 'en'}
    tags = [f'<title>{escape(title)}</title>', f'<link rel="canonical" href="{url}">',
            f'<meta name="description" content="{escape(description)}">']
    if path == '/answers':
        tags.append(f'<link rel="alternate" type="application/json" title="Meshable answers" href="{ORIGIN}/api/v1/answers">')
        page['@type'] = 'FAQPage'
        page['mainEntity'] = [
            {'@type': 'Question', 'name': row['question'], 'url': row['url'],
             'acceptedAnswer': {'@type': 'Answer', 'text': row['answer'], 'citation': row['source']}}
            for row in records()]
    elif path.startswith('/docs/'):
        page['mainEntity'] = {'@type': 'TechArticle', 'headline': name,
                              'url': url, 'inLanguage': 'en', 'description': description}
    data = json.dumps({'@context': 'https://schema.org', '@graph': [site, page]},
                      ensure_ascii=False, separators=(',', ':')).replace('<', r'\u003c')
    for key, value in {'og:type': 'website', 'og:site_name': 'Meshable OS', 'og:url': url,
                       'og:title': title, 'og:description': description, 'og:image': image,
                       'og:image:width': '1440', 'og:image:height': '720', 'og:image:alt': alt,
                       'twitter:card': 'summary_large_image', 'twitter:title': title,
                       'twitter:description': description, 'twitter:image': image,
                       'twitter:image:alt': alt}.items():
        attr = 'property' if key.startswith('og:') else 'name'
        tags.append(f'<meta {attr}="{key}" content="{escape(value)}">')
    tags.append(f'<script type="application/ld+json">{data}</script>')
    return '\n'.join(tags)


def documents(version):
    sitemap = ('<?xml version="1.0" encoding="UTF-8"?>\n<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">\n'
               + ''.join(f'  <url><loc>{escape(ORIGIN + path)}</loc></url>\n' for path in sorted(PAGES))
               + '</urlset>\n')
    robots = f'User-agent: *\nDisallow: /admin\nDisallow: /health/\nDisallow: /deployment\n\nSitemap: {ORIGIN}/sitemap.xml\n'
    guide = (f'# Meshable OS\n\n> Project {version} is a development preview. Its firmware is experimental; no build is an approved release.\n\n'
             '## Public references\n\n' + ''.join(f'- [{PAGES[path][0]}]({ORIGIN}{path}): {PAGES[path][1]}\n'
             for path in ('/answers', '/status', '/devices', '/releases', '/docs', '/learn', '/recovery', '/build-readiness'))
             + f'\n## Read-only data\n\n- [Answers and sources]({ORIGIN}/api/v1/answers)\n'
             f'- [Capabilities]({ORIGIN}/api/v1/capabilities)\n- [Release catalog]({ORIGIN}/api/v1/releases)\n')
    return {'/robots.txt': ('text/plain', robots.encode()), '/sitemap.xml': ('application/xml', sitemap.encode()),
            '/llms.txt': ('text/markdown', guide.encode())}


def answer_events(key, version):
    """One finite AG-UI run. No client state, tool calls or background work."""
    ids = {'threadId': 'meshable-' + key, 'runId': str(uuid4())}
    events = [{'type': 'RUN_STARTED', **ids},
              {'type': 'STATE_SNAPSHOT', 'snapshot': {'projectVersion': version, 'answer': record(key),
                                                      'flashingEnabled': False}},
              {'type': 'RUN_FINISHED', **ids}]
    return ''.join('data: ' + json.dumps(event, separators=(',', ':')) + '\n\n' for event in events).encode()
