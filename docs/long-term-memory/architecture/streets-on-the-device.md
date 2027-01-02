# Streets on the device

Status: current for v0.1.269 (2027-01-01). Everything here was tested on a computer: against simulated devices, a simulated map service, damaged data, the website's own drawing, real street data of three towns, and as builds for both devices. **First seen on a device on 2027-01-01** (photo, T-Deck Plus with v267): a map began to come over Wi-Fi, after "a few tries" to join it, and ended with "The connection was lost." Which map, how far and how fast is not known. Nothing of it was seen to succeed yet.

The owner, 2026-12-27: "Then the closer areas should download in high detail automaticly for areas near where you and your contacts are" (19:24), after "local wifi ... should be the preferred method over a web call" (19:12) and before "continue improvments" (23:12), with which this round began.

And on 2027-01-01, 12:24: "Map download is slow. Instructions and download for direct to SD card and stuff like that should be explained and available on website."

## Implemented contract

- **A computer is the quick way, and the website says so first** (v0.1.269): `/maps` leads through four steps, card, continent, streets, back into the device, and Chrome or Edge write onto the card themselves. Each continent is also there as a ZIP with its folders, for any browser or phone. The streets it saves are the service's own tiles, as the device would save them, up to 50 miles across (`MeshableMap.STREETS`, `map-maker.js`); pictures only for older versions and other programs. The device's pages about missing maps and failures name `meshable.org/maps`.
- **A break is waited out** (v0.1.269, `patient_ms`): no byte for ten minutes, or 90 seconds when nothing ever came, and it gives up. Until then it dials again after 1, 2, 4 ... 30 seconds, and `Mover` joins the Wi-Fi again by itself (`Stage::pausing`; three more times if it was never let in, and not after a refused password). The page says so and counts down.
- **Nothing large comes twice** (`map/share.hpp`, `put_aside`, `take_up`): a continent that ends early for any reason, Stop and a card pulled out included, is put aside as `MESHABLE/MAPS/REST SIZE NAME.PRT`, in whole pieces of 12 KB. The same map goes on from there, after a restart, too: a note `COMING.TXT` beside the part says what it is, and every 768 KB are made sure of. Up to v268 all of it was thrown away, each time.
- **The streets come first, then the continent** (since v0.1.269): 5 MB that are wanted more, before up to 18.

- **The device finds out what is missing** (`contacts/place_pages.hpp`, `look_for_streets`): the continent, and streets around its owner, contacts whose place it knows to 5 km or better, meeting points and the hidden home. A place counts as covered when a map with streets on the card reaches 1.5 km around it. Then **Places and map** has the row **Load missing maps**, and the list of maps **Missing maps N**.
- **Nothing is loaded without a press.** The page names what is missing and says that the map service sees the areas. **Load them now** fetches the streets from OpenFreeMap and the continent from meshable.org over the owner's own Wi-Fi, one after the other. **From a device nearby** and **Ask a contact** stand beside it and need no internet.
- **Asking a contact** (v0.1.260) sends a line everybody can read: "Can you give me a map? Missing: Europe, streets" (`map::Request` in `map/mover.hpp`). It never says where somebody is. In their conversation **Enter** opens their maps, the continent that was asked for first, then maps of the place the asker has told them anyway; a second press gives it, with the usual message "Map to get: ...". **Enter** in the asker's conversation gets it. The same rows are under **Maps on the card**, which then says "new". A question counts for an hour, until a map was given, and only from a contact.
- **What comes around a place:** the tile of step 12 it is on and the eight around it, steps 8 to 14: 196 to 205 tiles, about 20 km. Everybody in the same middle square asks for the same.
- **One file for each place,** `MESHABLE/MAPS/TOWN.pmtiles`, PMTiles v3 with the tiles exactly as they came. Its name is the nearest town in the data, else `Map LAT LON`. Until it is whole it is `COMING.PRT`. It is given to others like any map; a device with v0.1.258 says after the transfer that it cannot show it.
- **The device draws them itself,** from our zoom step 9 to 18, so lines and names are sharp at each. **B** changes between bright and dark. **L** opens the page of missing maps for the middle of the map.
- **After a failure** the page says what to do, and has **Try again** and, if the password was refused, **Type the password again**.
- **The own area** is remembered only as a square of a sixteenth of a degree, only in memory, until the device is switched off: at home, where the Wi-Fi is, the satellites are often not heard.
- **24 maps** can be on a card (8 before).

