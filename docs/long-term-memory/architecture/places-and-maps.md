# Places, sharing and maps (v0.1.255)

Where the device is, where people are, who is told, and the map under it. Evidence: host tests, simulated radios and cards. No device has run it.

## Implemented contract

- **The receiver works only for a reason.** `places::Finder` is wanted while a page about places is open or a sharing runs, plus two minutes. The Pager's receiver has no power otherwise (expander P0.4). The T-Deck Plus's listens for the time as before and keeps no place from that.
- **Nothing is written down.** The own place is forgotten 30 minutes after the last fix, others' after 24 hours, all at a restart, a change of identity or when a contact is removed.
- **Nobody is told unless chosen.** One person, or everyone on a private network. Never everyone on a public channel. A question for our place is shown to the owner and not answered.
- **Every sharing ends:** once, or 1, 4 or 8 hours; also with a restart. While one runs a red pin stands before every title.
- **How exact is chosen:** exact, 15 bits (729 m) or 13 bits (2.9 km), cut before anything is packed. The height goes only with an exact place.
- **On Meshtastic** the place is a Position sealed with the person's key, never with the channel's. On a private network it goes on the channel. A network that stops being private gets nothing more. The message says source 0, so that nobody sets a clock by it.
- **On MeshCore and Bluetooth** it goes once, as the message `My place: LAT, LON (about N m)`. That line is read back into a place. Its page says "Told you", since a message may have waited; after 15 minutes it is given up, even if no radio was on, and it is not sent again by an empty line, because an old place would look like a new one.
- **Maps are only read.** One tile for each job of the card's task, after everything that has to be saved.
- **Without a map** the same people stand on a grid with a scale.

## Files

| Part | File |
|---|---|
| Distance, direction, coarse places, words | `firmware/core/include/meshable/place/geo.hpp` |
| When the receiver runs, the last place | `place/finder.hpp`, fed by `clock/keeper.hpp` and `clock/nmea.hpp` |
| People's places and sharings | `contacts/places.hpp` |
| The pages | `contacts/place_pages.hpp`, `contacts/map_page.hpp` |
| Unpacking, PNG, PMTiles | `map/inflate.hpp`, `map/png.hpp`, `map/archive.hpp` |
| Which maps a card has, drawing a part of one | `map/viewer.hpp`, on the card's task through `native-idf/main/idf_portable.hpp` |
| Pictures between text rows, marks | `ui/picture.hpp` |
| Position messages | `mesh/meshtastic.hpp`, `mesh/node.hpp` |
| The website's map maker | `backend/app/static/map-tiles.js` (no page, no network), `map-maker.js`, `templates/maps.html` |

## Numbers

- Sent again after 100 m, at most once a minute (two for a group), and every 15 minutes while still. Four sharings at a time.
- A picture is 320 x 176 on the T-Deck Plus and 480 x 162 on the Pager. The viewer keeps 16 tiles of 128 KB in the outer memory while a map is open, and gives everything back when it is left.
- Where no map has a tile it is taken from up to four steps coarser. Two steps beyond the finest tiles can be looked at.
- Stack: 2,096 bytes on the card's task (limit 3,500, `tools/stack_depth.py`).
- Program memory: about 56 KB on the Pager, 14 of them the serial driver. **5% of its partition is left.** The next large part needs the larger layout, which erases a device once and needs the owner's word.
- The website draws device zoom steps 7 to 15 or 16. A tile of the service (512 pixels) is four of ours. A square of 25 km is about 330 tiles from the service.

## Checks

`test_places`, `test_map` (files of the reference library, and of our own website in `town_map.hpp`), `test_identity_files` (real files, every call failing once), `test_long_run` (six people share at random: nobody unchosen ever knows a place, and every place was true), fuzz targets `places` and `map-files`, `backend/tests/check_map_tiles.js`, `tools/check_map_page.py` (the page in a browser, against an invented town). Test maps: `tools/map_vectors.py`.

## Not done

Meeting points (waypoints), tracks, hiding the place around home, sending it in MeshCore adverts, a compass (the devices have none), more than four sharings. Sources: [three reports](../research/places-reports-intake.md#finding-dispositions).

Ledger entry: [Durable ledger](../../../.uai/long-term-memory.uai) (`dualmesh.places-and-maps`).
