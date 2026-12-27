# Three reports on GPS, maps and location sharing: intake

The owner attached three AI-written deep-research reports on 2026-12-27 with the words "GPS, maps, and optional location sharing deep dive." They were read the same day and used for v0.1.255. What was built from them is in [places and maps](../architecture/places-and-maps.md#implemented-contract).

## Inventory

Originals are kept byte for byte in [raw-places](raw-places/) (UTF-8, LF). Rights: commissioned by the owner for this public project; kept with the public memory like earlier report batches.

| ID | Original | Bytes | Inline figures | SHA-256 |
|---|---|---|---|---|
| P01 | Offline_OpenStreetMap_LoRa_GPS_Tracking.md | 1199976 | 35 | `4d370e5795f84df1e3a07d4020013dd77bff3b25e87ba022271cb30060d8ee2a` |
| P02 | OpenStreetMap_Integration_for_LoRa_GPS.md | 792232 | 18 | `3c3d2f62a3c3cec7c25cfdde1341fc3a67c36c00e14d3ffa082d8adc6ebbe469` |
| P03 | GPS_Roles_in_LoRa_Devices.md | 662371 | 9 | `33140a3e8957c6a38f7a77de19105b0a9b9c5177bc9c7ff9aac417987c4e3edc` |

## Reading coverage

Read in full as text, except the lists of works cited. The 62 inline figures were not looked at: they are pictures of formulas and diagrams the text also explains.

## Primary-source checks

Done on 2026-12-27 against sources fetched that day: meshtastic/firmware `30ff12e`, meshtastic/protobufs `cd06f0c`, meshtastic/device-ui (main), Xinyuan-LilyGO/LilyGoLib `b739cd7`, protomaps/PMTiles `fb83b76`, meshcore-dev/MeshCore `0ec9083`, the [OSMF tile policy](https://operations.osmfoundation.org/policies/tiles/) and the [OpenFreeMap terms](https://openfreemap.org/tos/) (last updated 2026-12-19).

- **Position messages.** `mesh.proto` Position: latitude and longitude are sfixed32 in 1e-7 degrees (fields 1, 2), altitude 3, time 4, location_source 5, precision_bits 23. Confirms the reports.
- **Coarse places.** `PositionPrecision.cpp`: the first bits are kept and the middle of the remaining box is sent; on channels with a public key never more than 15 bits (`MAX_POSITION_PRECISION_PUBLIC_KEY`); without module settings nothing is sent. Confirms the reports.
- **Sealed places: more than the reports say.** `wouldEncryptWithPKC()` never seals POSITION_APP, so a stock device always sends its place on a channel, as the reports say. But `perhapsDecode()` opens a sealed packet of any port, and `PositionModule::handleReceivedProtobuf()` takes it. A place can therefore go to one person only, and still appears in the stock app.
- **Time out of a position.** `trySetRtc()` believes a position's time when location_source is 2 or 3. A place that waits for a free channel would set clocks wrong, so ours says 0 (seen in the long run, seed 5).
- **Map folders.** device-ui `MapStorage.cpp` and `MapTileSettings.cpp`: `/maps/STYLE/z/x/y.png`, one plain `/map`, and `.pmtiles` files. Confirms the reports. `/tiles/z/x/y.png` for MeshCore's T-Deck firmware rests on the reports alone: that firmware is not open.
- **PMTiles 3.** Head, directories and the Hilbert numbers by the specification and against the reference library of the project.
- **Offline use of map servers.** The OSMF policy forbids saving areas from tile.openstreetmap.org. OpenFreeMap allows it: at most 3,000 tiles and 50 MB for each download, four requests at once, started by the user.
- **The Pager's receiver.** LilyGoLib and the stock variant agree: words arrive on GPIO 4 at 38400 baud, power is expander P0.4, reset P0.7. Not in the reports.

Not checked: battery figures, start times of the receiver, range and airtime tables, and everything about phones and trackers.

## Finding dispositions

| Finding | Source | Disposition |
|---|---|---|
| Location off by default, shared by choice, with an end and a visible sign | P02, P03 | adopted, stricter: no "until I stop", no sharing with everyone on a public channel, nothing answered by itself |
| Coarse places on purpose | P01, P03 | adopted with three steps: 32, 15 and 13 bits |
| Send on movement (100 m) with a slow heartbeat | P01, P03 | adopted: 100 m, at least 60 s (120 s to a group), 15 minutes while still |
| Reject poor fixes and 0,0; keep integers, compute in doubles | P01, P03 | adopted: at least four satellites, HDOP at most 10 |
| Age of a place matters as much as the place | P01, P03 | adopted: every page says it; "told" where a message may have waited |
| Distance and direction without a compass; course only in motion | P03 | adopted |
| Maps from the card, PMTiles, no walk through small files | P01, P02 | adopted; loose tiles are read as well |
| Never copy from OpenStreetMap's own servers | P01, P02 | adopted: the website uses OpenFreeMap within its terms |
| Attribution on the map | P01, P02 | adopted on every picture and in every file |
| Short reads, never starve the radio on the shared bus | P01 | adopted: one tile a job on the card's own task |
| Receiver without power when nobody needs it | P03 | adopted on the Pager; the T-Deck Plus has no switch for it |
| Waypoints, meeting points, geofences, a private zone around home | P01, P03 | recorded for later; a zone that hides the place needs the owner's word on what a contact is told |
| Tracks (GPX), assisted GPS, compass, TAK, vector maps on the device | P01-P03 | not adopted: no internet and no compass on these devices, little program memory left |
| Location in MeshCore adverts | P01, P03 | read for contacts; not sent, because an advert is for everybody |

Ledger entry: [Durable ledger](../../../.uai/long-term-memory.uai) (`dualmesh.places-reports-intake`).
