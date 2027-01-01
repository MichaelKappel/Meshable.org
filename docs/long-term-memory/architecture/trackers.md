# Trackers without a screen

Status: current for v0.1.266 (2026-12-31). Tested on a computer: the tracker's whole logic beside whole simulated Pagers, and its real program on an emulated chip. **Seen on both of the owner's T1000-E on 2026-12-31** (photos, 15:55 and 16:26): started, paired with the Pager, a place found, pieces of a path received minutes apart. Not known: whether they came by LoRa or Bluetooth, sounds, and everything else below.

The owner, 2026-12-30, 14:32: "Next device is the sensecap t1000e. They will pair directly with a device profile once paired they will send location every minute or so encrypted of course. We never want to keep transmitting entire route but it can be requested when the the lora radios connect based on a sense timestape, once up to date then just the updates are needed to keep the map up to date. If screen is left and returned to then again the minimum date fir update would be when map was closed so it can requst coordinates sense last map view.It will also keep complete routes and those can be downloaded to device by wifi or Bluetooth. T1000e doesn't have a screen so it can only be setup and controlled by a device such as pager or tdeck. Files can also be viewed on site client side by opening files direct off devices, this applies to all devices."

And at 22:34, after v264: "Not deploying this round until the t1000e is improved and features enriched."

They have two, of the kind sold for Meshtastic, both without working Meshtastic since they were renamed before their first update; the update drive appears (14:51, 14:59).

## Implemented contract

