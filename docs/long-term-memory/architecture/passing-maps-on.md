# Passing maps on

Status: current for v0.1.258 (2026-12-27). Everything here was tested on a computer: with simulated devices, with real threads and sockets, against the shipped website code, and as builds for both devices. No device has run it.

The owner, 2026-12-27: "Devices should be able to share maps overlocal wifi, in fact that should be the preferred method over a web call. It should also be easy to copy maps onto or between SD cards" (19:12); "Bluetooth, local Wifi, or SD card copy should be a quick way to share maps" (19:13); "By default we should download 50 mb of high level tiles for the the continent first. So everyone at lease has a top level. Then the closer areas should download in high detail automaticly for areas near where you and your contacts are" (19:24); "can Mashable.org host some level of tiles directly ... THe default for each contenent?" (19:26); "when user selects their continent we give them a certain amount of tiles automatically so they get some basic major roads and landmarks" (21:03).

## Implemented contract

Places and map has the page **Maps on the card** (`contacts/shelf_pages.hpp`): the maps, offers from contacts, Get a map, Phone or computer; for one map Give it to someone, Copy to another card, Remove it (two presses).

| Way | How it goes | Who may |
| --- | --- | --- |
| Wi-Fi, device to device | The giver opens its own WPA2 network, `Meshable XXXX`, with a random key of eight letters and a random hardware address, at 11 dBm. A contact gets name and key in a message; anyone else types the key | Whoever has the key |
| Bluetooth | An L2CAP channel with credits on the encrypted, authenticated connection | A paired contact the map is given to, nobody else |
| Phone or computer | The same network; two QR codes; a page on `http://192.168.4.1` saves maps and puts new ones on the card | Whoever has the key; uploads only in this mode |
| Another card | Read into memory (up to 6 MB a turn), the user changes the cards, written, the own card goes back in | The device in the hand |
| meshable.org | The user's own Wi-Fi, TLS with the certificate bundle, `/maps/world/list` and `/maps/world/map/N/NAME` | Everybody; nothing about the user is sent |

**The order the owner wants** is what the texts recommend: a device nearby first, the website when nobody has the map. The device never goes online by itself.

**The invitation** is a line anybody can read, as with meeting points: `Map to get: Old town, 12 MB. Wi-Fi Meshable K7QX, key abcdefgh`, or `. Over Bluetooth` (`map/mover.hpp`, `read_invite`). It is offered for 15 minutes, only from contacts. The message goes out first, then Bluetooth goes off for as long as Wi-Fi is on, then it comes back.

**The words between devices** are the simplest part of HTTP (`map/share.hpp`), so that a browser and our website speak them, too: `/list` answers `MESHABLE-MAPS 1` and a line `INDEX BYTES NAME` for each map; `Range: bytes=from-` goes on where a line broke. A visitor sees numbers and harmless names, never a path; the keys of an identity are on the same card.

**A map that comes** is written to `MESHABLE/MAPS/COMING.PRT` and gets its name, the next free one, only when it is whole and a PMTiles file with PNG pictures. What a pulled card leaves is taken away at the next start. Nothing on a card is ever written over.

**Wi-Fi goes off** at the end, when stopped, on a low battery, and ten minutes after the last sign of a visitor.

**The password of the user's Wi-Fi** is in the device's own memory (NVS record `homewifi`), never in an identity and never on a card, and the page says so. A lost card must not open somebody's home.

**A guest card.** While a map is copied, the card that goes in is a guest: only the map is written to it, the identity stays the one it was, and what is saved meanwhile waits. The own card is known by its number (CID). If it was used in another device in between, it is read anew like any card that goes in.

## Files

| What | Where |
| --- | --- |
| Maps on the card, names, trouble | `firmware/core/include/meshable/map/shelf.hpp` |
| Giving and getting; the page for browsers | `map/share.hpp`, `map/share_page.hpp` |
| Streams, whatever they run over | `map/lanes.hpp`: a lane is its visitor's until `close()` |
| Wi-Fi as the app sees it; what is wanted and how far it is | `map/net.hpp`, `map/mover.hpp` |
| Card to card; the ring between two tasks | `map/copy.hpp`, `map/ring.hpp` |
| ESP-IDF: Wi-Fi, sockets, TLS on a task of its own | `firmware/native-idf/main/idf_wifi.hpp` |
| ESP-IDF: the Bluetooth channel | `idf_bluetooth.cpp`, "a stream for maps" |
| The card's task: maps, guests | `idf_portable.hpp`, `CardService` |
| Large objects in the outer memory | `idf_outer.hpp` |
| Which continent somebody is on | `place/continent.hpp` |
| The website's side | `backend/app/application/continents.py`, `static/card-maps.js`, `templates/maps.html` |
| Drawing the continents | `tools/make_continents.py` |

