"""Public, curated capability evidence; never an installation authorization."""
from dataclasses import dataclass


@dataclass(frozen=True)
class Capability:
    id: str
    title: str
    maturity: str
    evidence: str
    next_step: str
    guide: str
    contribution: str


# How far a part has come says what was seen, not how much of it is done.
CAPABILITIES = (
    Capability('messaging', 'Contacts and messages', 'seen',
               'Pairing by comparing a code, and private messages both ways between a Pager and a T-Deck Plus over Bluetooth, have '
               'worked on real devices with v0.1.236. What came later has passed its tests on a computer: one entry per person, '
               'conversations kept on a microSD card, the time of every message, deleting a conversation.',
               'A message each way with the newest version, and a restart with a card in: are the messages still there?', '/docs/device#messages',
               'Pair two devices, write each way, and tell us what you saw.'),
    Capability('controls', 'Screen, keys and touch', 'seen',
               'Screen, keyboard and battery percentage work on the Pager; screen, keyboard and touch on the T-Deck Plus. Since then a '
               'first tap only highlights, the keys are lit, and the Pager types every symbol printed on it. These have not been '
               'reported from a device.',
               'Go through Check this device once: it tries keys, light and touch and names what is wrong.', '/docs/device#keys',
               'Tell us which key gives a wrong sign, or where a tap lands beside your finger.'),
    Capability('board', 'Starting, power and charging', 'seen',
               'Builds from this website start and run on a T-LoRa Pager with the LR1121 radio and on a T-Deck Plus. One open problem: '
               'at 8% battery the Pager restarted by itself, most likely because the voltage dropped. Since v0.1.245 it says why it '
               'started, and leaves LoRa off after three such restarts in a row. Charging has not been measured or certified.',
               'The start reason from a Pager above 30% battery, and a look at the power and charging circuit by someone who knows it.', '/devices',
               'Send the first lines of the boot log, above all when the device restarts by itself.'),
    Capability('native-build', 'Building the firmware', 'seen',
               'This website compiles each version twice on its own server, compares both results and inspects them, then offers them on '
               'the installer page. Devices run such builds. A build is not a release approval: it says nothing about range, charging or '
               'recovery.',
               'A second person who builds the same version elsewhere and gets the same files.', '/build-readiness',
               'Build a version yourself and tell us on which system it worked, or where it stopped.'),
    Capability('updating', 'Updating without losing anything', 'host-tested',
               'Both devices were updated to v0.1.262 with contacts and settings kept. The installer looks at the device first, '
               'refuses the wrong board, and has the chip prove that saved data did not change. The new version goes beside the '
               'old one, which comes back if the new one does not run well. That return was tested with the real start program '
               'of the chip in an emulator, pulled cables included, not on a device.',
               'With the next version, pull the cable while it is written: does the old version start again?', '/docs/device#update',
               'Send the install log of a T-Deck Plus or another board version.'),
    Capability('device-check', 'The device checks itself', 'host-tested',
               'From v0.1.254: every part with one word, a two-minute walk through what only a person can tell, and the same list on '
               'the installer page to copy. Tested on simulated devices that hear, shake, blink, type and tap. The list has come from both devices; the walk was not tried on a device yet.',
               'Go through it once on each device and copy the report.', '/docs/device#check',
               'Go through the check and send the report, also when everything works.'),
    Capability('places', 'Places, the way back, meeting points and maps', 'host-tested',
               'You choose who sees your place, how exactly and how long, and the way you walk; your home can stay hidden. Maps are on '
               'a memory card: from a computer, from another device, or loaded with one press. A device leads you back the way '
               'you came. Tested with simulated receivers, cards and networks. On a T-Deck Plus the receiver answered, and '
               'loading a map broke off (v0.1.267); nothing else was tried on a device yet.',
               'Under the open sky, open Places and map: does it find you within two minutes? Then Load missing maps: do the streets come? Then Track my route on a short walk, and Take me back.',
               '/docs/device#places', 'Tell us whether the receiver answers, how long the maps took, how your streets look, and whether you were led back.'),
    Capability('trackers', 'A T1000-E as a tracker', 'host-tested',
               'A SenseCAP T1000-E for Meshtastic tells its place, and only what is new of its path, to the devices it is paired '
               'with; it sends later what it could not send, rings when you want, and calls when it is moved, leaves its circle or '
               'needs help. Two real ones were paired and sent their path; nothing else of it was seen on a device yet.',
               'Copy the file onto one T1000-E, pair it, take it out of reach and back, and let it ring.', '/tracker',
               'Tell us which step went wrong or whether its path came, and how long the battery lasted.'),
    Capability('radio', 'Meshtastic and MeshCore over LoRa', 'unvalidated',
               'The LR1121 and SX1262 radios speak Meshtastic or MeshCore, one network at a time. Every byte is compared with the '
               'official Meshtastic classes and with MeshCore\'s own code, and whole simulated devices write to each other. It is '
               'untested on air: no message between two devices by LoRa alone, or with other people\'s devices, has been reported. The '
               'Pager\'s radio chip was found and started on a real device; sending is untested on hardware.',
               'Two devices with Bluetooth off, then one Meshtastic and one MeshCore device of somebody else; then range.', '/docs/private-networks#lora',
               'Try the LoRa step of Check this device with a second device near, and tell us whether it answered.'),
    Capability('private-networks', 'Private networks and proven deliveries', 'host-tested',
               'A Meshtastic network only for people you invite, with tamper protection if you want it; private channels on MeshCore; '
               'invitations that only one person can read; green marks only for receipts nobody else could have made. Simulated '
               'devices invite, join, leave and write with Bluetooth off. Not tried on a device yet.',
               'An invitation from one device to the other, with Bluetooth off.', '/docs/private-networks',
               'Tell us whether an invitation arrived over LoRa, and which mark you saw.'),
    Capability('passing-on', 'Passing messages on', 'host-tested',
               'A device sends on what it hears, so people out of each other\'s range reach one another: on Meshtastic by the rules of its '
               'version 2.8.4, on MeshCore only on frequencies for groups without a repeater. Show the way lists the devices a message '
               'travels over. Tested with up to nine simulated radios whose signals take time, collide and get lost. Not tried on a '
               'device yet.',
               'Three devices in a row, the outer two out of range of each other; then Show the way.', '/docs/private-networks#farther',
               'Tell us whether a message crossed a third device, and what Show the way listed.'),
    Capability('sound', 'Sounds and vibration', 'host-tested',
               'Chimes for messages, pairing codes, channels and the countdown on both devices, vibration on the Pager, and a volume that '
               'stays over a restart. The sound chip gets the same commands as from LilyGO\'s own driver; a fault leaves the speaker '
               'off. Nobody has heard or felt it on a device yet.',
               'Hear the chime and feel the vibration in Check this device.', '/docs/device#sounds',
               'Tell us whether it is loud enough and clear.'),
    Capability('storage', 'Identities and messages on microSD', 'host-tested',
               'A card holds a whole person: name, contacts, keys, network and the last 48 messages, in two copies. A card that cannot '
               'be read is left as it is. Tested with cards that are pulled out, damaged, full or written by older versions. Not '
               'tried on a device yet.',
               'Put in a blank FAT32 card, write a few messages, restart, then move the card to the other device.', '/docs/device#cards',
               'Tell us the make and size of a card that works, or does not.'),
    Capability('security', 'Encryption and keys', 'host-tested',
               'Private messages are encrypted the way Meshtastic and MeshCore do it, checked against their code and published test '
               'values. Keys are made on the device. Neither the device\'s memory nor a card is encrypted: whoever has it can read it. '
               'No expert from outside has reviewed any of it.',
               'A review by somebody who does this for a living.', '/docs/private-networks#limits',
               'Read the source with a critical eye. Report a weakness privately, as SECURITY.md says.'),
    Capability('portal', 'Website and manual', 'host-tested',
               'Every page is opened in a real browser, wide and as on a phone, before a version is delivered. The manual\'s words and '
               'pictures are compared with what the firmware shows. The site has no accounts for visitors.',
               'People who read it for the first time and tell us where they stopped.', '/docs',
               'Tell us which sentence you did not understand, or where a page breaks.'),
    Capability('release', 'Approved releases', 'locked',
               'There is none. The installer offers experimental builds only.',
               'LoRa seen working between devices, updates and recovery tried on every board version, and a review of charging.', '/releases',
               'Nothing to do here yet: the rows above come first.'),
)
MATURITY_LABELS = {'seen': 'Seen on a device', 'host-tested': 'Tested on a computer',
                   'unvalidated': 'Not seen working yet', 'locked': 'Not yet'}
