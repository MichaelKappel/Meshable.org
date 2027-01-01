from dataclasses import dataclass

@dataclass(frozen=True, slots=True)
class Device:
    id: str
    manufacturer: str
    name: str
    platform: str
    radio: str
    status: str


FAMILIES = {'pager': {'wake': 'Tap any keyboard key or click the wheel to wake.',
           'intro': 'The first press only wakes the screen; press again to act. The Pager opens straight into '
                    'Meshable. The first start asks two things: your name and where you are. It then joins the '
                    'public Meshtastic channel over LoRa. The contacts list is home: channels and people, and below '
                    'them pairing, your network, the time, sound, and Device tools with everything that is not about '
                    'messages. The top row shows the time and the battery, with CHG while it charges. The bottom row '
                    'always names the keys that the screen uses. A lock beside a name means that only this person '
                    'can read what you write. Disconnect if startup fails or the device heats up.',
           'display': ['CAPS → Controls', 'ALT → Back', 'ALT+Enter → Confirm'],
           'control': ['↕ Turn', '● Click'],
           'keyboard': ['Q W E R T Y U I O P', 'A S D F G H J K L ↵', 'ALT Z X C V B N M ⌫'],
           'photo': 'https://wiki.lilygo.cc/products/t-lora-series/t-lora-pager/',
           'exercise': 'Press CAPS, turn the wheel to Screen off and click. Tap Space once to bring the '
                       'screen back.',
           'buttons': {'PWR · Start from fully off': 'On a charged battery with USB disconnected, hold the '
                                                     'side power button for about one second and release. '
                                                     'Keep the keyboard and wheel released during startup.',
                       'Wheel and Enter': 'Turn to move the highlight. Click the wheel or press Enter to '
                                          'choose the highlighted item.',
                       'CAPS and ALT': 'Tap ALT to go back. Hold ALT and press a second key for actions without a '
                                       'key of their own: ALT+Enter (or ALT and a wheel click) confirms, ALT+X '
                                       'discards, ALT+D removes or clears, ALT+S saves a draft, ALT+R resumes one, '
                                       'ALT+N changes the network view, ALT+E turns Energy Saver on or off, ALT+B the '
                                       'keyboard light, and ALT+Space turns the screen off. CAPS opens Controls in '
                                       'Device tools.',
                       'B · Contacts': 'In Device tools, B brings you back to your contacts. In the contacts list, P '
                                       'starts pairing with a Meshable device beside you.',
                       'Time': 'The installer page sets the clock over USB, and a clock chip keeps it. Time in the '
                               'contacts list has the time zone, 12 or 24 hours, and setting it by hand (from '
                               'v0.1.253).',
                       'Places and map': 'In the contacts list (from v0.1.255): where you are, where your people are, '
                                         'sharing your place, and maps, loaded with one press (from v0.1.259). On '
                                         'the map the wheel changes the scale, W, A, S, D move, N keeps the spot '
                                         'in the middle, L loads the streets there, and B changes between bright '
                                         'and dark. T is for the route you track and the way back (from v0.1.260).',
                       'Check this device': 'In the contacts list, below Time (from v0.1.254): what works and what '
                                            'does not, and a two-minute walk through sound, vibration, light, '
                                            'wheel, keys, NFC and LoRa.',
                       'Keyboard light': 'The keys are lit while the screen is on, except with Energy Saver. ALT+B '
                                         'turns the light off or on; so does Keyboard light in Device tools, '
                                         'Settings. The choice is kept.',
                       'Letters, symbols and capitals': 'While you type: hold ALT and press a key for the symbol '
                                                        'printed on it (ALT+Q is 1, ALT+V is ?), or hold Space a '
                                                        'moment and then the key. Tap CAPS for one capital, twice '
                                                        'for all capitals. Backspace removes a character.',
                       'Sound': 'The Pager chimes for a message, a pairing code and a talking channel. Sound in the '
                                'contacts list changes the volume; after 100% it is off. It also vibrates; '
                                'Vibration, below Sound, switches that.',
                       'RST, BOOT and POWER': 'The three buttons on the bottom edge, from the left. RST starts the '
                                              'Pager again at once. BOOT turns the screen off and on; held for 2 '
                                              'seconds it opens the page that turns the Pager off. POWER, held for a '
                                              'second, turns it on. It cannot turn it off (from v0.1.267).',
                       'Turn off': 'Screen, power, buttons, last in the contacts list, then Turn off (from '
                                   'v0.1.267). Everything is saved first. Hold POWER for a second to turn it '
                                   'on again, or BOOT while it is on its cable.',
                       'Screen off': 'The screen goes dark after 60 seconds of inactivity, or 15 seconds '
                                     'with Energy Saver. The Pager still receives and uses battery. It '
                                     'charges from USB at up to 640 mA.'},
           'help': 'Still dark? Hold POWER, then tap RST',
           'recovery': 'Connect USB-C power. If the Pager remains unresponsive, release the keyboard and '
                       'wheel and tap RST once. This restarts the device and clears temporary work. To '
                       'enter download mode, hold BOOT, tap RST, then release '
                       'BOOT. To return to Meshable, tap RST with BOOT released.',
           'warning': 'Experimental firmware. The LoRa radio transmits only after you choose where you are: your '
                      'messages, answers to others, what your device passes on for them, and your name every few '
                      'hours. Choose the region that matches your antenna. Charging is limited to 640 mA and '
                      '4.208 V; until the firmware starts, the charger uses its own defaults. Stay with the device '
                      'while it is on USB power, and disconnect it if it gets hot or does not start.',
           'after': 'Press RST with keys released. Meshable opens with a welcome screen: enter your name and '
                    'choose where you are. Turn the wheel to move and press to select. Green BT ON and LORA ON '
                    'chips on the Contacts screen mean both radios are working.'},
 'deck': {'wake': 'Press or roll the trackball, or tap a letter. A new message also lights the screen.',
          'intro': 'The first press only wakes the screen; press again to act. The T-Deck Plus opens on your '
                   'contacts. The first start asks two things: your name and where you are. The list starts with '
                   'channels and people; below them are pairing, your network, the time, sound and the keyboard '
                   'light. The row at the bottom shows which radios are on, and the time. An SD card carries an '
                   'identity of its own: put one in to use it. The screen goes dark after 60 seconds.',
          'display': ['Contacts', 'Notes (RAM only)'],
          'control': ['↕ Roll to move', '← Roll left: back', '● Press: choose'],
          'keyboard': ['Q W E R T Y U I O P', 'A S D F G H J K L', 'Z X C V B N M'],
          'photo': 'https://wiki.lilygo.cc/products/t-deck-series/t-deck-plus/',
          'exercise': 'Roll the trackball down to Notes (RAM only) and click. Type “hello” and press Enter, '
                      'then roll left to return to Contacts.',
          'buttons': {'Power switch': 'Slide to ON with the trackball released. OFF cuts the power at once, '
                                      'without USB. Choose Turn off on the screen first, then everything is '
                                      'saved.',
                      'Turn off': 'Screen, power, buttons, last in the contacts list, then Turn off (from '
                                  'v0.1.267). Everything is saved first. Hold the trackball down for a second '
                                  'to turn it on again.',
                      'Trackball': 'Roll up or down to move the highlight, roll right or click to choose, '
                                   'roll left to go back. In notes, a click switches between your draft and '
                                   'saved note. On the screen, tap a row to highlight it and tap it again '
                                   'to choose it; swipe to scroll.',
                      'Time': 'The installer page sets the clock over USB, or the GPS receiver once it sees the '
                              'sky. Time in the contacts list has '
                              'the time zone, 12 or 24 hours, and setting it by hand (from v0.1.253).',
                      'Places and map': 'In the contacts list (from v0.1.255): where you are, where your people are, '
                                        'sharing your place, and maps, loaded with one press (from v0.1.259). The '
                                        'trackball or a finger moves the map; N keeps the spot in the middle, L '
                                        'loads the streets there, and B changes between bright and dark. T is for '
                                        'the route you track and the way back (from v0.1.260).',
                      'Check this device': 'In the contacts list, below Time (from v0.1.254): what works and what '
                                           'does not, and a two-minute walk through sound, light, trackball, keys, '
                                           'touch and LoRa.',
                      'Keyboard light': 'The keys are lit while the screen is on. Turn '
                                        'keyboard light off, near the end of the contacts list, turns it off; the '
                                        'choice is kept. If the keys stay dark, the keyboard may have older '
                                        'software of its own without this command.',
                      'Sound': 'The T-Deck Plus chimes for a message, a pairing code and a '
                               'talking channel. Sound in the contacts list changes the volume; after 100% it is off.',
                      'Keyboard and Backspace': 'Type printable characters to edit your draft. Backspace '
                                                'deletes the last draft character.',
                      'Enter': 'Send a message, accept a pairing code, or in notes save a nonempty draft in '
                               'memory. Only one note is kept.'},
          'help': 'Still dark? Check the switch and trackball',
          'recovery': 'Check that the switch is on and the trackball is free. Connect USB-C. Holding the '
                      'center button while connecting USB can start download mode. Release it and tap RST to '
                      'restart. A restart clears RAM-only notes.',
          'warning': 'Experimental firmware. The LoRa radio transmits only after you choose where you are: your messages, '
                     'answers to others, what your device passes on for them, and your name every few hours. Choose the '
                     'region that matches your antenna. On the screen, tap a row to highlight it and tap it again to '
                     'choose it; swipe to scroll. Your place is sent only to people you choose.',
          'after': 'Release the trackball and press RST. Contacts opens first (a welcome screen the first '
                   'time): choose Pair a nearby device to pair, or roll down to Notes (RAM only). Restarting clears RAM-only notes '
                   'and, without an SD card, your messages.'}}

