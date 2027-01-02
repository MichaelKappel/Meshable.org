"""Canonical public metadata and one reviewed answer registry for every representation."""
from html import escape
import json
from uuid import uuid4

ORIGIN = 'https://meshable.org'
PAGES = {
    '/join': ('Join a Meshable network from a tag or link', 'Tap a Meshable NFC tag or open a join link to see the network and the person who invited you, join with a Pager or the Meshtastic app, or make a network tag for a group.'),
    '/bluetooth': ('Bluetooth contacts for Pager and T-Deck Plus', 'Pair two Meshable devices side by side, compare their radio settings and send messages over Bluetooth. Learn what pairing protects and its current limits.'),
    '/portable-profiles': ('SD card identities for Pager and T-Deck Plus', 'Carry a whole Meshable identity on a microSD card: contacts, keys and network settings. Swap cards to switch identities and back up your files.'),
    '/maps': ('Offline maps for Pager and T-Deck Plus', 'Put your continent and the streets around you straight onto the memory card of your Pager or T-Deck Plus on a computer, or let the device load them. Then it shows where you are and where your people are, without phone or internet.'),
    '/files': ('Open routes and maps from your device', 'See routes, maps and conversations from the memory card of a Pager or T-Deck Plus, or from a T1000-E tracker, in your browser. The files are not uploaded.'),
    '/tracker': ('SenseCAP T1000-E tracker for Pager and T-Deck Plus', 'Turn a SenseCAP T1000-E for Meshtastic into a tracker that tells only you where it is: install it with one file, pair it with a Pager or T-Deck Plus, and see its path on your map.'),
    '/whats-new': ('What is new on the Pager and T-Deck Plus', 'Paths of friends on your own map, the way back, maps with one press, private networks: what your device can do now, and what each version of Meshable OS brought.'),
    '/getting-started': ('Getting started with Meshable OS', 'Choose a LILYGO T-LoRa Pager or T-Deck Plus to learn how to wake the screen, use the keyboard, restart and recover after installation.'),
    '/': ('Offline mesh messaging for the LILYGO Pager', 'Meshable OS turns a LILYGO T-LoRa Pager or T-Deck Plus into a messenger without phone, cell service or internet, over Bluetooth and LoRa. Experimental.'),
    '/answers': ('Firmware, network and compatibility questions', 'Find answers about Pager LR1121 support, Meshtastic, MeshCore, firmware, recovery and what you can try without a radio.'),
    '/devices': ('LILYGO T-LoRa Pager LR1121 compatibility', 'Identify the flagship development target, distinguish the LR1121 from the SX1262 and see which hardware features still need testing.'),
    '/install': ('Installer status and USB preparation', 'Check firmware availability for the LR1121 Pager and review backups, recovery and installation risks. Experimental builds only; there is no approved release.'),
    '/releases': ('Firmware release status', 'See why the Meshable website version and private test builds differ from a firmware release. Review the remaining approval requirements.'),
    '/recovery': ('Recover a Pager or T-Deck Plus', 'What to do when a device does not start, how to reach download mode on each model, what the installer messages mean and how to return to Meshtastic.'),
    '/docs': ('User manual and offline field guide', 'Browse the Meshable manual for messaging, controls, storage and developer testing, or save the field guide for offline use.'),
    '/docs/device': ('Using a Pager or T-Deck Plus every day', 'Keys, typing, messages and when they came, setting the clock, chimes you can listen to, networks and microSD identities on a device that runs Meshable.'),
    '/docs/private-networks': ('Private mesh networks on a Pager or T-Deck Plus', 'Start an encrypted Meshtastic network, invite people over Bluetooth or LoRa, choose tamper protection, read what the delivery marks mean, and see how other devices pass your messages on.'),
    '/docs/getting-started': ('Getting started with the simulator', 'Build and run the host simulator, explore synthetic data and learn which workflows you can test without connecting a Pager.'),
    '/docs/messaging': ('Messages, drafts and outgoing queues', 'Practice selecting a network, replying to messages, managing drafts and correcting queued messages in the Meshable simulator.'),
    '/docs/controls': ('Pager controls, power and alerts', 'Explore controls, countdowns, mute, Energy Saver and reception indicators in the simulator. Physical battery life is unverified.'),
    '/docs/storage': ('Contacts, history and storage', 'Learn when the simulator saves changes, how to manage contacts and how to practice recovery using disposable data.'),
    '/docs/developer': ('Developer guide to builds and tests', 'Build Meshable OS on your computer, run its tests with simulated radios and devices, see every screen, make the ESP32-S3 firmware and send a change.'),
    '/status': ('Project status and hardware validation', 'What has been seen on a real Pager and T-Deck Plus, what waits for a first report, and how every version is checked on a computer before it gets here.'),
    '/build-readiness': ('How the ESP32-S3 firmware is built and checked', 'What happens before the installer offers a version, the commands to build the same images yourself with ESP-IDF 5.5.6, and what only a device can show.'),
    '/tour': ('Pager simulator interface tour', 'Explore recorded simulator screens for messaging, contacts and power controls. See the steps to reproduce each example.'),
    '/learn': ('Guided messaging exercises', 'Practice managing the outbox, drafts, contacts, message history and power settings with recorded examples and self-checks.'),
    '/support': ('Support and troubleshooting', 'Restarts, messages that do not arrive, battery questions and installer messages, plus how to send a useful report without sharing private data.'),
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
                'Firmware that turns a LILYGO T-LoRa Pager or T-Deck Plus into a messenger that needs no phone, no cell service and no internet. It reaches people by Bluetooth and by LoRa radio, and speaks Meshtastic and MeshCore, one at a time. It is experimental: do not rely on it in an emergency.', '/tour', 'Tour the simulator'),
    'install': ('Can I install Meshable OS on my Pager today?',
                'Only as an experiment. When this website has finished building the current version, the installer page offers it for the T-LoRa Pager and the T-Deck Plus; until then it shows the progress. No build is an approved release. The first installation can fail, so keep a backup and a way back to your previous firmware. Later updates keep the version before, which comes back if the new one does not start.', '/install', 'Check installer status'),
    'device': ('Which LILYGO devices does Meshable support?',
               'The T-LoRa Pager with the LR1121 radio, then the Pager with the SX1262 and the T-Deck Plus. The installer can tell a Pager from a T-Deck Plus by its chip, but not which radio is inside: check the label or your order.', '/devices', 'Check device compatibility'),
    'networks': ('Can Meshable use Meshtastic and MeshCore together?',
                 'Both are built in from v0.1.232, one at a time: My radio settings has LoRa uses: Meshtastic or MeshCore, and the network you set up last is the one the radio runs. Live interoperability remains unverified on air. Meshable never bridges messages between the two and does not receive both at once on one radio.', '/docs/messaging', 'Read the messaging guide'),
    'backup': ('What should I save before replacing Meshtastic?',
               'Keep a private backup of your configuration, channel settings and device keys. Record the firmware version, region and radio variant. Reinstalling firmware alone may not restore your identity. Never upload keys or backups to a support report.', '/recovery', 'Review backup and recovery'),
    'build': ('How is the firmware built and checked?',
              'More than a hundred test programs run on a computer first. Then this website compiles each version twice on its own server, compares both results and inspects them before the installer offers them. A build is not a release approval: range, charging safety and recovery can only be tested on devices.', '/build-readiness', 'See how it is built'),
    'practice': ('How can I try Meshable without changing my device?',
                 'Use the guided lessons in your browser or run the simulator on a computer. The examples use synthetic messages and do not transmit over the air.', '/learn', 'Try guided practice'),
    'messages': ('Are my messages still there after a restart?',
                 'Yes, if your identity is on a microSD card: conversations are written to it and go with it into another device. Without a card a restart ends them; Meshable does not put messages into the device itself. The card is not encrypted, so keep it like a key.', '/docs/device#messages', 'Where messages are kept'),
    'time': ('How does a device without internet know the time?',
             'From the computer you install with, from GPS on a T-Deck Plus, from a Meshtastic device nearby that has GPS, or from you. Until it knows, a message says how long ago it came.', '/docs/device#time', 'Set the time and the time zone'),
    'places': ('Who can see where I am?',
               'Nobody, unless you choose them. From v0.1.255 you can share your place with one contact, exactly or only roughly, once or for up to 8 hours. It is sealed for that person, ends by itself, and a red pin at the top of every page reminds you while it runs. If somebody asks for it, the device asks you.', '/docs/device#places', 'How places work'),
    'meet': ('How do we agree on a place to meet?',
             'Keep the place under a name, from Where am I or from the middle of the map, and choose Tell it to someone (from v0.1.256). They get a message and see a flag on their map, with the distance and the direction. It works on Meshtastic, MeshCore and Bluetooth, and the Meshtastic phone apps show it as a waypoint.', '/docs/device#points', 'Meeting points'),
    'home': ('Can others see where I live?',
             'Not if you hide it. Choose Hide my place around here in your own home, or do it around a point on the map (from v0.1.256). Within about 500 yards of it others see only the region, about 2 miles, whatever you had chosen for them.', '/docs/device#home', 'Hide your home'),
    'back': ('Can it lead me back the way I came?',
             'Yes, from v0.1.260. Before you set off, open Places and map and choose Track my route. To go back, choose My route and Take me back: it says how far, which way and where to turn, draws the line on the map, and sounds when you leave your route. It follows exactly the way you walked and suggests no short cuts. With a memory card the route survives a restart. Nobody else gets it unless you share it.', '/docs/device#way-back', 'Find your way back'),
    'paths': ('Can I see the way a friend walks?',
              'Yes, from v0.1.263, if you two have paired your devices and they choose you: Share my place, your name, then Exactly, and the way you walk. Their path grows on your own map while they walk, you see which way and how fast they move, and Follow their path leads you along it. LoRa carries only places and times for that, never a map. A route on their memory card can also be given to you nearby, over Wi-Fi or Bluetooth.', '/docs/device#paths', 'Share the way you walk'),
    'tracker': ('Can I track my dog, bike or bag?',
                'Yes, with a SenseCAP T1000-E for Meshtastic and v0.1.268 on your device: copy one file onto it, pair it with your Pager or T-Deck Plus, and its place and path appear on your map, about once a minute while it moves. What you missed while it was out of reach comes later by itself. You can let it ring from far away, and it says so when somebody moves it, when it leaves a circle, and when its button calls for help. Only the devices it is paired with get them. It is new: two real ones were paired and sent their path, the rest ran in tests only.', '/tracker', 'Set up a tracker'),
    'files': ('Can I look at my routes on a computer?',
              'Yes. Put the memory card into the computer, or connect the tracker with its cable, and open it on the page Open files from your devices. Your browser reads routes, maps and conversations by itself; nothing is uploaded. Any map program opens the GPX files, too.', '/files', 'Open files from your devices'),
    'maps': ('How do I get a map onto my device?',
             'Quickest on a computer: put the memory card into it, open the page Maps for your device in Chrome or Edge, and choose the card, your continent and your streets. They go straight onto the card. With another browser or a phone, save the files and copy them into the folder MESHABLE/MAPS. On the device itself, open Places and map, then Load missing maps: that takes longer, so stay near your router. Without the internet, another device gives you its maps: there, open Maps on the card, choose the map and Give it to someone, or ask them for it with a message (from v0.1.260). Map cards made for Meshtastic work, too.', '/maps', 'Maps for your device'),
    'off': ('How do I turn my device off?',
            'Open Screen, power, buttons, the last row of your contacts list (from v0.1.267), or hold BOOT for two seconds on a Pager. Choose Turn off and confirm. It saves everything first. A Pager turns on when you hold POWER for a second, or BOOT while its cable is in; a T-Deck Plus when you hold its trackball down.', '/docs/device#off', 'Turn it off and on'),
    'check': ('How do I find out what is broken on my device?',
              'Open Check this device in your contacts list, from v0.1.254 on, and choose Start the check. In two minutes it goes through sound, light, keys, touch, NFC and LoRa with you and names what does not work. The installer page shows the same list with Monitor USB and lets you copy it when you ask for help.', '/docs/device#check', 'Check your device'),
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