## The continents

`backend/continents/*.pmtiles`, 66 MB in all, one file for each continent, 1.2 to 18.7 MB: the whole world at zoom steps 0 to 4 and the continent down to step 8 (Antarctica 6), drawn from **Natural Earth** 1:10 million, which is in the public domain. Land, lakes, rivers, ice, built-up areas, borders and states, railways, four kinds of roads, towns, seas and mountains by name, peaks with their height, airports, the national parks of the United States. The colours are the dark ones of the map page.

The table in `continents.py` says name, size and SHA-256; a file that is not exactly that is not offered. They are not in `DEPLOYMENT-ID.txt`, because that is hashed on many requests. To make them anew: fetch the files named in `LAYERS` from `github.com/nvkelso/natural-earth-vector` (folder `geojson`, and `10m_cultural` for the North American roads), then

    python tools/make_continents.py --data DIR --output OUT
    python tools/make_continents.py --output OUT --publish

about five minutes on two cores; needs cairocffi, numpy, shapely, pyshp, pmtiles, and the Inter font.

The device names the source on the map: "Natural Earth" while only a continent is on the screen, else "(c) OpenStreetMap".

## Why it is so

- **Own network instead of a shared one.** It works without a router and without anybody's password, and only the two are in it.
- **Lower power for the own network.** 11 dBm reaches across a room. It is a limit below the chip's default, not a change of the LoRa power, which waits for report A10.
- **Bluetooth off while Wi-Fi is on.** One radio and about 130 KB of inner memory for both; the giver's page says so.
- **Every Bluetooth packet has its full size**, with the count in front. NimBLE 5.5.6 ends a channel whose other side begins a packet while no buffer is ready, and leftover credits of a short packet allow just that (`ble_l2cap_coc.c`).
- **Constants beside each function** (`-mtext-section-literals`): with Wi-Fi the Pager's one large object passed 256 KB, the reach of the chip's load instruction, and the linker refused it.
- **App, nodes and identity store in the outer memory** since this version: 80 KB of inner memory freed for the radios. The chip cannot compare and exchange in one step out there, so nothing in those objects does (`mesh/worker.hpp`). Objects an interrupt or DMA touches stay inside.

## Tests

`test_share`, `test_mover` (whole devices from their pages, over Wi-Fi, Bluetooth, LoRa invitations and the website), `test_identity_files` (cards as real folders: every call fails once, power lost after any number of bytes, both identities stay whole), `test_idf_wifi` (threads and sockets of the computer under the real adapter; clean with ThreadSanitizer: `g++ -std=c++17 -g -O1 -fsanitize=thread -Ifirmware/tests/wifi_stub -Ifirmware/core/include -Ifirmware/tests firmware/tests/test_idf_wifi.cpp -pthread`), `test_idf_bluetooth` (NimBLE's credit rules), `maps_from_the_website` (`tools/check_maps_site.py`: the website's code gives, the device's code fetches in spite of breaks and draws every tile), `backend/tests/test_continents.py`, `check_card_maps.js`, and `tools/check_map_page.py` in a real browser.

Found on the way: an upload and a download at the same time counted in the same place, so the upload stopped (only the test with real threads saw it); the giver's page could be asked for a lane that was not closed yet.

## Not done

- **Streets around you and your contacts by themselves.** Next. A device has to draw vector tiles (as `static/map-tiles.js` does) and to keep to OpenFreeMap's terms (read 2026-12-27): downloads for offline use at most 3,000 tiles and 50 MB each, at most four requests at once, each started by the user. So the device may notice what is missing and offer it; one press loads it. Wholly automatic loading needs their word (info@openfreemap.org). Streets from a device nearby have no such limit.
- Wi-Fi and Bluetooth at the same time; a map that spreads through a group by itself; choosing several maps at once on the device.
- Speeds are guesses until a device has measured them (Wi-Fi 400 KB/s, Bluetooth 40 KB/s are used for "about N min").

Ledger entry: [Durable ledger](../../../.uai/long-term-memory.uai) (`dualmesh.passing-maps-on`).