## The lines in the boot log

`meshable_maps` says what the map work did, with numbers and nothing about where somebody is: no place, no name of a map, no Wi-Fi name (`map/map_log.hpp`).

| Line | Meaning |
| --- | --- |
| `Maps: on the network after 4.2 s` | Joined the Wi-Fi |
| `Maps: a map, 18733 kB in 62.0 s` | The continent, or a map from a device nearby |
| `Maps: 198 of 198 pieces of streets, 4719 kB in 71.3 s` | All places together |
| `Maps: stopped while joining the network: no address` | The router let the device in and gave no address in 25 s, twice; on 2026-12-30 the owner's T-Deck Plus gave up after ten seconds at -79 dBm, because the way in had taken three tries. Since v0.1.263: 15 s to be let in, then 25 s of their own for the address, up to four joins; lines `meshable_wifi` with signal and reason; below -75 dBm the page and the log say "weak signal" |
| `Maps: stopped while getting streets: refused, last answer 403` | Where and why. 403: the service refuses us. 503 or 429: busy. 200 with "refused": a sign-in page of the Wi-Fi. 0: nobody answered |
| `Maps: a break while getting streets: connection lost, goes on by itself` | The Wi-Fi went away or did not let us in; the next line says when it is back (v0.1.269) |
| `Maps: done after 135.2 s` | From the press to the end |
| `Map: a picture in 812 ms, 5 pieces, 640 ms of work, 240 ms at most` | The slowest picture of the last ten seconds: until it was there, its jobs, their time, the longest |

The page shows the number of the last answer, too, when a service refused.

## The map service's terms

OpenFreeMap (openfreemap.org/tos, dated 2026-12-19, read 2026-12-27) allows saving areas for offline use: each download started by the user, at most 3,000 tiles and 50 MB, at most four requests at once, sent with a name that tells which app asks. The device asks for one tile at a time over one connection, as `Meshable/VERSION (+https://meshable.org)`, ends at either limit with what it has, and says that the user may press again. Wholly automatic loading needs their word (info@openfreemap.org). Every picture carries "(c) OpenMapTiles (c) OpenStreetMap".

From its public source (github.com/hyperknot/openfreemap, 2026-12-28): `/planet` says where the tiles are now, the address changes weekly, a tile that does not exist is an empty answer with 200, tiles are always kept packed, and Cloudflare stands in front. That unpacks for whoever does not send `Accept-Encoding: gzip`, to about half as much again; the device sends it for tiles, not for the list of facts. Cloudflare may use certificates of several issuers, one of which (SSL.com) is not in ESP-IDF's short list, so both devices carry the full list of roots now (52 KB).

## Files

| What | Where |
| --- | --- |
| Reads a vector tile, every length checked | `firmware/core/include/meshable/map/vector.hpp` |
| Areas and lines with soft edges on a sheet of 256 x 256 | `map/brush.hpp` |
| Letters as outlines, any size and angle; plain spelling for file names | `map/letters.hpp`, `map/letters_inter.hpp` (written by `tools/make_letters.py` from Inter SemiBold, 499 letters, 41 KB) |
| The look of streets; which names stand on a picture | `map/streets.hpp` |
| An answer of a web server | `map/answer.hpp` |
| Fetches streets around places onto the card | `map/street_loader.hpp` |
| Draws both kinds of maps | `map/viewer.hpp` |
| Continent, then streets, over one Wi-Fi connection | `map/mover.hpp`, `Goal::missing` |
| The page | `contacts/shelf_pages.hpp` |
| The lines for the boot log | `map/map_log.hpp` |
| ESP-IDF: the map work, built with -O2 | `firmware/native-idf/main/idf_maps.cpp` |

