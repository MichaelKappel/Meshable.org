# SD-first state and device preferences

Back to [durable memory ledger](../../../.uai/long-term-memory.uai). Owner directive recorded in 0.1.18; the preference journal below is host tested only; cards as identities are in use on the devices ([below](#sd-card-identities)).

## Product directive

Prefer microSD for persistent user data so an OS update or reflash can retain state. Treat internal flash as exceptional boot/recovery or hardware-bound storage, not an automatic mirror or silent fallback. A firmware install must not format the SD card or delete its user files. Expose saved, missing, invalid, unsupported, unavailable, recovered and failed states. Back up the card before updates; removable storage can fail and firmware updates do not guarantee preservation. Restore only compatible records; do not silently downgrade or overwrite a newer schema. This owner instruction is captured in decisions and constraints; protected anchors are unchanged because no explicit edit to them was requested.

## Implemented host contract

- [Preferences](../../../firmware/boards/lilygo/tlora-pager-lr1121/app/preferences.hpp): 16-byte MSP v1 record, byte fields for brightness (25/50/75/100), volume (0/20/40/60/80/100), keyboard illumination, explicit mute and Energy Saver, reserved bytes zero, little-endian CRC32. No secrets. Defaults 75%, 60%, light on, mute off, Saver off. The active network and queues are not persisted or activated on restore.
- [Controller](../../../firmware/boards/lilygo/tlora-pager-lr1121/app/controller.hpp) and [frame](../../../firmware/boards/lilygo/tlora-pager-lr1121/app/frame.hpp) expose editable settings, Save to SD and Reload from SD requests; Saver is also directly toggled from home/shortcut. User-selected mute/volume are independent of Saver. Presentation applies volume/mute and brightness; physical illumination remains intent only. Save is explicit; no writes in the mandatory radio/notification loop. Changed value invalidates a pending settings token (including reload); only matching completion may clear dirty or replace live state. Reload intentionally replaces live settings only when the request is still current.
- [SD journal](../../../firmware/boards/lilygo/tlora-pager-lr1121/storage/sd_settings.hpp): two fixed slots, each 24 bytes (16 preference bytes, nonzero 32-bit little-endian generation, outer CRC32 over first 20 bytes). Select newest valid generation; equal generations with different content are rejected. Never wrap generation. Write older or empty slot, read back exact bytes; unchanged values avoid physical writes only after reading the current card. Failed/torn write can leave older valid slot readable. If another slot is malformed, report recovered older settings and prohibit writes until explicit repair. Intact unknown current-size schema or inaccessible slot prevents selection; no automatic format, repair, deletion or migration. CRC detects accidental corruption, not authentication or adversarial modification.
- [Arduino FS candidate](../../../firmware/boards/lilygo/tlora-pager-lr1121/storage/arduino_sd.hpp): fixed `/meshable-prefs-a.bin` and `/meshable-prefs-b.bin` on the mounted card, no SPI/SD initialization, mount or unmount. This adapter accepts an already-mounted filesystem and an explicit attach call from the board owner. SDK `exists()` cannot distinguish every I/O failure from absence; require verified mount/media identity, serialized access, and detach on removal/fault before using this adapter physically. `flush` and readback are not power-cut durability guarantees. The current sketch never attaches a filesystem. No physical board operation permitted.
- [Host directory adapter](../../../simulator/sd_directory.hpp): explicit existing private directory, fixed filenames, rejects nonregular slot entries/symlinks; intended for trusted local directories without concurrent writers. Linux uses the mounted-directory VFS owner; non-Linux retains the stream adapter. Simulator optionally loads on process start, then uses the common cooperative worker for save/reload outside `Runtime::tick`, preserves defaults when missing/unavailable/unsupported, and starts offline. Actual filesystem tests use a temporary directory; no personal data or real card.

## Persistent state roadmap

| State category | Preferred destination | Current status / required guard |
|---|---|---|
| Brightness, volume, keyboard light, mute, Saver | SD preference journal | Host tested; physical SD integration pending |
| Network profiles, channels, contacts, user settings | The identity file on the SD card (v0.1.236), or NVS with no card | Host tested; physical card test pending; a new card starts first-run setup, so region is chosen explicitly |
| Conversation history, inbox archive, drafts | SD append/rotation or versioned snapshots | Host bounded MSW and separate offline MSA shelf; production encrypted archive/index/retention and physical validation planned; no automatic replay |
| Pending outbox, delivery evidence | SD explicit recovery journal if implemented | Planned; never retransmit automatically after reflash; distinguish unknown outcome |
| Maps, media, exports and opt-in diagnostic logs | SD scoped directories | Planned; bounded storage and free-space checks, no default sensitive logging |
| Keys, identity credentials | On an identity SD card when one is in (owner decision 2026-12-22: unencrypted, portable); otherwise internal NVS | v0.1.236, host tested; an encrypted card option may follow; do not copy keys into repository |
| Bootloader, partition metadata, mandatory calibration and recovery | Internal flash as required by hardware/SDK | Must remain separately owned and reviewed |

## SD-card identities

Owner direction (2026-12-22): "you can have multiple SD cards with multiple identities and just switch the cards out to switch but every identity is a full one with networks and contacts and different settings for MeshCore and Meshtastic." With no card the base identity is used. Implemented in v0.1.236:

- [IdentityStore](../../../firmware/core/include/meshable/contacts/identity_store.hpp) is the app's store. With no card it passes every call to the NVS store. With a card it keeps the card's identity in RAM, so the app never waits on the card, and marks it changed for the card service.
- The identity file is `/card/MESHABLE/IDENT0.DAT` and `IDENT1.DAT`: "MSID", version 1, generation, payload length, records, CRC-32. Generation N goes to copy N % 2; the newest valid copy is read. A failed write is retried on the same copy after 2 s, so the other copy stays the last good one. Records: `contacts` (record v2), `meshkey`, `meshpeers`, `corepeers`, `corechans`.
- [Card service](../../../firmware/native-idf/main/idf_portable.hpp) reads both copies when a card goes in and writes on its own task; a write is checked against the card's CID first, so it never lands on another card.
- A card with no `MESHABLE` files starts a new identity (first-run setup). A card with files but no valid copy is never written; the base identity is used and the app says "Could not read the SD card identity."
- The [app](../../../firmware/core/include/meshable/contacts/app.hpp) switches when a card goes in or out: it waits for key work on the worker, saves what the radios learned, stops them and makes both nodes forget the old identity (`forget_identity`), switches the store and rebuilds itself. Airtime spent, the MeshCore clock and statistics stay with the device.
- The SD notebook no longer takes over the screen when a card goes in; on the Pager it opens with P in Device tools, and it is not offered on the T-Deck.
- Bluetooth bonds stay in device NVS: Bluetooth contacts on a card moved to another device need pairing again there.

## Conversations on the card (v0.1.252)

The owner's directive decides where messages may go: on the card, never silently into internal flash, and nothing is ever sent again by itself after a restart. So with an SD card identity the log of the last 48 messages is kept on that card; without a card it stays in memory and a restart ends it, as before.

- **Files.** `/card/MESHABLE/CHATS0.DAT` and `CHATS1.DAT`, in the container the identity uses ([card_file.hpp](../../../firmware/core/include/meshable/contacts/card_file.hpp)), magic "MSCH", up to 11,364 bytes. Since v0.1.253 of version 2, with the [time of each message](clock-and-message-times.md#times-of-messages); version 1 is still read, and v252 leaves version 2 alone. Files of their own, because firmware up to v0.1.251 refuses an identity file that is longer than it knows: such a card would have been "not readable" in the other device. Older firmware leaves the new files alone.
- **Payload** ([chat_file.hpp](../../../firmware/core/include/meshable/contacts/chat_file.hpp)): the device ID the messages belong to, then per message flags, state, failure, its number, its number on MeshCore if it came over Bluetooth, the other's ID and the text. Messages of another identity are not shown and are replaced. Not encrypted, like the keys on the card.
- **Reading.** Newest whole copy, damaged ones ignored. After a read error (three tries) or with a later format the card is used without conversations and its files stay as they are; My radio settings then says "Messages: kept until a restart".
- **Writing.** The app only says that the log changed; the card service encodes it straight from the log when the card is free, at most once a second, into its one buffer (11 KB of internal memory). Tries and pauses of a message on its way are not written. "Safe to move the card" waits for it.
- **After a restart** a message that was on its way is "Not sent" and goes only when the user presses send, with the same number, so a Meshable device that already has it shows it once. The numbers of what arrived are known again, so a late copy over the other network is not a new message.
- **Deleting** is real: one conversation from the contact, all from the settings, a contact or a channel with its messages, and the old channel's when another Meshtastic channel takes its place (they stood under the new name before). Both copies on the card are written then, so nothing is left in the older one.
- **When the 48 places are full** the longest conversation gives up its oldest message; until v0.1.251 the oldest of all went, and a busy channel pushed out what people had written.

Found by the tests of this: an error while looking for the end of a file counted as "longer than it should be", so one bad read brought back the older copy of an identity, or none; fixed for both kinds of files. Tests: `test_kept_chats.cpp` (format byte by byte, whole devices), `test_identity_files.cpp` (real files, a failure at every call, power lost after every byte, damage, later formats), `test_portable_profile.cpp`, and three of the six devices in `test_long_run.cpp` live with a card. Not run on a device: SD cards have never been reported from one.

## Physical acceptance

LILYGO hardware references describe FAT32 microSD up to 32 GB, CS GPIO21 and shared SPI with display, NFC and LoRa. Source: [product documentation](https://wiki.lilygo.cc/products/t-lora-series/t-lora-pager/), [quick start](https://wiki.lilygo.cc/products/t-lora-series/t-lora-pager/quick-start.html), [hardware reference](https://github.com/Xinyuan-LilyGO/LilyGoLib/blob/master/docs/hardware/lilygo-t-lora-pager.md). Candidate FS signatures reviewed against [Arduino ESP32 3.3.0 FS.h](https://raw.githubusercontent.com/espressif/arduino-esp32/3.3.0/libraries/FS/src/FS.h). No imported third-party library or approved pin configuration.

1. SD-01: after G0/G1 and authorization, verify exact board/card, rail and shared SPI owner, mount without format, verify media identity and remove/reinsert detection. Confirm no unauthorized writes.
2. SD-02: save settings and reboot, then approved firmware update/reflash without erasing SD; compare known records and restored UI settings. Confirm unrelated files unchanged. Retain an independent backup.
3. SD-03: interrupt writes, remove card, corrupt/truncate either slot, test unsupported schema, full/read-only filesystem and I/O error. Explicit visible status; never format or claim save without verification. Confirm old record can recover when physically possible.
4. SD-04: measure worst-case SD latency and SPI contention while both network modes are separately receiving/transmitting and sound runs with screen off/Saver on. Use a bounded worker and shared-bus lease; no blocking mandatory service. Essential state writes must not be silently disabled by Saver.
5. SD-05: before expanding history and profiles, verify schema migrations, privacy controls, backup/export/restore, key protection, rollback, and no unintended RF retransmission. Installer must preserve SD and explain backup/restore.

Storage preference does not relax charger safety, protocol authentication, explicit mute semantics or the protected energy directive. Physical card wear, FAT metadata integrity, power-cut survival and reflash persistence have not been proven.

Current shared [storage worker and schema compatibility proof](../reports/storage-worker-and-schema-proof.md#implemented-contract): owned snapshots and explicit phases. Superseding host task handoff supports exact ticket/phase synchronization and real host-thread execution, not a physical task proof. [Current task proof](../reports/storage-task-handoff-proof.md#implemented-contract).

Current [explicit baseline revalidation](../reports/storage-baseline-revalidation-proof.md#implemented-contract) separates accepted exact bytes from write eligibility and stale candidate reads; no automatic save, reload, repair or physical lease recovery.

[Offline archive shelf](../reports/offline-archive-shelf-proof.md#implemented-contract) extends diagnostic retention under same owner, awake offline only; no production privacy or target task proof.

Current native source candidate reuses the prepared offline raw owner for guarded FatFs and lease-bound VFS journals. No actual physical or private-data proof. [Mounted FAT candidate](../reports/native-mounted-fat-owner-proof.md#implemented-contract).

Current mounted journal refinement: one explicit replacement under the read-only claim; no truncate-before-check, exclusive create, checked close and readback. [Proof](../reports/native-journal-write-window-proof.md#implemented-contract).
