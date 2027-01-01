# Meshable OS — v0.1.267 development handoff

Messages without the internet, for people who know nothing about mesh networks. Meshable OS turns a **LILYGO T-LoRa Pager** or **T-Deck Plus** into a messenger that reaches others by Bluetooth or by LoRa radio, a **SenseCAP T1000-E** into a tracker for it, and speaks both **Meshtastic** and **MeshCore**, one network at a time. It installs from the browser at **https://meshable.org/install**.

**This is experimental firmware.** Every device version on the site is marked Verified, with exactly what was seen working, or Unverified. Use it to try and to help; do not rely on it in an emergency.

## What it does

- **Set up in two questions:** your name and where you are. No knowledge of channels, presets or keys needed.
- **Meet by Bluetooth:** put two devices side by side, compare a code, and you are in each other's contacts.
- **Message over LoRa:** private messages with delivery marks that say how sure they are, and a channel for everyone. Devices pass messages on for each other, so they reach farther than one radio. On MeshCore: people nearby, private messages, the public channel, hashtag channels and private channels.
- **See the way:** a contact's page lists the devices your messages travel over and how strong each link is (new, not tried on a device yet).
- **A network of your own:** start a private network and invite people from their contact page; the key goes to them alone (new, not tried on a device yet).
- **Tap or scan to join:** the Pager writes and reads NFC tags that carry a network and a contact, and both devices show the same invitation as a QR code for a phone camera (new, not tried on a device yet).
- **Your identity on a card:** an SD card carries name, contacts, keys, settings and conversations from one device to the next.
- **Turns off:** one page turns off the screen or the whole device and says what each button on its edge does (new, not tried on a device yet).
- **Knows what time it is:** messages show when they came; the installer page sets the clock.
- **Finds people:** Places shows where you are and how far away your people are, on a map from a memory card that the website makes for you. Named meeting points go to friends as a message and stand on their map as a flag. Your place goes only to who you choose, sealed for them, every sharing ends by itself, and your home can stay hidden (new, not tried on a device yet).
- **Leads you back:** switch on Track my route before a walk, and the device leads you back the way you came, turn by turn, with a chime when you leave it. The route stays on your card as a GPX file; nobody else gets it (new, not tried on a device yet).
- **Watches what moves:** a SenseCAP T1000-E without a screen, set up from your device, shows on your map where the dog, bike or bag is, and keeps its routes (new; seen on two T1000-E: starting, pairing, telling its path).
- **Checks itself:** Check this device tells you what works, part by part; the installer page shows the same report.
- **Made to be read:** one large text size, colour by section, keys lit with the screen, touch that never acts on the first tap.
- **Heard and felt:** a chime when a message arrives, also with the screen off; the Pager vibrates too (new, not tried on a device yet).
- **Updates keep your data:** the installer looks at the device first, refuses the wrong one, and proves afterwards that contacts and settings did not change.

Not there yet: using two networks at once. Bridging networks automatically is ruled out on purpose.

## What has been seen on real devices

Installs from the website, starts, charging display and Bluetooth on the Pager LR1121; private messages both ways between a Pager and a T-Deck Plus; touch on the T-Deck Plus. LoRa between devices, stock Meshtastic and MeshCore nodes, NFC and SD identities are tested against simulators and published vectors and still wait for a report from the air. The current list is in [progress](.uai/progress.uai#seen-on-real-devices-owner).

Newest version: a SenseCAP T1000-E becomes a tracker for your Pager or T-Deck Plus, and routes and maps from a card open in the browser on [meshable.org/files](https://meshable.org/files) without leaving your computer. What each version changed is in the [version record](docs/long-term-memory/implementation-history/version-record.md#rounds-since-v211).

**You have one of these devices?** Install, then tell us [what worked](https://meshable.org/support). Reports decide what is marked Verified.

## Run it on a computer

CMake 3.20 or later, a C++17 compiler, Python 3.10 or later. Linux builds also use the OpenSSL 3 development files.

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
./build/meshable_ui_gallery pictures     # every screen of both devices as a picture
./build/meshable_pager_simulator         # the Pager's Device tools in a terminal; type help
```

`pictures` must be an existing folder. On Windows add `--config Release` to the build, `-C Release` to ctest, and look in `build/Release/`.

The website:

```sh
cd backend
python -m unittest discover -s tests
python run.py        # http://127.0.0.1:8000
```

All checks in one go: `python tools/check_project.py`. The other profiles, the browser checks and the firmware builds with ESP-IDF 5.5.6 are described in the [release procedure](.uai/operations.uai#release-procedure) and the [native build guide](firmware/native-idf/README.md).

## Where things are

| Folder | Content |
| --- | --- |
| `firmware/core/` | The portable part: contacts app, Meshtastic and MeshCore, cryptography, screens |
| `firmware/native-idf/` | The firmware image: drivers and start-up for both devices |
| `firmware/boards/` | The Pager's Device tools |
| `firmware/tests/` | Host tests, SDK stand-ins, simulated radio and NFC chips |
| `simulator/` | Device tools in a terminal |
| `backend/` | The website: manual, installer, and the build of the firmware on its own host |
| `tools/` | Checks, packaging, evidence |
| `docs/` | Designs, evidence and the original research reports |
| `.uai/` | What is true now, for people and agents |

[Code map](docs/long-term-memory/architecture/code-map.md#what-runs-on-the-devices-today) · [Design records](docs/long-term-memory/index.md) · [Next steps](.uai/next-actions.uai#current-maintenance-priority)

## Take part

Read [CONTRIBUTING.md](CONTRIBUTING.md); agents start with [AGENTS.md](AGENTS.md). Security problems: [SECURITY.md](SECURITY.md). The project's own code is under the [GPLv3](LICENSE) ([details](LICENSING.md)); the name and mark have [their own rules](TRADEMARKS.md); third-party parts are listed in the [notices](THIRD_PARTY_NOTICES.md). [Governance](GOVERNANCE.md) · [Compatibility](COMPATIBILITY.md) · [Checking a ZIP in](GITHUB-IMPORT.md) · [Deploying the website](backend/DEPLOY.md)

The project's memory and research are public on purpose. The checked-in source is not a firmware release, and radio rules differ by country: choose the region you are in.

Meshable (formerly DualMesh OS) is a Built to Resist project. Meshable OS is the firmware, Meshable Core its portable engine, Meshable Flash the web installer. Not affiliated with Meshtastic, MeshCore or LILYGO.
