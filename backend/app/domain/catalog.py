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
           'intro': 'Release the button, then press again to act. With firmware v0.1.203 you can also turn '
                    'the wheel one notch to wake without moving the selection. If the screen lights for only '
                    'a second on USB, that is outside the normal timeout; report it. From v0.1.211 the top row '
                    'shows CHARGING, CHARGED or ON BATTERY. From v0.1.213 it also shows BT OFF, BT ON or how many '
                    'Bluetooth messages are new. From v0.1.214 Bluetooth contacts use one larger text size (8 rows); '
                    'turn the wheel to scroll when a screen holds more. From v0.1.215 press B to set up '
                    'messaging: your name and where you are. The Pager then joins the public Meshtastic '
                    'channel over LoRa, and NFC join tags add a network and a contact in one tap (experimental, '
                    'not yet tested on hardware). From v0.1.218 the Pager opens straight into Meshable with '
                    'colour-coded screens; the older Home screen is the Device tools item, and B there brings '
                    'you back. From v0.1.221 hold ALT and press a second key for the steps that had no key: '
                    'ALT+Enter confirms, ALT+X discards, ALT+D removes. Each screen shows the key it needs. '
                    'From v0.1.222 direct Meshtastic messages are private (a lock shows in the chat) and work '
                    'with current Meshtastic devices. '
                    'Disconnect if startup fails or the device heats up.',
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
                       'CAPS and ALT': 'CAPS opens Controls. Tap ALT to go back. Hold ALT and press a '
                                       'second key for actions without a key of their own: ALT+Enter (or ALT '
                                       'and a wheel click) confirms, ALT+X discards, ALT+D removes or clears, '
                                       'ALT+S saves a draft, ALT+R resumes one, ALT+N changes the network '
                                       'view, ALT+E turns Energy Saver on or off, ALT+B the keyboard light '
                                       '(from v0.1.245) and ALT+Space turns the screen off. The bottom row of each screen names the keys it uses.',
                       'B · Contacts': 'Meshable opens first (from v0.1.218). The first time it asks '
                                       'your name and where you are. Then message people over Meshtastic '
                                       'LoRa or Bluetooth, tap an NFC join tag, or pair with a nearby '
                                       'Meshable device (P starts pairing). Device tools in the list opens '
                                       'the older Home screen; press B there to come back.',
                       'Keyboard light': 'From v0.1.245 the keys are lit while the screen is on, except '
                                         'with Energy Saver. ALT+B turns the light off or on; so does '
                                         'Keyboard light in Device tools, Settings. The choice is kept.',
                       'Letters, symbols and capitals': 'From v0.1.246, while you type: hold ALT and press a '
                                                        'key for the symbol printed on it (ALT+Q is 1, ALT+V '
                                                        'is ?), or hold Space a moment and then the key. Tap '
                                                        'CAPS for one capital, twice for all capitals. '
                                                        'Backspace removes a character.',
                       'Sound': 'From v0.1.246 the Pager chimes for a message, a pairing code and a talking '
                                'channel. Sound in the contacts list changes the volume; after 100% it is off. It '
                                'also vibrates; Vibration, below Sound, switches that.',
                       'Screen off': 'The screen goes dark after 60 seconds of inactivity, or 15 seconds '
                                     'with Energy Saver. The Pager still uses battery. This preview has no '
                                     'full shutdown command. From v0.1.211 it charges from USB at up '
                                     'to 640 mA.'},
           'help': 'Still dark? Check power, RESET and BOOT',
           'recovery': 'Connect USB-C power. If the Pager remains unresponsive, release the keyboard and '
                       'wheel and tap RESET once. This restarts the device and clears temporary work. BOOT '
                       'is for recovery only. To enter download mode, hold BOOT, tap RESET, then release '
                       'BOOT. To return to Meshable, tap RESET with BOOT released.',
           'warning': 'Experimental firmware. Charging is limited to 640 mA and 4.208 V. The LoRa radio '
                      'transmits only after you choose where you are, and only to send your messages, '
                      'acknowledge messages to you and announce your name every three hours. The NFC reader '
                      'is powered only while reading or writing a tag. Bluetooth starts once after setup to '
                      'create this device\'s ID (LoRa needs it) and otherwise only when you turn it on; you can '
                      'turn it off in Contacts. The charger uses its own defaults until the firmware starts. Use supervised USB '
                      'power and disconnect on unexpected heat or startup failure.',
           'after': 'Press RESET with keys released. Meshable opens with a welcome screen: enter your name and '
                    'choose where you are. Turn the wheel to move and press to select. Green BT ON and LORA ON '
                    'chips on the Contacts screen mean both radios are working.'},
 'deck': {'wake': 'Press or roll the trackball, or tap a letter. A new message also lights the screen.',
          'intro': 'From v0.1.213 the T-Deck Plus opens on contacts; RAM notes are the last item in '
                   'the list. From v0.1.218 it uses a clearer 8x16 font and colour-coded screens. From v0.1.236 an SD card carries an identity '
                   'of its own: put one in to use it. The backlight turns off after 60 seconds. The first click, '
                   'roll or character wakes the screen and is not acted on.',
          'display': ['Contacts', 'Notes (RAM only)'],
          'control': ['↕ Roll to move', '← Roll left: back', '● Press: choose'],
          'keyboard': ['Q W E R T Y U I O P', 'A S D F G H J K L', 'Z X C V B N M'],
          'photo': 'https://wiki.lilygo.cc/products/t-deck-series/t-deck-plus/',
          'exercise': 'Roll the trackball down to Notes (RAM only) and click. Type “hello” and press Enter, '
                      'then roll left to return to Contacts.',
          'buttons': {'Power switch': 'Slide to ON with the trackball released. To power down, unplug USB '
                                      'and slide to OFF. Power loss clears RAM-only work.',
                      'Trackball': 'Roll up or down to move the highlight, roll right or click to choose, '
                                   'roll left to go back. In notes, a click switches between your draft and '
                                   'saved note. On the screen, tap a row to highlight it and tap it again '
                                   'to choose it; swipe to scroll.',
                      'Keyboard light': 'From v0.1.245 the keys are lit while the screen is on. Turn '
                                        'keyboard light off, last in the contacts list, turns it off; the '
                                        'choice is kept. If the keys stay dark, the keyboard may have older '
                                        'software of its own without this command.',
                      'Sound': 'From v0.1.246 the T-Deck Plus chimes for a message, a pairing code and a '
                               'talking channel. Sound in the contacts list changes the volume; after 100% it is off.',
                      'Keyboard and Backspace': 'Type printable characters to edit your draft. Backspace '
                                                'deletes the last draft character.',
                      'Enter': 'Send a message, accept a pairing code, or in notes save a nonempty draft in '
                               'memory. Only one note is kept. GNSS is inactive. Bluetooth starts once after '
                               'setup to create this device\'s ID (LoRa needs it); you can turn it off in Contacts.'},
          'help': 'Still dark? Check the switch and trackball',
          'recovery': 'Check that the switch is on and the trackball is free. Connect USB-C. Holding the '
                      'center button while connecting USB can start download mode. Release it and tap RST to '
                      'restart. A restart clears RAM-only notes.',
          'warning': 'Experimental firmware. The LoRa radio transmits only after you choose where you are: your messages, '
                     'answers to others, what your device passes on for them, and your name every few hours. Choose the '
                     'region that matches your antenna. On the screen, tap a row to highlight it and tap it again to '
                     'choose it; swipe to scroll. GNSS is not used.',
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
                    'antenna and frequency. The GNSS module (u-blox MIA-M10Q or L76K) is not used by this preview.')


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
                    verified=(('installing from this website', '0.1.243'), ('starting', '0.1.243'),
                              ('battery percentage', '0.1.243'),
                              ('typing and a private message each way over Bluetooth', '0.1.236'),
                              ('an update that kept contacts and settings', '0.1.228'),
                              ('the screen', '0.1.228'), ('finding the LR1121 radio', '0.1.228')),
                    verified_on='2026-12-23', verified_by='project owner',
                    note='The project owner installs and runs experimental builds on this version.'),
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
                  verified=(('installing from this website', '0.1.236'), ('starting', '0.1.236'),
                            ('screen, keyboard and touch', '0.1.236'),
                            ('a private message each way over Bluetooth', '0.1.236')),
                  verified_on='2026-12-23', verified_by='project owner'),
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
