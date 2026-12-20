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
                    'not yet tested on hardware). Disconnect if startup fails or the device heats up.',
           'display': ['CAPS → Controls', 'ALT → Back'],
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
                       'CAPS and ALT': 'CAPS opens Controls. ALT goes back. These keys have special roles in '
                                       'this preview.',
                       'B · Contacts': 'On the Home screen, press B for contacts. The first time it asks '
                                       'your name and where you are. Then message people over Meshtastic '
                                       'LoRa or Bluetooth, tap an NFC join tag, or pair with a nearby '
                                       'Meshable device (P starts pairing). Bluetooth starts off until '
                                       'you use it.',
                       'Letters, Space and Backspace': 'Type lowercase letters and spaces in editable '
                                                       'fields. Backspace removes a character. Full symbol '
                                                       'and modifier support is pending.',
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
                      'is powered only while reading or writing a tag. Bluetooth runs only after you turn it '
                      'on. The charger uses its own defaults until the firmware starts. Use supervised USB '
                      'power and disconnect on unexpected heat or startup failure.',
           'after': 'Press RESET with keys released. Look for BT OFF and LORA SET UP in the top row. Turn the '
                    'wheel to navigate and press to select. Press B to set up messaging.'},
 'deck': {'wake': 'Press or roll the trackball, or tap a letter. A new message also lights the screen.',
          'intro': 'From v0.1.213 the T-Deck Plus opens on Bluetooth contacts; RAM notes are the last item in '
                   'the list. From v0.1.214 an SD card without a profile adds Set up SD card to that list '
                   'instead of needing a long press. The backlight turns off after 60 seconds. The first click, '
                   'roll or character wakes the screen and is not acted on.',
          'display': ['Bluetooth contacts', 'Notes (RAM only)'],
          'control': ['↕ Roll to move', '← Roll left: back', '● Press: choose'],
          'keyboard': ['Q W E R T Y U I O P', 'A S D F G H J K L', 'Z X C V B N M'],
          'photo': 'https://wiki.lilygo.cc/products/t-deck-series/t-deck-plus/',
          'exercise': 'Roll the trackball down to Notes (RAM only) and click. Type “hello” and press Enter, '
                      'then roll left to return to Bluetooth contacts.',
          'buttons': {'Power switch': 'Slide to ON with the trackball released. To power down, unplug USB '
                                      'and slide to OFF. Power loss clears RAM-only work.',
                      'Trackball': 'Roll up or down to move the highlight, roll right or click to choose, '
                                   'roll left to go back. In notes, a click switches between your draft and '
                                   'saved note. Tapping the display has no action in this preview.',
                      'Keyboard and Backspace': 'Type printable characters to edit your draft. Backspace '
                                                'deletes the last draft character.',
                      'Enter': 'Send a message, accept a pairing code, or in notes save a nonempty draft in '
                               'memory. Only one note is kept. LoRa and GNSS are inactive; Bluetooth runs only '
                               'after you turn it on.'},
          'help': 'Still dark? Check the switch and trackball',
          'recovery': 'Check that the switch is on and the trackball is free. Connect USB-C. Holding the '
                      'center button while connecting USB can start download mode. Release it and tap RST to '
                      'restart. A restart clears RAM-only notes.',
          'warning': 'This build has not been tested on physical T-Deck Plus hardware. Meshtastic LoRa on the '
                     'SX1262 is experimental and off until you choose a region; touch and GNSS are inactive.',
          'after': 'Release the trackball and press RST. Bluetooth contacts opens first: choose + Pair a '
                   'nearby device to pair, or roll down to Notes (RAM only). Restarting clears RAM-only notes '
                   'and message history.'}}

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
BUILDS = {'pager': 'Pager build (Meshtastic LoRa on LR1121, NFC tags, Bluetooth contacts)', 'deck': 'T-Deck build (Meshtastic LoRa on SX1262, Bluetooth contacts)'}
STATUS_LABELS = {'verified': 'Verified', 'unverified': 'Unverified'}

_PAGER_SAME_BOARD = ('Same Pager board and pin map as the LR1121 version; only the LoRa radio module differs. '
                     'When you set up LoRa, the Pager build asks the radio chip what it is once and continues '
                     'only for an LR1121; any other module is powered down again and the top row shows '
                     'LORA ERROR. It never transmits on this version. Bluetooth and NFC use other chips.')
_DECK_SAME_BOARD = ('Same T-Deck Plus board and SX1262 radio; choose the region that matches your '
                    'antenna and frequency. The GNSS module (u-blox MIA-M10Q or L76K) is not used by this preview.')


def _pager(key, radio, detail, **extra):
    target = '/install' if key == 'pager' else '/install?device=' + key
    return dict(family='pager', build='pager', manufacturer='LILYGO', model='T-LoRa Pager',
                variant=radio, id='lilygo-tlora-pager-' + radio.lower(), radio=detail,
                platform='ESP32-S3', target=target, practice=True,
                confirmation=f'My device is the LILYGO T-LoRa Pager with the {radio} radio.', **extra)


def _deck(key, model, variant, device_id, radio, note, confirmation):
    target = '/install?device=' + key
    return dict(family='deck', build='deck', manufacturer='LILYGO', model=model, variant=variant,
                id=device_id, radio=radio, platform='ESP32-S3', target=target,
                recovery_url='/recovery#deck', status='unverified', note=note,
                confirmation=confirmation)


VARIANTS = {
    'pager': _pager('pager', 'LR1121', 'LR1121 (Sub-GHz + 2.4 GHz)', status='verified',
                    verified=('Web install', 'Boot and display', 'Charging status', 'microSD profile menu'),
                    verified_in='0.1.211', verified_on='2026-12-18', verified_by='project owner',
                    note='The project owner installs and runs each experimental build on this version.'),
    'pager-sx1262': _pager('pager-sx1262', 'SX1262', 'SX1262 (433, 868, 915 or 920 MHz)',
                           status='unverified', note=_PAGER_SAME_BOARD),
    'pager-sx1280': _pager('pager-sx1280', 'SX1280', 'SX1280 (2.4 GHz)',
                           status='unverified', note=_PAGER_SAME_BOARD),
    'pager-cc1101': _pager('pager-cc1101', 'CC1101', 'CC1101 (Sub-GHz FSK/OOK)',
                           status='unverified', note=_PAGER_SAME_BOARD),
    'pager-si4432': _pager('pager-si4432', 'SI4432', 'SI4432 (Sub-GHz ISM)',
                           status='unverified', note=_PAGER_SAME_BOARD),
    'deck': _deck('deck', 'T-Deck Plus', '915 MHz', 'lilygo-t-deck-plus-915', 'SX1262 915 MHz',
                  'The build was made on this version; no physical test has been reported yet. ' + _DECK_SAME_BOARD,
                  'I have the LILYGO T-Deck Plus 915 MHz, not a Pager, T-Deck Pro or T-Deck Max.'),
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


def verification_text(item):
    """One plain sentence for pages and the installer."""
    if item.get('status') == 'verified':
        return (f"Verified on this version: {', '.join(item['verified'])} "
                f"(v{item['verified_in']}, {item['verified_on']}, {item['verified_by']}).")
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
