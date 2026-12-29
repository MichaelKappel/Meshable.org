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

Offered then: **Update and keep my data** when the layout is the same and the program is Meshable, or missing as after an interrupted installation; otherwise **Erase everything and install** in red. Another program with the same layout is erased too: Meshable's first layout is ESP-IDF's plain default, so an equal table does not prove that the saved data is ours.

- **Saved data is proven, not read.** The chip computes the MD5 of the saved-data partition before and after an update; the page compares the two. The data itself never reaches the browser.
- **An update writes the program beside the one that runs** and leaves alone what is the same: [two program places](#two-program-places-v01257).
- **Cancel and refusals leave the loader**, so the device goes on with what it had. The computer is kept awake while writing.
- **The version and board in the image** (`0.1.249-pager`, `0.1.249-deck`) come from `firmware/native-idf/CMakeLists.txt`, which reads `version.hpp`. `tools/build_native_idf.py` refuses an image that names itself differently. Images before v0.1.249 say only "1".

### Telling the boards apart

Both boards show the same USB identity and the same flash size. Until v0.1.248 the page said that the chip cannot tell them apart; it can. The T-Deck Plus uses an ESP32-S3 with 8 MB of octal memory in the package (FN16R8), the Pager one without: its 8 MB of quad memory sit beside the chip. Each firmware can only start its own kind.

- Pager: certain. Three install logs of the owner's Pager say `Features: Wi-Fi,BLE` without embedded PSRAM, and firmware built for quad memory runs there, which a chip with built-in octal memory would not allow.
- T-Deck Plus: from the maker's pages and the module's name; no log of a real one yet. So a chip without built-in memory on that page is a warning with a question. **The first T-Deck Plus install log settles it** (`Features: ... Embedded PSRAM 8MB`); then make it a stop.

### Saved data this firmware cannot read

ESP-IDF's examples erase the partition when it is full or in a newer format, and Meshable did the same until v0.1.249: contacts and keys gone without a word after going back to an older version. Now `IdfContactStore::open()` leaves it alone and `load()` answers `StoreRead::newer`, as it does for a contacts record with a version number above 2. The first screen then asks (`View::unreadable`): go on and save nothing, or erase and start new. Nothing is written in the meantime, neither contacts nor keys nor learned records; every save goes through `store_ok_`. The same holds for an identity on an SD card. **A change to a record that older firmware must not overwrite raises that record's version number.**

## More room for the program (v0.1.256)

Owner, 2026-12-27: "you May change the memory layout". Until then the agent had said that this erases every device once. It does not have to: saved data stands before the program, so what comes after it can change. v0.1.256 gave the one program partition 3 MB instead of 1. `device-check.js` knows every earlier layout by its rows (`FORMER`); if the program there is Meshable, or was cut off, the page offers Update and keep my data and writes the new layout last. v0.1.256 was never deployed before the next step, so no device is known to have its layout.

## Two program places (v0.1.257)

Before, an update overwrote the only program: a pulled cable or a version that does not start left a device that needed the installer. Now the version before stays on the device and comes back by itself.

- **The layout** is `firmware/native-idf/partitions.txt`: `nvs` 0x9000, 24 KB; `phy_init` 0xf000, 4 KB; `ota_0` 0x10000 and `ota_1` 0x310000, 3 MB each; `otadata` 0x610000, 8 KB, ESP-IDF's record of which one starts. 10 MB have no name yet.
- **The record** has two rows, each alone in its sector: a number, a state and a checksum of the number. Odd numbers mean the first place, even ones the second; the highest one counts unless its state says that it was called off. No row: the first place, as after an installation that erases everything; the bootloader then writes the first row itself.
- **The installer** (`choose` and `inspect` in `device-check.js`) reads both rows twice, takes the place of the program that is known to run as untouchable, and writes in this order: program into the other place, checked by the chip's checksum; the bootloader, only if its checksum differs; one row that names the new program, state NEW, read back; and last the layout, only if it is another one. A row that was never kept (NEW, on trial, called off) does not count as running: the next update goes over it.
- **What a stop leaves.** During the program and the row, which is nearly all of the time, the version before still starts, and the page says so and restarts the device into it. Only while the bootloader (20 KB) or the layout (4 KB) is written can the device be left without a start; both happen in the update to v0.1.257 and later only when they change. The next try finds the saved data in every case.
- **The trial.** `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`: the bootloader starts a NEW program once and calls it off at the next start that has not heard from it. The firmware (`meshable/update.hpp`, `idf_update.hpp`) keeps itself 15 s after the first screen, with the radio on. Until then it gives itself three starts, by setting the row back to NEW and counting in the row's unused label: opening or closing the USB port can reset an ESP32-S3, the page asks for RST when a screen stays dark, and a device can be switched off. A program that dies before that code is called off after one start.
- **What people see.** On the device "Updated to X. Leave it on for a moment." or "X did not run well. Back on Y.", once; in the log `Program: ...`; in the check `start look: ...`. The page says "The device keeps the new version", or that it went back; for a version before v0.1.257 it takes that from the `Check: Meshable ...` line.
- **Both versions use the same saved data.** A version that changes a saved format must leave data the version before can read until it is kept (rule in [constraints](../../../.uai/constraints.uai)).
- **The next layout** keeps `nvs` and the first program place where they are and adds the present rows to `FORMER`.

Checks: `test_idf_boot` (keeping, three starts, going back, with a model of the bootloader), `check_device_check.js` (15 records, every layout, torn layouts), `check_experimental_install.js` (a stop at each write), `tools/check_installer.py` in Chromium (seven histories; four kinds of update stopped at many points, each compared with ESP-IDF's rules), and `tools/emulator.py`, which starts the real bootloader: nine cases from a version that runs well to one that crashes, is damaged or is incomplete, and with `--starts` the flash images that `check_installer.py --keep` left of stopped updates. No real device has made the step.

## Reading the flash (v0.1.261)

`loader.readFlash` is only called through `deviceCheck.read`: it takes the 16 bytes of MD5 with which Espressif's loader ends each read and compares them. Without that, the loader is still sending them when the next question arrives, and does not hear it; three seconds later the page gives up. Seen on the owner's Pager with v0.1.260 (2026-12-28), and with the same loader in the emulator. A newer esptool-js (0.8) waits by itself; `read` must go when the library changes, or it waits for a second checksum. 0.8.x was a few days old and brings another loader, so 0.7.1 stays until a round tests the change.

The check only reads. After an unclear answer it starts once more from the beginning; if that fails, the log names the question and the device is started again.

`tools/check_loader.py` runs the page against the real ROM and loader of an emulated ESP32-S3 in download mode: an update from each of the two layouts and a fresh installation. `tools/sim_esp32s3.js` stays the faster test of many cases; what it answers has to be compared with the real loader whenever the page asks something new.

## Not adopted from A09

- 64 KB for saved data (A09-REQ-11): still 24 KB. A second partition for it can join the layout the way the second program place did.
- Automatic retry without compression (A09-REQ-13): the reported failure (espressif/esptool-js#255) has not been seen in the owner's installs.
- Chip revision against the image header: the bootloader refuses by itself and every known ESP32-S3 is in range.

## Verification

`backend/tests/check_device_check.js` (binary layouts with the report's test vectors, every refusal, 30 answers of a device), `check_experimental_install.js` (34 flows with doubles), `tools/check_installer.py` (18 scenarios in Chromium with `tools/sim_esp32s3.js`; the flash is compared byte by byte, and before the decision it must be untouched). Real images: `--images DIR --deck-images DIR`. Firmware side: `test_idf_contact_store`, `test_contacts_app`, `test_identity_store`, and once in the emulator against ESP-IDF's real storage code: with page headers of a newer format nothing in the partition changes, `load()` says `newer`, and after `start_over()` it reads empty and saves.
