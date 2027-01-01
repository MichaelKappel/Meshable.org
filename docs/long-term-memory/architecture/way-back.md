# The way back

Status: current for v0.1.260 (2026-12-28), sharing added in v0.1.263. Everything here was tested on a computer: against a simulated walker with a noisy receiver, simulated and real files, pulled and exchanged cards, damaged files, and as builds for both devices. No device has run it.

The owner, 2026-12-28, 14:57: "Also I have need to find my way back before so there needs to be a way to turn on the map tracking so you can follow your root back the way you came."

## Implemented contract

- **Track my route** is the second row of **Places and map**, and **T** on the map. It starts at once, with whatever the receiver hears. **Stop tracking** ends it. While it tracks or leads, the receiver stays on, red footsteps stand at the top left of every page, and the contacts list says "tracking".
- **Take me back** leads to the start along the way that was walked: how far it still is, which way to go, when to turn and to which side. On the map the way is a violet line, what is behind is white, an arrow points on, **S** is the start, and a plate at the top says what to do now.
- **Never a short cut.** A loop is walked back as a loop. Two legs of a mountain path may be ten metres apart and a cliff between them; the device does not know. Whoever takes a short cut is found again where they meet the way.
- **Beside the way** three places one after the other: a chime of three notes down (`Chime::astray`), a long shake on the Pager, and the distance and direction to the way. Walking along it the wrong way for 50 m says so. How far off still counts as on it depends on the receiver: 2.5 times its own error, at least 25 m, at most 80 m.
- **Kept on the card as it is walked,** `MESHABLE/ROUTES/NOW.gpx`: a GPX 1.1 file other programs can open. A few places at a time or after 20 s; a battery that runs out loses no more than that. After a restart the device goes on tracking or leading by itself. A new route gives the old one its day as a name; **Older routes** lists up to 32, and GPX files of others put into that folder (tracks and routes).
- **Without a card** it is known until the device is switched off, and the page says so.
- **Nobody gets it unless its owner says so** ([sharing a path](sharing-paths.md#implemented-contract), since v0.1.263). It is not in the boot log, not on the website. It is never written onto a card that is not the one it is on: a card is somebody's identity, and a friend's card in this device gets nothing (`WayKeeper::Card::other`). A card on which it is walked goes on where it was. **Delete it** removes it here and on the card, also when that card is out just now.
- The file is not encrypted, like everything on a card (the owner's choice).

## What is remembered

Not every second: places where the way bends by more than 2.5 m or the receiver's error, and one every 100 m; the last one follows the walker. Room for 4,096, more than a day on foot. When it is full, those that matter least go, never the ends. What the receiver says while standing still, and jumps nobody can walk, are left out. A piece that was not heard is marked as a gap (a new `<trkseg>`), drawn like the rest, and followed with more patience.

The state is a word of nine letters in the file's `<cmt>`: `recording`, `back home`, `following`, `stopped  `. It can be changed in place; everything else only grows at the end. A file that is not as this program writes it (cut, damaged, tags that do not match) is read as far as it goes and then written anew beside itself, `NEXT.gpx`, which takes its place when it is whole.

## Files

| What | Where |
| --- | --- |
| The way, what is kept of it, and leading along it: arithmetic only | `firmware/core/include/meshable/place/way.hpp` |
| The file on the card, restarts, older ones, other people's cards | `place/way_file.hpp` |
| Its page | `contacts/way_page.hpp`; rows, map title and plate in `contacts/place_pages.hpp` |
| Places from the receiver, note and chime, on whatever page the owner is | `contacts/app.hpp`, `service_way` |
| The line, the start, the arrow, the plate | `ui/picture.hpp`, `contacts/map_page.hpp` |
| Small files that grow, on a real card | `firmware/native-idf/main/idf_portable.hpp`: `SdFiles::make`, `put`, `rename`; job `way_work` |

Program: Pager 1,770,656 bytes (44 % of its place free), T-Deck Plus 1,661,184 (47 %). `places::Way` has 115 KB and `WayKeeper` 6 KB: both in the outer memory (`native_memory::outer`), never on a stack. The card's task writes the way after identity and messages and before it draws a map.

## Why it is so

- **On from where it was.** The next place is looked for near the last one along the way, no farther than somebody can have come. Only after three places that fit elsewhere it goes there. Else a path with hairpin bends would jump between its legs.
- **After a break at the end nearest to the goal,** if the way passes a spot more than once, the part with more left to walk is taken: then nothing is left out.
- **GPX and not a format of our own:** a phone, a hiking program or a rescue service can read it, and the user can bring a way from elsewhere.
- **One bad read is not a way that is gone:** three tries, as for the identity. A file that could still not be read keeps its place under another name.

## Tests

`way_back` (`test_way.cpp`): bends, loops, hairpins, gaps, the date line, a full memory, noisy receivers; 300 random walks there and back, of which 299 arrived. `way_on_card` (`test_way_file.cpp`): a write cut after any byte, damage, files of others, exchanged cards. `way_home` (`test_way_home.cpp`): whole devices from their pages, over a restart. `identity_files`: the device's own card code with real files, each call failing once, a walk while a map goes to another card. The search for bad input has the target `routes` (`tools/fuzz.py --only routes`); it found that the state was written over the beginning of a damaged file.

## Not done

- Heights, speed, and a list of what was walked in total.
- A warning when the battery will not last for the way back.
- A compass: the devices have none. "Go east" is a direction on the map; "left" and "right" are meant along the way.

Ledger entry: [Durable ledger](../../../.uai/long-term-memory.uai) (`dualmesh.way-back`).
