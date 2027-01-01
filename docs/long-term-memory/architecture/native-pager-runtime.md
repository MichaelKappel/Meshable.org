# The Pager's own program

Status: runs on the owner's Pager since v202. How it was put together from v196 to v202 is in the [version record](../implementation-history/version-record.md#rounds-since-v211) and the code; what it must do is here. Back: [durable ledger](../../../.uai/long-term-memory.uai).

## Implemented contract

- **One task owns the board.** `main.cpp` keeps everything in static storage and runs one loop; [`idf_pager_session.hpp`](../../../firmware/native-idf/main/idf_pager_session.hpp) holds the board and the [loop](../../../firmware/native-idf/main/idf_pager_runtime.hpp). Of our code only the crypto worker and the card's task run beside it, and neither touches I2C.
- **The charger comes first.** Nothing else on the bus or any pin is driven before the charge policy is written and read back ([`idf_stock_pager.hpp`](../../../firmware/native-idf/main/idf_stock_pager.hpp), `power/charge_policy.hpp`). It is checked every 250 ms; a charger that reset gets it again, and repeated failures are shown, not fatal. What the charger does before the program starts is its own default and not measured.
- **The bus** ([`idf_pager_i2c_bus.hpp`](../../../firmware/native-idf/main/idf_pager_i2c_bus.hpp)) has known addresses only and is never scanned: charger 0x6b, gauge 0x55, keyboard 0x34, expander 0x20; sound chip 0x18, motor 0x5a and clock chip 0x51 may be missing. A lost bus makes every older reading unknown.
- **The board** ([`idf_pager_board.hpp`](../../../firmware/native-idf/main/idf_pager_board.hpp)) keeps lights dark and every switched supply off at first. The keyboard and the card get theirs during the start; radio, NFC, GPS, sound and motor only when somebody needs them. All chips on the shared SPI are deselected before it starts. The values of the display and its window are LilyGoLib's ([notices](../../../THIRD_PARTY_NOTICES.md)).
- **The loop** takes input only once all keys are seen released, draws the first picture before the light goes on, and never waits: 100 ms without reading the wheel counts as a gap.
- **What ends the program**, with a dark screen and a line `Pager stopped: ...` in the log: no charger or bus at the start, a lost bus, a clock that runs backwards, a display that takes no more data. Once it runs, a fault of keys, wheel, battery data or card does not.

