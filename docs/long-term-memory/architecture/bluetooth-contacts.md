# Bluetooth contacts — v0.1.213

Back: [progress](../../../.uai/progress.uai), [next actions](../../../.uai/next-actions.uai), [ledger](../../../.uai/long-term-memory.uai).

## Product direction

Owner direction, 2026-12-19: the first message must be easy. Two devices side by side turn on Bluetooth, connect and know each other; once in each other's contacts, a device can message the other on any network or all networks. Device settings matter: when two devices are not set compatibly (frequency and so on), the pairing still imports and saves the contact, warns that this device does not match the other's profile and asks "Would you like to switch to their settings?"; a message received from that device updates the record so it is no longer a mismatch.

Owner choices for this round (2026-12-19): test devices are a Pager and a T-Deck Plus; Bluetooth first. Pairing also records each device's LoRa settings, so the later Meshtastic and MeshCore transports do not require pairing again.

## Implemented contract

| Area | Behavior |
|---|---|
| [Byte helpers](../../../firmware/core/include/meshable/contacts/wire.hpp) | Bounded little-endian reader/writer, printable-ASCII text fields, CRC-32 for storage integrity only. |
| [Radio settings](../../../firmware/core/include/meshable/contacts/radio_settings.hpp) | Meshtastic region/preset/slot and MeshCore frequency/bandwidth/SF/CR per device. Region table (34 regions, ranges, licensed bands, per-region preset lists) transcribed from Meshtastic firmware efdecd36; UA_868 omitted (no definition there); VERY_LONG_SLOW in no list. MeshCore channel match ignores coding rate. One MeshCore preset: official USA/Canada (Recommended) 910.525 MHz, 62.5 kHz, SF7, CR5. `Match`: unset, same, heard, different, they_unset, we_unset, unsupported. |
| [Card and frame](../../../firmware/core/include/meshable/contacts/card.hpp) | Card v1 (`MC`, id[16], model, firmware, name ≤ 20, TLV extensions) ≤ 128 bytes; frame v1 (`MM`, id u64, text ≤ 200, sender settings TLVs) ≤ 231 bytes, one ATT write at MTU 247. Unknown TLVs skipped; duplicates, wrong lengths and truncation rejected. |
| [Contact book and record](../../../firmware/core/include/meshable/contacts/book.hpp) | 16 contacts, one per device id and per address; re-pairing refreshes. `heard` bit per network, cleared when either side's settings change. `Saved` record (`MBK` v1 + CRC-32) holds identity, Bluetooth on/off, own settings and contacts; every corruption or truncation returns `corrupt` with nothing partial. |
| [Chat log](../../../firmware/core/include/meshable/contacts/chat.hpp) | 48 RAM entries; undelivered outgoing never evicted. Retry backoff 10/20/40/60 s up to 15 minutes; busy retries in 2 s; rejected/security/invalid fail at once; contact heard from → retry now. Duplicate suppression over the last 32 arrivals. Message id assigned at first send. |
| [Link and store boundary](../../../firmware/core/include/meshable/contacts/link.hpp) | `Link` commands (start, stop, publish, trust, discover, pair, confirm, send, forget, random) and events (started, start_failed, found, code, paired, pair_failed, received, delivered, not_delivered). `Store` load/save. |
| [App](../../../firmware/core/include/meshable/contacts/app.hpp) | 40-column text UI with six abstract keys; from v0.1.214 each view is a `ui::Page` laid out per device (8 legible rows on the Pager, 13 on the T-Deck Plus; see the [UI foundation](ui-foundation.md#devices)). Views: list, pairing, compare, contact, remove, chat, settings, pick. Pairing settles 1.5 s on a single peer, then the lower address connects; the higher one takes over after 8 s; several peers → user chooses. Unsolicited codes are declined, unsolicited bonds forgotten, own id refused. Paired contact always saved; if any network mismatches, the compare view offers "Switch to their settings?" with the band and legality notice (license note for amateur bands). Received frames refresh the sender's settings. `heard()` lets future LoRa adapters mark a network working. |
| [NimBLE adapter](../../../firmware/native-idf/main/idf_bluetooth.cpp) | ESP32-S3 BLE only; LoRa untouched. All NimBLE calls on the host task via a command queue; events via a second queue. LE Secure Connections, numeric comparison, bonding with ID keys in NVS; legacy pairing off. GATT service `ebd96e0e-b872-4e4a-80be-35d8cdd11ebf`: card (read), hello (write), inbox (write), all encrypted + authenticated. Pairing marker UUID `247a6b8e-00c7-4929-9c00-9d537a7069b7` in pairing adverts only, name in scan response only. Outside pairing: non-discoverable, no name, untrusted connections dropped. Incoming writes are acknowledged only if the event fits in the queue. 20 s send and 40 s pairing guards. |
| [NVS store](../../../firmware/native-idf/main/idf_contact_store.hpp) | Namespace `meshable`, key `contacts`; standard NVS recovery on no-free-pages or new-version. |
| Pager | `B` on Home opens the app; wheel and keys routed by the [controller](../../../firmware/boards/lilygo/tlora-pager-lr1121/app/controller.hpp); [runtime](../../../firmware/native-idf/main/idf_pager_runtime.hpp) services it every loop, header `BT OFF/ON/n NEW | LORA OFF`, the app title replaces the brand while open, Home row 12 hint with unread count, a new message or pairing code wakes the screen; Energy Saver and Screen off shortcuts keep working inside the app. |
| T-Deck Plus | [Session](../../../firmware/native-idf/main/idf_tdeck_plus.hpp) opens on Bluetooth contacts; notes are the last item, followed by Set up SD card while an unprofiled card is inserted; trackball pulses (GPIO 3/15/1/2, threshold 3) navigate, left is back; status row shows version and LoRa/GNSS off; a message or pairing code lights the screen. |

## One person, one entry (v0.1.251)

LoRa hears a device before its card is known, so it is listed under an ID made from its address there: "MC" and the first 14 bytes of the MeshCore key, or "MT" and the Meshtastic number (`heard_id`). Up to v0.1.250 the same person appeared a second time after pairing, and two devices that were paired on Meshtastic and then both switched to MeshCore saw each other twice, because their cards were older than their MeshCore keys.

- **When they become one** (`App::one_person`): with the card that comes from pairing, a join code or a saved list. Messages, unsent words, what was heard on which network and the place on the screen go along.
- **How a key is learned:** a Bluetooth message carries the sender's MeshCore key where the whole stays one write of 231 bytes, that is with texts of up to 166 characters. Older versions skip what they do not know, so it is safe to talk to them. A key that is known is replaced only by pairing again.
- **A full list** (16) no longer refuses to pair somebody who is on it already.

Tests: [`test_one_person.cpp`](../../../firmware/tests/test_one_person.cpp), [`test_upgrade.cpp`](../../../firmware/tests/test_upgrade.cpp).

## Every message once, and as often as it was written (v0.1.251)

A message can come more than once: over Bluetooth and LoRa, again because its receipt was lost, or as a copy that others passed on. Up to v0.1.250 the device compared words: the same text as the last one from that person within two minutes was dropped. **So "ok" written twice arrived once while both were called delivered,** and a copy that came later, or after another message, was shown again. Now the number of the message decides (`Chat::known`).

- **Meshtastic:** the packet ID is the lower half of the ID the message has over Bluetooth, in every version so far.
- **MeshCore:** a packet has no ID, only its time and its words. A Bluetooth message to somebody on MeshCore carries that time (extension 5 of the frame; older versions skip it), so both copies give the same number (`core_number`). Two messages of one second stay two.
- **The missing key** (Meshtastic): told that we lack their key, the sender sends the message again under another number. We can read a late copy of the first one as well; the second of the two is dropped (`told_before`), any other repeated words are news.
- **A radio that fails after the packet went out:** a channel message on MeshCore keeps its time when it is sent again, so everybody recognises it.
- The last 64 numbers are kept, until a restart.

Tests: `the_same_words_twice` and `the_same_message_by_both_ways` in [`test_one_person.cpp`](../../../firmware/tests/test_one_person.cpp), `refused_and_sent_again` in [`test_mesh_relay.cpp`](../../../firmware/tests/test_mesh_relay.cpp), and the rule "nothing is shown twice" in [`test_long_run.cpp`](../../../firmware/tests/test_long_run.cpp).

## Security and privacy

Numeric comparison protects pairing against a relay in the middle only if both users compare the codes. Encryption keys come from the bond. The adapter accepts the card exchange only on an authenticated link and messages only from trusted addresses on an authenticated link. While Bluetooth is on the device uses its fixed public address, so a nearby scanner can recognize it over time; Bluetooth starts off and the app turns it off on request. Contact records are not encrypted in NVS. The web installer erases the whole chip, which clears contacts and bonds.

## Verification

- Host: `contacts_contract` (codecs, table, settings, book, record corruption, chat policy), `contacts_app_two_device` (two simulated devices: pairing, rejection, the owner's mismatch → switch → message clears scenario, licensed bands, preset rules, delivery/out-of-range/retry, Bluetooth off queueing, removal refusal, timeouts and choice lists, unsolicited events, heard proof, storage faults, full book, screen cleanliness), Pager runtime integration (B key, pairing through real key events, header, Home hint, wake on message) and `tdeck_contacts_stub_integration` (trackball interrupts, notes round trip, pairing with a simulated Pager, wake on reply).
- All host tests pass in release, UBSan and ASan profiles. ESP-IDF 5.5.6 Pager and T-Deck images build with zero warnings: Pager 821,728 bytes and T-Deck 702,176 bytes in the 1 MB factory partition; Pager static DIRAM 172,555 of 341,760 bytes.
- v0.1.243 host: the real adapter (`idf_bluetooth.cpp`) runs in `test_idf_bluetooth` against a NimBLE stand-in (`tests/idf_stub/nimble_stub.hpp`; API shape and callback order only, no radio). Rules fixed and pinned there: every accepted send gets exactly one result; Delivered only when the other device accepted that message (a message timed out on a link they opened closes that link, because NimBLE waits 30 s for an answer and our limit is 20 s); a code is compared on the connection that makes a contact, a leftover bond is not enough, and choosing a device to pair with first deletes any old bond (so if pairing again with a contact fails, pair once more before messaging them); a bond is dropped however a pairing with a non-contact ends; a contact pairing again on a link that carries our message ends that message with "busy"; anyone who connects and is not secured, or does not finish pairing, is closed after 45 s; a NimBLE host that refuses to stop is not started again until restart.
- Not verified: any over-the-air Bluetooth behavior, real pairing between two devices, range, power use, NimBLE stop/restart on hardware and trackball feel. The simulated link models the adapter's promises; it is not the radio.

## Next steps

1. Owner hardware test: pair the Pager and T-Deck Plus, compare codes, exchange messages, try out-of-range retry, Bluetooth off/on and contact removal; report the boot log if anything fails.
2. Done in v0.1.219: the web installer's **Keep contacts and settings** option (on by default) reads the device's partition table and skips the full chip erase when it is byte-identical, so NVS (contacts, pairings, device ID, name, settings) survives an update; a different layout, or the box unticked, erases everything after confirmation. The firmware store erases NVS only on an NVS format change (`ESP_ERR_NVS_NEW_VERSION_FOUND`, e.g. a future ESP-IDF major update). Checked by `backend/tests/check_experimental_install.js` (keep and layout scenarios); not run against a real device.
3. Meshtastic part done in v0.1.215 on the Pager LR1121 (Send by: Auto / Bluetooth / Meshtastic / All, `App::heard()` from LoRa, cards carry the Meshtastic node); see [Meshtastic LoRa and join tags](meshtastic-lora-and-join.md#implemented-contract). Still open: MeshCore transport, card refresh over Bluetooth when devices meet.
4. Unify the Pager's per-network workspace contacts with these person-centric contacts.
5. Consider resolvable private addresses for Bluetooth privacy, and a larger app partition before adding LoRa stacks.
