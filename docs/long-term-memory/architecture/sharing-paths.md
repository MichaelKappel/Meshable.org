# Sharing a path

Status: current for v0.1.268 (2027-01-01). Everything here was tested on a computer: with random walks, lost and repeated pieces, damaged lines, two whole simulated devices on both networks and over Bluetooth, and as builds for both devices. No device has run it.

The owner, 2026-12-30, 10:24: "When I am synced to a device and approved I should be able to see movement and that users map and path on my display. So the user can shar the path they have take or are taking and then I can know the path to take. Paths can be saved to SD card and shared locally over wi-fi, bluetooth, copied from SD card or remotely sent over LoRa live (as coordinates) but long rang LoRa will never share maps only coordinates with times and locations, to put on users own already loaded maps". And at 14:32: "We never want to keep transmitting entire route but it can be requested when the the lora radios connect based on a sense timestape, once up to date then just the updates are needed to keep the map up to date. If screen is left and returned to then again the minimum date fir update would be when map was closed so it can requst coordinates sense last map view."

## Implemented contract

- **LoRa never carries a map.** What goes over the air is a list of places with their times. Whoever gets it sees it on the maps they have. A file goes only between devices beside each other, or on a card.
- **Who gets it:** one contact at a time, chosen by the owner, and only one they have paired with over Bluetooth ("synced and approved"). Over LoRa it is sealed for that contact alone, on both networks, or not sent.
- **Live:** Places and map, Share my place, the person, **Exactly, and the way you walk**, for 1, 4 or 8 hours. The own route is tracked from then on if it was not. **Only what is new is sent:** a new piece when they have come 60 m further and a minute is over, and every 15 minutes while they stand.
- **Afterwards:** My route, **Share it with someone**, **Once, the way so far**.
- **They see** on the page of that person which way they move and how fast, how long the path is and since when the last word came; on the map the path as a line in that person's colour, S at its start. **Follow their path** leads them along it to its end, and new pieces lengthen it while both walk. **Keep it on my card** writes a GPX file under the person's name and the day.
- **What was missed is asked for.** Each device knows the moment up to which it has a path without a hole. When its owner opens that person, that tracker or the map, or a piece comes that does not join, it asks "all since then"; the answer is that part and no more. After a restart it knows nothing and gets the present path. (v0.1.264) **A tracker, and a device used as one, does not wait for that question:** it goes on owing what was not confirmed and [sends it by itself](trackers.md#implemented-contract) (v0.1.268).
- **An ordinary shared place** makes a path, too: the places a contact told one by one are joined to a line.
- **The file itself** ("Give its file to someone near", after tracking has stopped) goes like a map: over the giver's own Wi-Fi, over Bluetooth, or onto another card. It lands in `MESHABLE/ROUTES` there and is one of the older routes. It is the whole file; the page says that the part near the home is in it.
- **Home stays hidden** in everything sent as a path: places within the [home zone](places-and-maps.md#meeting-points-and-the-home-zone-v01256) are left out and the piece after them says "gap". A way that never left the zone is not told at all.
- **Nothing is kept without being asked.** Paths of others are in memory, four people, 512 places each, for a day after the last word or until a restart. When one is full, every second place of its older half goes; its length stays as walked.

## The line

`My path: ` and up to 151 signs, so that it fits every network (MeshCore carries 160 bytes). Numbers are packed as in Google's encoded polyline (five bits a sign, `?` to `~`), so every channel and program carries them: version 2; marks (1: a gap before it, 2: the path ends here); the path's number, 20 bits, drawn by chance; the battery in percent and one, 0 when it is not told; **the moment it goes on from**, 0 for the beginning; then for each place latitude and longitude as steps of 1e-5 degrees (about a metre) from the one before, and seconds (the first since 2026-01-01 UTC, 0: not known). 10 to 31 places fit; a walk of 5 km with a dozen corners is one or two lines.

Told is what matters for the shape: from each place the farthest one that a straight line reaches with all between it no more than 6 m off (12 m when more than 3 km are to be told, 25 m above 10 km).

**Every piece is confirmed.** The next one goes when the one before was acknowledged, 15 seconds later over LoRa and one over Bluetooth; else what was not acknowledged goes again, with what has been walked since, after longer and longer pauses. A piece that begins behind the moment the receiver has is a hole: it is shown ("with gaps") and asked for.

`Path please: ` and up to a dozen signs is the question: version 1; the path's number, 0 when not known; the moment since which it is wanted. When Bluetooth does not reach them, every second try goes over LoRa.

A device with a version before v0.1.264 shows such lines as messages; v263 wrote version 1, with numbered pieces, which nothing reads any more. The sender does not know which version the other one has; the manual says so.

## Files

| What | Where |
| --- | --- |
| The line: writing and reading it | `firmware/core/include/meshable/place/path_note.hpp` |
| What is told of the own way, and the paths of others | `contacts/paths.hpp` |
| Who gets it, when, and what became of it | `contacts/places.hpp`, `Shares` |
| Sending and receiving on the three ways; following on | `contacts/app.hpp`: `tell_path`, `carry_path`, `path_in_message` |
| Pages | `contacts/place_pages.hpp`, `way_page.hpp`; giving the file: `shelf_pages.hpp` |
| Two lines on the map | `ui/picture.hpp`, `contacts/map_page.hpp` |
| Another person's path as a file | `place/way_file.hpp`, `WayKeeper::save` |
| Routes as something to give, take and copy | `map/shelf.hpp`, `map/share.hpp`, `map/copy.hpp`, `map/mover.hpp` |

`PeoplePaths` has about 50 KB, inside the app in the outer memory.

## Tests

`shared_paths` (`test_paths.cpp`): 20,000 random lines there and back and damaged; 60 walks told at once and bit by bit, the farthest place of the way at most 9 m from the path told; the home zone and a tunnel; repeated, lost and old pieces, a path of 240 km thinned; two whole devices from their pages over Meshtastic, MeshCore and Bluetooth, live, followed, out of reach for five minutes and back, kept on the card; the file given over Wi-Fi and over Bluetooth and followed there. The search for bad input reads such lines in its target `places`.

## Not done

- A path for a whole private network, or for a contact met over LoRa only: they were never compared by a code.
- Telling people with an older version apart.
- Showing the paths of two people on the map at once: the chosen person's is drawn, else the newest.

Ledger entry: [Durable ledger](../../../.uai/long-term-memory.uai) (`dualmesh.sharing-paths`).