Sources: [LILYGO's hardware page](https://github.com/Xinyuan-LilyGO/LilyGoLib/blob/master/docs/hardware/lilygo-t-lora-pager.md), [LilyGoLib](https://github.com/Xinyuan-LILYGO/LilyGoLib/blob/7d81fa3690783fb5f97ae11e1c11b052af63c486/src/LilyGo_LoRa_Pager.cpp), data sheets of the [BQ25896](https://www.ti.com/lit/ds/symlink/bq25896.pdf), the [TCA8418](https://www.ti.com/lit/ds/symlink/tca8418.pdf) and the [AW9364](https://doc.awinic.com/doc/20230609wm/9f53ac5f-650f-41d3-9787-4aabfabd27cc.pdf). Where LILYGO's description of the expander differs from its own code, the code is right.

Tests: `test_idf_pager_runtime`, `test_idf_pager_board` (also built with the real `main.cpp`), `test_idf_pager_i2c_bus`, `test_stock_pager_power`, `test_idf_keyboard`, `test_pager_monkey`, against doubles of the SDK that fail at every call in turn.

## Start-up, restarts and the keyboard light (v0.1.245)

Both devices start the same way: light pins low, identity line, start reason, storage, first picture, light, 300 ms, then the LoRa radio. [`contacts/startup.hpp`](../../../firmware/core/include/meshable/contacts/startup.hpp) keeps that order and [`restart.hpp`](../../../firmware/core/include/meshable/restart.hpp) records each step in RTC memory, which a restart leaves alone and a power cut does not; a checksum tells the two apart.

- Reasons: power on or RST, supply voltage dropped, program fault, watchdog, USB, software, other. A plain watchdog reset counts as "other" because the installer restarts devices that way.
- Unexpected (dropped, fault, watchdog) within a minute of the last start counts as "in a row". From the third, if the radio had been starting or running, LoRa stays off until the user chooses "Try LoRa again" or starts the device normally. LoRa's saved setting is not touched.
- After 60 s the log also says how much of the main task's stack was never used.
- The keyboard light follows the screen and Energy Saver. A light that does not answer never stops the device; the T-Deck Plus asks again every 2 s. T-Deck keyboards with firmware from before 2024-12-25 do not know the command.
- A LoRa chip that stops answering is started again after 1 s, then 5 s, 30 s and every 2 min; two good minutes forget earlier faults. One that does not start is tried after 30 s, 2 min and 10 min more, then only when the user turns LoRa off and on or changes a setting ([`contacts/radio_starts.hpp`](../../../firmware/core/include/meshable/contacts/radio_starts.hpp), v0.1.250). The boot log counts both (`LoRa radio trouble: N`), the network page says what happens. **Until v249 a chip that kept failing was switched off and on in every pass of the main loop**, about 50 times a second in the simulation and as fast as the chip starts on a device, each time with the current peak of a start; one failed start left LoRa off for good.
- Device settings live in NVS "devsettings" and stay with the device when an SD card brings another identity.

Why this exists and what it was tested with: [review section 14](../reports/code-quality-review.md#14-follow-up-in-01245-owner-2026-12-23-restarts-with-a-half-drawn-screen-dark-keyboard).

## Turning off, and the buttons (v0.1.267)

Files: core `contacts/off_page.hpp`, `hold_button.hpp`, App's `offer_off()`, `leaving()` and `left()`; `idf_off.hpp`, `main.cpp`; the Pager's `power/ship.hpp`. Tests: `test_off`, and new cases in the four Pager tests above and `test_tdeck_contacts`.

Owner, 2026-12-31: "Pager can not be turned off. I tied and it just turns back on." **Cause:** nothing in the firmware could turn it off. POWER on the Pager is wired to the BQ25896 charger: a second of it ends "ship mode", and held for about ten it makes the chip start the system again. Only the program can order the chip to let go of the battery. BOOT was not read at all, so two of three buttons seemed to do nothing. The T-Deck Plus has a slide switch, but nothing saved before it cut the power.

**What the edge has** (LILYGO's page for the Pager, its LilyGoLib): from the left RST, BOOT (GPIO0), POWER, the card, USB-C. The T-Deck Plus: a slide switch and RST on its side, BOOT is the press of its trackball.

**What it does now:**

- **One page** (`contacts/off_page.hpp`), last in the contacts list on both devices: Screen off, Turn off, Start again, and each button with what it does. On the Pager all of that stands on the first eight rows.
- **BOOT on the Pager** (`hold_button.hpp`): pressed, the screen goes off or on; held for 2 s, that page opens from wherever its user is, and back leads there again. Down from the start it counts for nothing.
- **Turning off** asks once. Then the app saves what a change of identity saves, stops LoRa and Bluetooth and takes no more input; the card gets the identity, the messages, notes and the route at once (`hurry()`, `settled()`). After 8 s it goes on without what could not be saved and says so in the log (`Turned off: ...`).
- **The Pager without its cable** is off (`power/ship.hpp`): REG09 of the charger with BATFET_DIS, without the delay bit; about 26 uA remain. POWER for a second or the cable turns it on. That register can be written by this one call only.
- **With the cable** the chip feeds the board whatever is ordered. So the processor goes into deep sleep with the light, the panel, the card, the radios and the keyboard off, and the battery goes on charging. BOOT held for about a second turns it on. Every 30 s it wakes for a moment, asks the charger for the cable, and gives the order once that is gone. Such a start touches nothing else, shows nothing and does not count as a start.
- **The T-Deck Plus** always sleeps that way, with the supply of its parts (GPIO10) low; the trackball held for a second turns it on. Its switch cuts the rest.
- **A version on trial** is kept when its user turns the device off with it: it works, and the short looks at the cable would use up its three starts.
- Nothing turns a device off by itself, not even an empty battery.

**Proven on a computer:** the page and both ways of its end on simulated devices, the card written before the end, the order to the charger with every register and value and with each transfer failing, the sleep and the three ways to wake, the whole Pager program on such a start, BOOT on the real main loop. **Not proven:** the order on a real BQ25896, the current that remains, waking by BOOT and by the trackball, and whether the computer finds the USB port again after the sleep. If a Pager does not turn on: connect the cable and press RST.

## A picture that stops, and keys that fail (v0.1.263)

On 2026-12-30 the owner's LR1121 Pager with v0.1.262, at 2 to 3% battery on USB power, showed the Contacts page half drawn with the LoRa row just turning green, and nothing after it; the log says that the program ran on, took keys and that nothing had failed. The photo of 2026-12-23 (v243, 8%) shows the same. **Cause, inferred:** the display chip lost its settings or its place in the picture when the radio started on a weak supply. It gives no answer to what is written, so the program did not know. Not provable from here.

- **The display is looked after** (`display/panel_care.hpp`): its settings are sent again and the page is drawn again behind the next changes every five seconds and 0.3 and 1.5 s after a radio went on or off; whenever the screen goes dark the chip is reset and set up anew. If it answers to reading its registers it is asked every second, and restarted after two wrong answers. The log then has `Screen: it answers when asked` or `Screen: had lost its settings, started again (N)`.
- **Keys and wheel never switch the device off any more.** Up to v262 six pauses of the main loop over 100 ms in a minute, or one failed transfer to the keyboard, ended the program with a dark screen. Now a failure is counted, tried again with pauses of a second, and the keyboard's chip is reset after three; the program's own pauses do not count. The log says `First key felt`, `First turn felt`, `First press felt`, and the device check how many there were.
- An SD card that is slow to write no longer counts as a fault of the display (3 s instead of 20 ms for a strip).