# Device versions (owner policy, 2026-12-18): every known version of a supported
# device is published. Each says whether it is Verified (a physical test was
# reported, listing exactly what was checked) or Unverified (nobody has
# reported it yet). Users report results on GitHub; verification records are
# added here only from those reports. "build" selects the firmware image.
# Stable public keys preserve existing bookmarks. Only entries with a target
# enter the installer; a guide-only variant omits target and confirmation.
REPOSITORY = 'https://github.com/MichaelKappel/Meshable.org'
REPORT_URL = REPOSITORY + '/issues/new?template=device-report.yml'
TESTER_URL = REPOSITORY + '/issues/new?template=beta-tester.yml'
BUILDS = {'pager': 'Pager build (Meshtastic LoRa on LR1121 or SX1262, NFC tags, Bluetooth contacts)', 'deck': 'T-Deck build (Meshtastic LoRa on SX1262, Bluetooth contacts)'}
STATUS_LABELS = {'verified': 'Verified', 'unverified': 'Unverified'}

_PAGER_SAME_BOARD = ('Same Pager board and pin map as the LR1121 version; only the LoRa radio module differs. '
                     'When you set up LoRa, the Pager build asks the radio chip what it is once and continues '
                     'only for an LR1121 or an SX1262; any other module is powered down again and the top row '
                     'shows LORA ERROR. It never transmits on such a module. Bluetooth and NFC use other chips.')