Layers and classes are those of [OpenMapTiles](https://openmaptiles.org/schema/); a map with other layers is refused as unsuited.

## Why it is so

- **Names belong to the picture, not to a tile.** A tile only says which there could be. When all tiles of a picture are there, the names are placed by weight, never cut at an edge, never one on another, away from the scale and the credit. Where a long name has no room, "North Main Street" becomes "N Main St"; without room for that it is left out.
- **One colour at a time.** All streets of a kind are put into one mask before the colour goes on, so crossings have no seams and overlapping halves no dark lines.
- **A coarse picture first.** While street tiles are drawn, what the coarser map has is there already, enlarged.
- **-O2 for this one file.** Everything else is built small. On the emulated chip it takes 40 % off the unpacking and a quarter off the drawing, for 33 KB.
- **The front of the file is written last.** 16 KB are kept free, the tiles go behind them as they come, then the directory is put in front (`Files::patch`). So 200 tiles need no second copy and no memory.

## Numbers

- Utrecht (a city of 370,000): 198 tiles, 4.8 MB. The largest single tile, of step 14 in the old town, has 266 KB, unpacked 431 KB; up to 1 MB is taken.
- Emulated ESP32-S3 at 240 MHz, by counted instructions, so without the delays of real memory: the busiest tile of Utrecht 54 ms to unpack and 55 to 86 ms to draw, an ordinary quarter 12 and 13 to 28 ms, all names of a picture 3 to 11 ms. A picture has 4 to 9 tiles. Reading a large tile from the card adds 0.1 to 0.4 s. **Not measured on a device.**
- Stack of the card's task: 2,088 bytes for drawing, 1,576 for loading (limit 3,500). Memory while a map is open, in the outer memory: 16 tiles of 128 KB as before, 263 KB for the painter, and one unpacked tile.
- Program in v0.1.259: Pager 1,739,840 bytes (45 % of its place free), T-Deck Plus 1,630,336 (48 %).

## Tests

`streets_drawn_here` (`test_streets.cpp`: areas and lines against slow exact arithmetic, letters, damaged tiles, and the same town drawn by the website's code), `streets_fetched` (`test_street_loader.cpp`: answers in every form, breaks, busy, sign-in pages, strange addresses, pulled and full cards, both limits), `missing_maps` (`test_missing_maps.cpp`: whole devices from their pages), `ask_for_map` (`test_ask_for_map.cpp`: the question and its answer over both radios), `test_map`, `test_mover`, `test_share`, `test_idf_wifi` (threads and sockets), the search for bad input (`tools/fuzz.py --only streets,web-answers,map-files`). The invented town is `firmware/tests/street_town.hpp`, the map service `street_service.hpp`. Pictures 97 to 105 of the screen gallery show it all.

On 2026-12-28 the device's own code (`test_idf_wifi --site`, behind a small relay for TLS) fetched a continent from the live website, whole. The map service could not be reached from the agent's workspace, only its public source.

**Real data for looking at it** (never in this repository: Open Database License): Planetiler 0.9.3 (a release on GitHub) makes it from an OpenStreetMap extract: `java -Xmx2g -jar planetiler.jar --osm-path=X.osm.pbf --output=X.pmtiles`. Small extracts are in the test data of public projects: Monaco in Planetiler, Utrecht and Harrisburg in Valhalla. Where its other sources (Natural Earth, water polygons, lake names) cannot be fetched, empty shape files stand in for them. Give the result to `map::Viewer` as `MESHABLE/MAPS/x.pmtiles` in a `sim::MapCard`.

Found on the way: the right edge of a tile lost part of its lines; farmland hid towns; escaped slashes in the service's answer; a broken grid that threw points farther than whole numbers reach (the search for bad input, now a test); and the packed tiles above, found only by reading the service's source.

## Not done

- Streets that broke off for good begin anew with the next press: only whole areas are kept.
- How fast it is on a device: not measured. Since v0.1.269 the window of a connection is 46 KB instead of 17, a job of the card's task waits for data up to three times, and the Wi-Fi uses the narrow channel, which is heard farther; each is reasoned, none was measured on a device.
- Names in other than Latin letters: the data has a Latin name for most places, which is used; what has none is left out.
- One-way streets, house numbers, contour lines, a search for a street.

Ledger entry: [Durable ledger](../../../.uai/long-term-memory.uai) (`dualmesh.streets-on-the-device`).
