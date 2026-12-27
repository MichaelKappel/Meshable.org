# Check this device

How a device says what works on it and what does not, to its owner and to whoever helps. Built in v0.1.254; tested on the host, in target builds and with a simulated installer, **not on a device yet**. Back: [architecture](../../../.uai/architecture.uai), [ledger](../../../.uai/long-term-memory.uai).

Why: from v245 on nothing new had been reported from a device, while the list of owner tests had grown to fourteen. Most of them are now one walk of two minutes and one text to copy.

## Implemented contract

- **One finding per part**, 16 parts: radio, Bluetooth, sound, vibration, key light, keys, wheel or trackball, touch, NFC, memory card, saved contacts, battery, time, GPS, working memory, last start. A part the device does not have is left out.
- **Two witnesses.** The device measures what it can; the user says what only a person can tell. What was tried counts for more, except that nothing "works" while the device itself measures a fault. The result words are `works`, `look`, `fails`, `untried`, `off`.
- **"Works" means seen to work,** not "started": a radio that runs and has heard nobody is `untried`; a keyboard that answers is `untried` until its signs came right.
- **Nothing personal is in it:** no names, IDs, keys, places or messages, so the text can be shown to anyone. A contact that answered is "a contact".
- **It changes nothing.** During a step the sound, the vibration and the key light are on whatever the settings say; the settings themselves stay. The NFC reader has power only during its step, a minute at most.
- **Nothing is sent by itself.** Only choosing a contact in the LoRa step puts one question on the air, a Meshtastic trace route, with its pause of 30 seconds between two. MeshCore has no such question for a person, so there only what was heard counts.
- **Results of the walk are kept until the next restart,** in memory only, also over a change of identity.

## Files

| Part | File | Notes |
| --- | --- | --- |
| Findings and their words | [`check/report.hpp`](../../../firmware/core/include/meshable/check/report.hpp) | The keys are a contract with the installer page (tested in `backend/tests/test_manual.py`) |
| When the log gets it | [`check/reporter.hpp`](../../../firmware/core/include/meshable/check/reporter.hpp) | After a minute; after 22 s when asked; after the walk; one line when a result changes. One line per loop |
| Screens and steps | [`contacts/check_pages.hpp`](../../../firmware/core/include/meshable/contacts/check_pages.hpp) | A class of its own beside `App`; `Wish` says what it needs done |
| What the app knows | [`contacts/check_service.hpp`](../../../firmware/core/include/meshable/contacts/check_service.hpp) | `look_over()` twice a second |
| What the board knows | [`idf_check.hpp`](../../../firmware/native-idf/main/idf_check.hpp), `facts()` of both sessions | Stack, memory, start reason, GPS, touch panel, trackball, clock chip, input out of step |
| Sound, motor, light | `device_sounds.hpp`, `App::key_light()` | Both main loops ask `App::trying(part)` |
| A tap and its distance | [`contacts/touch.hpp`](../../../firmware/core/include/meshable/contacts/touch.hpp) `check_tap` | Up to 64 pixels beside the middle and 12 above or below count as right; four beside end the step |
| Installer | [`device-health.js`](../../../backend/app/static/device-health.js) | The card "How your device is doing"; fills in the device report on GitHub, which the user reads and sends |

## The lines in the boot log

```
Check: Meshable 0.1.254 on a T-LoRa Pager, running for 60 s
Check: radio works: a contact answered, heard at 6 dB; 3 sent, 12 heard
Check: keys fails: wanted ?, got k
Check: touch look: 3 right, 1 beside: 5 right, 32 down; the panel answers
Check: end, 9 work, 1 to look at, 1 fail, 2 not tried
```

What was tried stands before the semicolon, what was measured after it. The installer page asks with the line `MESHABLE-CHECK 1`, sent with the time; older firmware passes it over. `memory` gives the least internal memory and the least stack ever free; it says `look` below 20,000 and 4,000 bytes.

## Open

Only a device can tell: whether an answer over LoRa comes at all (first LoRa contact between two devices), whether the T-Deck keyboard blinks, and whether the numbers of a tap beside its target fit what the finger did.