_PAGER_SX1262 = ('Same Pager board and pin map as the LR1121 version. From v0.1.217 the Pager build finds the '
                 'SX1262 when you set up LoRa and joins Meshtastic on it (experimental, not yet tested on this '
                 'version). Choose the region that matches your antenna: 433, 868, 915 or 920 MHz. The SX1262 has '
                 'no 2.4 GHz, so that region is not offered.')
_DECK_SAME_BOARD = ('Same T-Deck Plus board and SX1262 radio; choose the region that matches your '
                    'antenna and frequency. The GPS module (u-blox MIA-M10Q or L76K) gives the time and your place.')


def _pager(key, radio, detail, **extra):
    target = '/install' if key == 'pager' else '/install?device=' + key
    return dict(family='pager', build='pager', manufacturer='LILYGO', model='T-LoRa Pager',
                variant=radio, id='lilygo-tlora-pager-' + radio.lower(), radio=detail,
                platform='ESP32-S3', target=target, practice=True,
                confirmation=f'My device is the LILYGO T-LoRa Pager with the {radio} radio.', **extra)


def _deck(key, model, variant, device_id, radio, note, confirmation, **extra):
    target = '/install?device=' + key
    return dict(family='deck', build='deck', manufacturer='LILYGO', model=model, variant=variant,
                id=device_id, radio=radio, platform='ESP32-S3', target=target,
                recovery_url='/recovery#deck', note=note, confirmation=confirmation,
                **{'status': 'unverified', **extra})


