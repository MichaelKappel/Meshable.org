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
                    'a second on USB, that is outside the normal timeout. Disconnect if startup fails or the '
                    'device heats up. USB power does not guarantee charging.',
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
                       'Letters, Space and Backspace': 'Type lowercase letters and spaces in editable '
                                                       'fields. Backspace removes a character. Full symbol '
                                                       'and modifier support is pending.',
                       'Screen off': 'The screen goes dark after 60 seconds of inactivity, or 15 seconds '
                                     'with Energy Saver. The Pager still uses battery. This preview has no '
                                     'full shutdown command and disables battery charging during operation.'},
           'help': 'Still dark? Check power, RESET and BOOT',
           'recovery': 'Connect USB-C power. If the Pager remains unresponsive, release the keyboard and '
                       'wheel and tap RESET once. This restarts the device and clears temporary work. BOOT '
                       'is for recovery only. To enter download mode, hold BOOT, tap RESET, then release '
                       'BOOT. To return to Meshable, tap RESET with BOOT released.',
           'warning': 'An owner reported a successful install and later a one-second display on USB with no '
                      'battery startup. The cause is unresolved. Software attempts to disable charging after '
                      'startup. Hardware defaults before initialization or after charger reset may differ. '
                      'Use supervised USB power and disconnect on unexpected heat or startup failure.',
           'after': 'Press RESET with keys released. Look for RF OFF. Turn the wheel to navigate and press '
                    'to select.'},
 'deck': {'wake': 'Press the trackball straight down or tap a letter.',
          'intro': 'With firmware v0.1.203, the backlight turns off after 60 seconds. The first click or '
                   'character wakes the screen and leaves your note unchanged.',
          'display': ['Offline notes', 'Enter → Save'],
          'control': ['● Press center'],
          'keyboard': ['Q W E R T Y U I O P', 'A S D F G H J K L', 'Z X C V B N M'],
          'photo': 'https://wiki.lilygo.cc/products/t-deck-series/t-deck-plus/',
          'exercise': 'Type “hello” and press Enter. Read your note, then click the trackball to return to '
                      'the editor.',
          'buttons': {'Power switch': 'Slide to ON with the trackball released. To power down, unplug USB '
                                      'and slide to OFF. Power loss clears RAM-only work.',
                      'Trackball click': 'Switch between your draft and saved note. Rolling the ball and '
                                         'tapping the display have no action in this preview.',
                      'Keyboard and Backspace': 'Type printable characters to edit your draft. Backspace '
                                                'deletes the last draft character.',
                      'Enter': 'Save a nonempty draft in memory, replacing the previous note and clearing '
                               'the draft. Only one note is kept. Radio and GNSS features are inactive.'},
          'help': 'Still dark? Check the switch and trackball',
          'recovery': 'Check that the switch is on and the trackball is free. Connect USB-C. Holding the '
                      'center button while connecting USB can start download mode. Release it and tap RST to '
                      'restart. A restart clears RAM-only notes.',
          'warning': 'This build has not been tested on physical T-Deck Plus hardware. Touch and GNSS are '
                     'inactive.',
          'after': 'Release the trackball and press RST. Type a draft, press Enter to save in RAM and click '
                   'the trackball to switch views. Restarting clears RAM-only notes.'}}

# Stable public keys also preserve existing bookmarks. Only explicit build targets
# enter the installer. A guide-only variant can omit target and confirmation.
VARIANTS = {
    'pager': dict(family='pager', manufacturer='LILYGO', model='T-LoRa Pager', variant='LR1121',
                  id='lilygo-tlora-pager-lr1121', radio='LR1121', platform='ESP32-S3',
                  target='/install', practice=True, confirmation='My device is the LR1121 Pager variant, not the SX1262.'),
    'deck': dict(family='deck', manufacturer='LILYGO', model='T-Deck Plus', variant='915 MHz · u-blox',
                 id='lilygo-t-deck-plus-915', radio='LoRa 915 MHz', platform='ESP32-S3',
                 target='/install?device=deck', recovery_url='/recovery#deck', confirmation='I have the LILYGO T-Deck Plus 915 MHz u-blox model, not a Pager, Pro or Max.'),
}


def profile(key):
    variant = VARIANTS[key]
    family = FAMILIES[variant['family']]
    overrides = variant.get('instructions', {})
    buttons = {**family['buttons'], **overrides.get('buttons', {})}
    return {**family, **overrides, **variant, 'buttons': buttons,
            'title': ' '.join(variant[k] for k in ('manufacturer', 'model', 'variant'))}
