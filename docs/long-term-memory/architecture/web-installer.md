# Web installer: what it checks before it writes

Status: built and tested in v0.1.249 on a simulated ESP32-S3 with the real page, the real esptool-js and this round's real images. Not run on a device yet. Source: research report A09 (sections S04 to S09 read in full on 2026-12-25), the vendored esptool-js 0.7.1, ESP-IDF 5.5.6 and the owner's own install logs. Back: [pointer ledger](../../../.uai/long-term-memory.uai), [operations](../../../.uai/operations.uai).

## Implemented contract

`backend/app/static/device-check.js` looks at the connected device, `experimental-install.js` shows what it found and waits for one of two buttons. Until then nothing is written or erased, whatever the boxes say. After the installation, and with Monitor USB, `device-health.js` shows what the device reports about its own parts ([device check](device-check.md#the-lines-in-the-boot-log)); a part that fails there is no failed installation.

| Step | How | When it stops |
| --- | --- | --- |
| The build against itself, before USB | Partition table, program name and sizes of the downloaded images | The images would touch saved data, do not fit, or are not this version and board |
| Chip lock | `GET_SECURITY_INFO`: flash encryption (odd number of bits in the counter), secure boot, restricted downloads | Any of them. Writing plain images to such a chip can make it unusable for good |
| Flash size | Flash ID | Less than 16 MB, or no answer |
| Right board | Memory built into the chip, from its fuses | A chip with built-in memory on the Pager page. On the T-Deck Plus page a chip without it is only a warning (below) |
| Layout | The chip's own MD5 of the partition table; read back only when it differs | The bytes are equal but the checksum is not: USB cannot be trusted |
| Installed now | First 288 bytes of the program: name, version, board | Never; it decides what is offered |

Offered then: **Update and keep my data** when the layout is the same and the program is Meshable, or missing as after an interrupted installation; otherwise **Erase everything and install** in red. Another program with the same layout is erased too: Meshable's layout is ESP-IDF's plain default, so an equal table does not prove that the saved data is ours.

- **Saved data is proven, not read.** The chip computes the MD5 of the saved-data partition before and after an update; the page compares the two. The data itself never reaches the browser.
- **An update writes two images, not three.** The layout is the same by definition, so its sector is left alone; a cable pulled in that moment would have cost the way to the saved data.
- **Cancel and refusals leave the loader**, so the device goes on with what it had. The computer is kept awake while writing.
- **The version and board in the image** (`0.1.249-pager`, `0.1.249-deck`) come from `firmware/native-idf/CMakeLists.txt`, which reads `version.hpp`. `tools/build_native_idf.py` refuses an image that names itself differently. Images before v0.1.249 say only "1".

### Telling the boards apart

Both boards show the same USB identity and the same flash size. Until v0.1.248 the page said that the chip cannot tell them apart; it can. The T-Deck Plus uses an ESP32-S3 with 8 MB of octal memory in the package (FN16R8), the Pager one without: its 8 MB of quad memory sit beside the chip. Each firmware can only start its own kind.

- Pager: certain. Three install logs of the owner's Pager say `Features: Wi-Fi,BLE` without embedded PSRAM, and firmware built for quad memory runs there, which a chip with built-in octal memory would not allow.
- T-Deck Plus: from the maker's pages and the module's name; no log of a real one yet. So a chip without built-in memory on that page is a warning with a question. **The first T-Deck Plus install log settles it** (`Features: ... Embedded PSRAM 8MB`); then make it a stop.

### Saved data this firmware cannot read

ESP-IDF's examples erase the partition when it is full or in a newer format, and Meshable did the same until v0.1.249: contacts and keys gone without a word after going back to an older version. Now `IdfContactStore::open()` leaves it alone and `load()` answers `StoreRead::newer`, as it does for a contacts record with a version number above 2. The first screen then asks (`View::unreadable`): go on and save nothing, or erase and start new. Nothing is written in the meantime, neither contacts nor keys nor learned records; every save goes through `store_ok_`. The same holds for an identity on an SD card. **A change to a record that older firmware must not overwrite raises that record's version number.**

## Not adopted from A09

- 64 KB for saved data (A09-REQ-11): changes the partition table, so every device would have to be erased once. Worth it only together with a larger program partition or a second slot.
- Two program slots (A09-REQ-14): the program takes 872 of 1,024 KB; the flash has room, but the same one-time erase applies.
- Automatic retry without compression (A09-REQ-13): the reported failure (espressif/esptool-js#255) has not been seen in the owner's installs.
- Chip revision against the image header: the bootloader refuses by itself and every known ESP32-S3 is in range.

## Verification

`backend/tests/check_device_check.js` (binary layouts with the report's test vectors, every refusal, 30 answers of a device), `check_experimental_install.js` (34 flows with doubles), `tools/check_installer.py` (18 scenarios in Chromium with `tools/sim_esp32s3.js`; the flash is compared byte by byte, and before the decision it must be untouched). Real images: `--images DIR --deck-images DIR`. Firmware side: `test_idf_contact_store`, `test_contacts_app`, `test_identity_store`, and once in the emulator against ESP-IDF's real storage code: with page headers of a newer format nothing in the partition changes, `load()` says `newer`, and after `start_over()` it reads empty and saves.