VARIANTS = {
    'pager': _pager('pager', 'LR1121', 'LR1121 (Sub-GHz + 2.4 GHz)', status='verified',
                    verified=(('installing from this website', '0.1.262'), ('starting', '0.1.262'),
                              ('an update that kept contacts and settings', '0.1.262'),
                              ('taking the time over USB', '0.1.262'),
                              ('battery percentage', '0.1.262'), ('starting the LR1121 radio', '0.1.262'),
                              ('typing and a private message each way over Bluetooth', '0.1.236'),
                              ('the screen', '0.1.243')),
                    verified_on='2026-12-30', verified_by='project owner',
                    note='With v0.1.262 and a nearly empty battery its picture stopped soon after the start; '
                         'v0.1.263 has a repair that nobody has tried yet.'),
    'pager-sx1262': _pager('pager-sx1262', 'SX1262', 'SX1262 (433, 868, 915 or 920 MHz)',
                           status='unverified', note=_PAGER_SX1262),
    'pager-sx1280': _pager('pager-sx1280', 'SX1280', 'SX1280 (2.4 GHz)',
                           status='unverified', note=_PAGER_SAME_BOARD),
    'pager-cc1101': _pager('pager-cc1101', 'CC1101', 'CC1101 (Sub-GHz FSK/OOK)',
                           status='unverified', note=_PAGER_SAME_BOARD),
    'pager-si4432': _pager('pager-si4432', 'SI4432', 'SI4432 (Sub-GHz ISM)',
                           status='unverified', note=_PAGER_SAME_BOARD),
    'deck': _deck('deck', 'T-Deck Plus', '915 MHz', 'lilygo-t-deck-plus-915', 'SX1262 915 MHz',
                  'The project owner installs and runs experimental builds on this version.',
                  'I have the LILYGO T-Deck Plus 915 MHz, not a Pager, T-Deck Pro or T-Deck Max.',
                  # GitHub issue 2 ("Started and works") and what the owner saw.
                  status='verified',
                  verified=(('installing from this website', '0.1.262'), ('starting', '0.1.262'),
                            ('an update that kept contacts and settings', '0.1.262'),
                            ('screen, keyboard and touch', '0.1.262'), ('an identity on a memory card', '0.1.262'),
                            ('an answer from the GPS receiver', '0.1.262'), ('finding Wi-Fi networks', '0.1.262'),
                            ('a private message each way over Bluetooth', '0.1.236')),
                  verified_on='2026-12-30', verified_by='project owner'),
    'deck-868': _deck('deck-868', 'T-Deck Plus', '868 MHz', 'lilygo-t-deck-plus-868', 'SX1262 868 MHz',
                      _DECK_SAME_BOARD,
                      'I have the LILYGO T-Deck Plus 868 MHz, not a Pager, T-Deck Pro or T-Deck Max.'),
    'deck-433': _deck('deck-433', 'T-Deck Plus', '433 MHz', 'lilygo-t-deck-plus-433', 'SX1262 433 MHz',
                      _DECK_SAME_BOARD,
                      'I have the LILYGO T-Deck Plus 433 MHz, not a Pager, T-Deck Pro or T-Deck Max.'),
    'tdeck': dict(_deck('tdeck', 'T-Deck', 'Original (no GPS)', 'lilygo-t-deck', 'SX1262',
                        'Earlier T-Deck without GPS or touchscreen. It shares the keyboard, trackball, '
                        'display and power pins used by the T-Deck build, which is untested on it.',
                        'I have the original LILYGO T-Deck (no GPS), not a T-Deck Plus, Pro or Max.'),
                  instructions={'warning': 'Unverified on the original T-Deck. The T-Deck build uses only '
                                           'the keyboard, trackball, display, backlight, the ESP32-S3 '
                                           'Bluetooth radio and, once a region is chosen, the SX1262 LoRa radio on the same pins. Report your result.'}),
}


def checked_text(item):
    """What was seen on a real device, grouped by the version it was seen with."""
    by_version = {}
    for what, version in item.get('verified', ()):
        by_version.setdefault(version, []).append(what)
    newest = sorted(by_version, key=lambda v: tuple(map(int, v.split('.'))), reverse=True)
    return '; '.join(f"{', '.join(by_version[v])} (v{v})" for v in newest)


def verification_text(item):
    """One plain sentence for pages and the installer."""
    if item.get('status') == 'verified':
        return (f"Seen on a real device by the {item['verified_by']}: {checked_text(item)}. "
                f"Last report {item['verified_on']}. What came later has only been tested on a computer.")
    return ('Unverified: nobody has reported this version yet. ' + item.get('note', '') +
            ' Download mode recovery always remains available.')


def profile(key):
    variant = VARIANTS[key]
    family = FAMILIES[variant['family']]
    overrides = variant.get('instructions', {})
    buttons = {**family['buttons'], **overrides.get('buttons', {})}
    item = {**family, **overrides, **variant, 'buttons': buttons,
            'title': ' '.join(variant[k] for k in ('manufacturer', 'model', 'variant'))}
    item.pop('instructions', None)
    item['status'] = variant.get('status', 'unverified')
    item['status_label'] = STATUS_LABELS[item['status']]
    item['verification'] = verification_text(item)
    item['build_label'] = BUILDS.get(variant.get('build', ''), 'No build')
    item['report_url'] = REPORT_URL
    item['tester_url'] = TESTER_URL
    return item
