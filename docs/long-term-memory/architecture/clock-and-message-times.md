# The time and when messages came

How a device without internet knows what time it is, and what it does with it. Built in v0.1.253; tested on the host, in target builds and with a simulated installer, **not on a device yet**. Back: [architecture](../../../.uai/architecture.uai), [ledger](../../../.uai/long-term-memory.uai).

## Implemented contract

- **Nothing is invented.** Without a source the time is not known: nothing shows a clock, and messages say how long ago they came. A message kept on a card without a time shows none.
- **Four sources, the better one wins:** GPS, the user's computer, the user's own hand, a device nearby. The user's hand is always taken, and a computer or GPS may correct it afterwards. A time before 2026-12-01 or from 2040 on is not believed from anybody.
- **Devices nearby are weak evidence.** Taken only as stock Meshtastic takes them: from a position packet on our own channel whose location source is a GPS receiver. The first one is believed; after that it takes two different devices that agree within two minutes to change it.
- **MeshCore adverts are no source for what is shown.** Their time may be a clock that was never set, and companions follow each other's adverts forward, so two that agree prove nothing.
- **Nothing depends on the time** but what is read and MeshCore's time stamps: not keys, not permission to send, not delivery, not retries. Those keep using milliseconds since the start.
- **For the time, only the time is taken** from GPS and from position packets. Places are another matter since v0.1.255: [places and maps](places-and-maps.md#implemented-contract).
- **The device is only told the time over USB,** and since v0.1.254 asked for its [report](device-check.md#implemented-contract). Two lines in a fixed form; everything else on that port is passed over.
- **Settings of the time belong to the device,** not to an identity or a card: zone, whether the user picked it, 12 or 24 hours. A zone the user picked is never changed by a computer.

## Files

| Part | File | Notes |
| --- | --- | --- |
| Days and hours | [`clock/calendar.hpp`](../../../firmware/core/include/meshable/clock/calendar.hpp) | Integers, no system library |
| Zones | [`clock/zones.hpp`](../../../firmware/core/include/meshable/clock/zones.hpp) | Offset plus one of four summer time rules in three bytes; 41 places |
| Whom to believe | [`clock/clock.hpp`](../../../firmware/core/include/meshable/clock/clock.hpp) | |
| Clock chip | [`clock/pcf85063.hpp`](../../../firmware/core/include/meshable/clock/pcf85063.hpp) | Registers only. UTC; the free byte 0x03 holds `0xA0` plus the source, other firmware's time is not used |
| GPS | [`clock/nmea.hpp`](../../../firmware/core/include/meshable/clock/nmea.hpp) | RMC lines with a fix and a right check sum |
| USB | [`clock/usb_line.hpp`](../../../firmware/core/include/meshable/clock/usb_line.hpp) | `MESHABLE-TIME 1 <Unix> <minutes east> <rule 0-4> <12 or 24>`; since v0.1.254 also `MESHABLE-CHECK 1` ([device check](device-check.md#the-lines-in-the-boot-log)) |
| Policy | [`clock/keeper.hpp`](../../../firmware/core/include/meshable/clock/keeper.hpp) | `Board` port with everything optional; tries, pauses, log lines |
| Hardware | [`idf_time.hpp`](../../../firmware/native-idf/main/idf_time.hpp), [`idf_gps.hpp`](../../../firmware/native-idf/main/idf_gps.hpp) | in both images since v0.1.255 (the serial driver costs 14 KB); on the Pager the receiver is switched on only for a place |
| Screens | [`contacts/time_pages.hpp`](../../../firmware/core/include/meshable/contacts/time_pages.hpp) | The first page that is a class of its own beside `App`; keys in [`contacts/keys.hpp`](../../../firmware/core/include/meshable/contacts/keys.hpp) |
| Messages | [`contacts/chat.hpp`](../../../firmware/core/include/meshable/contacts/chat.hpp), [`contacts/chat_file.hpp`](../../../firmware/core/include/meshable/contacts/chat_file.hpp) | `Entry::when`, `stamp()`; card files of version 2 |
| Installer | [`device-time.js`](../../../backend/app/static/device-time.js) | Finds the rule of the computer's zone by comparing a year of it with the four rules |

## Times of messages

- A message of this run gets its time from how long ago it was, so one that came before the clock was set is dated afterwards, and a clock that is corrected corrects it too. A message from a card keeps what the card says.
- Card files `CHATS0/1.DAT` are version 2, with four bytes more per message. Version 1 (v252) is read and written anew with the next change. v252 sees version 2 as "newer", leaves the card alone and works without messages on it; nothing is lost by going back.
- A corrected clock writes the card again only when it was more than a minute off.
- MeshCore: with a known time every stamp is the real one, still never the same twice. A clock that others had pushed more than ten minutes ahead comes back. Without a known time the old rule stays: forward to the newest advert heard.

## Hardware facts and where they come from

| Fact | Source |
| --- | --- |
| T-LoRa Pager: PCF85063A at I2C 0x51, interrupt GPIO 1 | Meshtastic `variants/esp32s3/tlora-pager/variant.h`; LilyGoLib `pins_arduino.h` (read 2026-12-26) |
| Registers 0x00 control, 0x03 free byte, 0x04 to 0x0A seconds to years, BCD, bit 7 of the seconds: had stopped | SensorLib `SensorPCF85063.hpp` (read 2026-12-26) |
| T-Deck Plus: GPS words arrive on GPIO 44; the receiver has power with the device (GPIO 10) | LilyGO T-Deck `utilities.h`, Meshtastic and MeshCore variants (read 2026-12-26) |
| 38,400 baud for the u-blox, 9,600 for the L76K | MeshCore `variants/lilygo_tdeck/platformio.ini` for the first; the second is from general knowledge, so both and 115,200 are tried |
| Meshtastic: position field 4 time, field 5 location source; time taken only from the primary channel and a GPS source | `mesh.proto`, `PositionModule.cpp` |

Open, only a device can tell: whether the Pager's chip keeps running with the device switched off, and how well; whether the T-Deck Plus receiver speaks at one of the three speeds; whether the USB port takes the line while the log is running.

## Time zones and their law

The list is compared with the public time zone database by [`tools/check_zones.py`](../../../tools/check_zones.py) (CTest `time_zones`), for every city named and ten years ahead. In 2026 that found what memory did not know: British Columbia, Alberta and Manitoba no longer change their clocks, so Vancouver, Edmonton and Winnipeg stand in rows of their own hour. When the check fails after an update of the database, a government changed its rule: correct the row, not the check. A device in the field needs no update for it: the installer page brings the rule of the computer, or the user picks another row.
