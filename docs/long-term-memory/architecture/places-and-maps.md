# Places, sharing and maps (since v0.1.255)

Where the device is, where people are, who is told, and the map under it. Evidence: host tests, simulated radios and cards. No device has run it.

## Implemented contract

- **The receiver works only for a reason.** `places::Finder` is wanted while a page about places is open or a sharing runs, plus two minutes. The Pager's receiver has no power otherwise (expander P0.4). The T-Deck Plus's listens for the time as before and keeps no place from that.
- **Nothing is written down.** The own place is forgotten 30 minutes after the last fix, others' after 24 hours, all at a restart, a change of identity or when a contact is removed. One exception since v0.1.268: where a *tracker* was looked at last, for the distance rule below.
- **Nobody is told unless chosen.** One person, or everyone on a private network. Never everyone on a public channel. A question for our place is shown to the owner and not answered.
- **Every sharing ends:** once, or 1, 4 or 8 hours; also with a restart. Only a device its owner uses [as a tracker](trackers.md#implemented-contract) goes on until it is switched off. While one runs a red pin stands before every title.
- **How exact is chosen:** exact, 15 bits (729 m) or 13 bits (2.9 km), cut before anything is packed. The height goes only with an exact place.
- **On Meshtastic** the place is a Position sealed with the person's key, never with the channel's. On a private network it goes on the channel. A network that stops being private gets nothing more. The message says source 0, so that nobody sets a clock by it.
- **On MeshCore and Bluetooth** it goes once, as the message `My place: LAT, LON (about N m)`. That line is read back into a place. Its page says "Told you", since a message may have waited; after 15 minutes it is given up, even if no radio was on, and it is not sent again by an empty line, because an old place would look like a new one.
- **Maps are only read.** One tile for each job of the card's task, after everything that has to be saved.
- **Without a map** the same people stand on a grid with a scale.

## News about a place (v0.1.268)

- **A place and a message are two things.** The contacts list has up to two lines above everything: "New message: NAME" opens that conversation, "New place: NAME" the map there; Back returns to the list. The choice stays on its line when one of them comes or goes.
- **A place is news** when somebody, a person or a tracker, is as far from where they were looked at last as the owner of the receiving device chose: 500 feet, 1,000 feet, half a mile, **1 mile unless changed**, 3, 10 miles, or never (150 m to 15 km where metres are used). One chime, once, until somebody looks. Everything goes onto the map and into the path all the same. The first place ever known is shown without a sound; one sent on purpose (`My place:`) is always news, and is not counted as a message. Somebody never paired with is none until their distance was chosen: a busy mesh tells the places of many strangers.
- **Looked at** is who is in the picture of the map, or whose page is open.
- `contacts/place_news.hpp` has the rule; **Place alert after** on the page of a tracker or person sets it. Kept with the identity in the record `placenews` (at most 210 bytes, in the 256 that older versions leave free on a card): four bytes of the ID, the distance, and for trackers only the place. The other side never learns of it.

## Meeting points and the home zone (v0.1.256)

- **A meeting point is a message:** `Meeting point NAME: LAT, LON`, or `Meeting point NAME: taken back`. So it is announced, kept on a card, receipted, retried and deleted like any other, on every network, and older apps can read it.
- **On Meshtastic it is a waypoint.** `Node::send_text` makes one of such a line, and a waypoint heard becomes the line. Its number comes from the name and our node number, so the same name moves the point in the phone apps; `expire` 1 deletes it, otherwise it ends after a week; `locked_to` is our node. Unsealed ones to one person are refused like texts.
- **Who can put one on our map:** contacts, and everybody on our own private network. A line of a stranger on a public channel stays a line. The last word of the same sender on the same name counts. After a week they leave the map; the message stays.
- **Own points** (eight, names of up to 20 letters) and the home zone are the record `myplaces` of the identity, in the device or on its card. At its largest it fits into the 256 bytes older versions leave free on a card.
- **The home zone** is a circle of 600 m whose middle is moved by up to 200 m by chance, so its edge says little about the door. Inside, every place told is cut to 13 bits (the region), as a sealed position and as a message, whatever was chosen; without its height. Not nothing: silence at a door says as much. The page says so before and while sharing.
- **A record that cannot be read** may have held a zone: then everyone gets the region everywhere until the owner sets or clears it.
- **Versions beyond 0.1.255** do not fit the one byte a contact card has: 0.1.256 is written 0, 2, 0 and read back (`Version` in `card.hpp`). Older devices show 0.2.0.

## Files

| Part | File |
|---|---|
| Distance, direction, coarse places, words | `firmware/core/include/meshable/place/geo.hpp` |
| When the receiver runs, the last place | `place/finder.hpp`, fed by `clock/keeper.hpp` and `clock/nmea.hpp` |
| People's places and sharings | `contacts/places.hpp` |
| Meeting points: the line, the waypoint, what is kept | `place/meeting.hpp`, `mesh/meshtastic.hpp`, `contacts/my_places.hpp` |
| The pages | `contacts/place_pages.hpp`, `contacts/map_page.hpp` |
| Unpacking, PNG, PMTiles | `map/inflate.hpp`, `map/png.hpp`, `map/archive.hpp` |
| Which maps a card has, drawing a part of one | `map/viewer.hpp`, on the card's task through `native-idf/main/idf_portable.hpp` |
| Pictures between text rows, marks | `ui/picture.hpp` |
| Position messages | `mesh/meshtastic.hpp`, `mesh/node.hpp` |
| The website's map maker | `backend/app/static/map-tiles.js` (no page, no network), `map-maker.js`, `templates/maps.html` |

## Numbers

- Sent again after 100 m, at most once a minute (two for a group), and every 15 minutes while still. Four sharings at a time.
- A picture is 320 x 176 on the T-Deck Plus and 480 x 162 on the Pager. The viewer keeps 16 tiles of 128 KB in the outer memory while a map is open, and gives everything back when it is left.
- Where no map has a tile it is taken from up to four steps coarser. Two steps beyond the finest tiles can be looked at; street data is drawn sharp up to step 18.
- Stack: 2,096 bytes on the card's task (limit 3,500, `tools/stack_depth.py`).
- Program memory: about 56 KB on the Pager, 14 of them the serial driver. Meeting points and the home zone take 10 KB more. Since v0.1.256 the partition has [3 MB](web-installer.md#more-room-for-the-program-v01256).
- The website draws device zoom steps 7 to 15 or 16. A tile of the service (512 pixels) is four of ours. A square of 25 km is about 330 tiles from the service.

## Checks

`test_meeting` (waypoint bytes of the official Python classes, both networks, restart, damage, the zone from 4,000 homes), `test_places`, `test_map` (files of the reference library, and of our own website in `town_map.hpp`), `test_identity_files` (real files, every call failing once), `test_long_run` (six people share and tell meeting points at random, two hide their homes: nobody unchosen ever knows a place, every place was true, none was exact near a home), fuzz targets `places` and `map-files`, `backend/tests/check_map_tiles.js`, `tools/check_map_page.py` (the page in a browser, against an invented town). Test maps: `tools/map_vectors.py`.

## Not done

How maps get onto a card is on a page of its own since v0.1.258: [passing maps on](passing-maps-on.md#implemented-contract); how the device loads and draws streets itself since v0.1.259: [streets on the device](streets-on-the-device.md#implemented-contract). The way somebody walks, and back along it, since v0.1.260: [the way back](way-back.md#implemented-contract). Not done: meeting points for a private MeshCore channel, a signal when somebody reaches one, sending the place in MeshCore adverts, a compass (the devices have none), more than four sharings. Sources: [three reports](../research/places-reports-intake.md#finding-dispositions).

Ledger entry: [Durable ledger](../../../.uai/long-term-memory.uai) (`dualmesh.places-and-maps`).