- **The tracker is a contact.** It pairs like any device. It cannot show the code that others compare, nor say yes to anything (owner, 2026-12-31, 17:10: "The t1000e has no interface so it has no way to verfy codes or approve tracking that's way it was supposed to be a special pairing that allows the other types of devices to control it"). So **no code, no question on either side**: it agrees only within ten minutes of a first start or two minutes after its button was held for three seconds, the other device confirms by itself what calls itself `T1000-E …`, and undoes it if the card then says that it is something else. From that moment it obeys. A second owner's greeting does not undo what the first one set (`newcomer_`). **A version before v264 keeps it as an unknown device** and shows its lines in the chat, as on the owner's photos: `App::know_trackers` makes it a tracker after the update, and such lines are taken out of kept conversations. This protects against somebody far away, not against somebody within a few yards in that minute; the website says so.
- **At most four owners, and it obeys only them.** The first one's radio settings become its own. Everything else is set from an owner's device: how often it tells its place (30 seconds to an hour, one minute at first), whether it remembers its way, sounds, passing on, radio, name; ask it, let it beep, delete its routes, remove it. After pairing one question sets most of it: **what is it on**, a pet, a bike, a bag or a person (`TrackerPages::for_use`).
- **Its place** goes to each owner as a [path](sharing-paths.md#the-line): only what is new, sealed, over LoRa when that reaches them, else over Bluetooth. What an owner missed comes when their device asks "since this moment", never by itself.
- **At rest it is quiet.** Three minutes without movement switch the GPS receiver off, with a look every 15 minutes. Travel that the sensor does not feel (a train) counts as movement, too.
- **It keeps its routes** as places with times, 16,000 of them, thinned to what matters for the shape; a full log lets the oldest page go. A route ends after 30 minutes of rest. They leave it over Bluetooth as a GPX file onto an owner's card, or over the cable: it shows itself as a small drive that can only be read, with a GPX file for each route. **Not over Wi-Fi:** its LR1110 hears networks and cannot join one. The owner knows (2026-12-30).
- **It speaks up by itself** (v0.1.265; `tracker/watch.hpp` decides, `talk.hpp` has the words, `contacts/tracker_news.hpp` says them): its button pressed five times calls for help, pressed twice says that all is well; it was left alone for two minutes and is moved (`guard`); it left its circle or is back; it is hot; its battery is at 20 and at 7 percent; it is switched off or empty. Each goes to every owner over the way that reaches them, LoRa or Bluetooth in turn, with growing pauses for twelve hours, and has a number, so that it is told once. A call for help goes out every 90 seconds until an owner says that they have seen it, for an hour; the owner's device rings over whatever is on its screen. After help, movement or leaving, it is followed every 30 seconds for half an hour.
- **Its circle** has a place and 50 to 5,000 m; two places in a row decide, and how exact they are counts. It is kept with the profile and drawn dotted on the map. It depends on satellites: under a roof it can be wrong.
- **Saving its battery** (`saver`): satellites only when a word is due, and ten minutes after the last movement the LoRa receiver sleeps, too. Every half hour it says how it is and listens for 25 seconds. The owner's device holds an order for it until then (`Trackers::nap_ms`); over Bluetooth it is reachable all the time, and movement wakes it. In the simulated air: awake 100 of 7,200 seconds.
- **How long its battery lasts** it works out from what it lost since it was on the cable, once that is 5 percent. **Finding it** needs no word from it: the owner's Bluetooth listens for its signal while the page is open (`Link::nearness`).
- **The way out always works.** The button held while the cable goes in opens the bootloader's drive, as does a serial line opened at 1200 baud. Four starts in a row that end within 20 seconds open it, too. An empty battery (below 3.15 V) switches the tracker off before it can look like a broken one.

## The program

`firmware/native-nrf52`, for the nRF52840: FreeRTOS, NimBLE for both ends of Bluetooth, TinyUSB, no SoftDevice, no Arduino. `idf_bluetooth.cpp`, the store, the crypto worker and the LoRa driver are the ones of the Pager, compiled against `shim/`, a few functions under the names of ESP-IDF. `shim/nimble/…/nimble_npl_os.h` gives NimBLE's event queues 48 places: it takes only four on chips of other makers, and its task adds to the queue that it empties, so a full one locked Bluetooth out until the next start (one pairing in four, up to v264). Since v0.1.266 `main/pulse.c` asks both of its tasks every five seconds for a sign of life; half a minute without one starts the tracker again, and its report says `Bluetooth:1` (the radio's task) or `Bluetooth:2` (the host's). `idf_lr11xx.hpp` serves the Pager's LR1121 and the tracker's LR1110; a table holds what differs: version byte, crystal voltage (3.0 and 1.6 V) and antenna switch.

| Flash | What |
| --- | --- |
| 0x00000 to 0x27000 | the makers' MBR and SoftDevice: left alone and not used |
| 0x27000 to 0xA0000 | our program, 286 KB of 484 |
| 0xA0000 to 0xE0000 | the places (`tracker/log.hpp`) |
| 0xE4000 to 0xEC000 | contacts, keys, settings, pairings (`tracker/records.hpp`): two halves, whole at every moment of a power cut |
| 0xED000 to 0xF4000 | Meshtastic's own settings: not read, not written. Damage there cannot stop our program. |
| 0xF4000 on | the bootloader |

The file is UF2 with the family 0xADA52840. The bootloader of the LoRaWAN edition has another one (0x28860057) and should refuse it; both editions carry the same board name, so `INFO_UF2.TXT` does not tell them apart.

Built by `python tools/build_tracker.py --sources DIR --publish` with arm-none-eabi-gcc 13, from four libraries at fixed commits; two builds give the same bytes. The website's host has no such compiler, so **the finished file is in the archive**, `backend/app/static/meshable-t1000e.uf2`, with `built-from.txt` beside the sources. `tools/test_build_tracker.py` fails when a source has changed since: build it again in the same round, also for a new version number.

## Tests

- `tracker` (`firmware/tests/test_tracker.cpp`): lines, records and log with power cut at every place, flash full of another program, the drive read back sector by sector (its image passes `fsck.fat`), the button, what it notices, help on both networks and Bluetooth, a stolen bike, a circle left and entered, and whole trackers beside whole Pagers on Meshtastic, MeshCore and Bluetooth for hours: pairing, settings, strangers refused, out of reach and back, routes fetched. Target `trackers` of the search for bad input.
- **The real program on an emulated nRF52840:** `python tools/check_tracker.py --renode DIR --build DIR --peer DIR`, with Renode 1.16 and our models of what it lacks (`tools/tracker_board`): a clean start, another maker's flash, the cable, the button with the cable, four early ends, an empty battery; and a second emulated chip that finds the tracker, pairs, sets it up, hears its path, fetches a route and hears its call for help; and twelve pairings anew (`meet`), since one good pairing says nothing of one in four that fails; and Bluetooth stuck on purpose (`stuck`), after which the tracker must start again by itself. Every scene reads the whole memory at its end: a task with less than 256 bytes of stack left, or a heap that ever had less than 8 KB free, fails it. At rest it may use 3 % of its processor (measured: 0.5 %). The counts per second also showed that a connection for files stayed open, and fast, after the file was over, when the device that had opened it said nothing more: `idf_bluetooth.cpp` now closes such a one of ours after 45 seconds, on every device. The air, satellites and encryption of the link are played.

The emulator found ten faults that the host tests could not: the program waited for ever for its first random numbers; three interrupts of NimBLE had no place in the table; a check in FreeRTOS that NimBLE's way of working fails; a missing `realloc`; an answer sent while the asking connection was closing was lost; pairing never found a device that was near before it opened for pairing, because the controller tells of each address once (**on the Pager and T-Deck Plus as well**, repaired in `idf_bluetooth.cpp`); the address would have changed with each start; a stream for a file was opened over the connection of the answer, which closes right then (**Pager and T-Deck Plus as well**: they now wait for its end and bring their own); a packet of that stream used up all buffers of NimBLE; and the room for sharing files was larger than the free memory, so that nothing was given and nothing said (`MESHABLE_ONE_LANE` makes it small).

## The check over the cable

The page `/tracker` asks it with one line, `MESHABLE-CHECK 1`, as the installer asks a Pager; `tracker/check.hpp` answers with the same kind of lines, one for each part, without names or places. The same page opens the serial line at 1200 baud, which starts the update drive. This is the first thing to ask an owner for.

## What to ask first

Seen (2026-12-31): the drive, the copy, the start, pairing, a place, a path. So now: does the Pager take it for a tracker after its update; does it beep; does its path come while Bluetooth is out of reach; five presses; how long the battery lasts; the report of **Check my tracker**. Its log comes over the cable (any serial program, or the installer page's Monitor USB may not list it): the first line has the version and why it started, then `Movement sensor`, `Bluetooth on`, and every ten minutes one line with GPS lines, places and free memory.

## Not done

- The current, at rest and in motion: not measured. The warmth sensor sits in the case and is warmed by whoever wears it.
- A call for help reaches owners only, and only within reach of LoRa or Bluetooth. No rescue service hears it; the website says so.
- An own USB number: the drive uses the test number of pid.codes (0x1209:0x0001).
- The clock from the owner's device only when it is asked; the wheel of time zones is not needed, everything is UTC.
- The light sensor; the LR1110's Wi-Fi and satellite scanning; updates over Bluetooth (they broke such trackers before).
- Other trackers: a new board needs its pins, its bootloader's rules and a review like this one.

Ledger entry: [Durable ledger](../../../.uai/long-term-memory.uai) (`dualmesh.trackers`).
