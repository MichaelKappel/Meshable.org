# Native Pager runtime and startup integration

## Implemented v196 checkpoint

The first physical UI session is implemented in [IdfPagerRuntime](../../../firmware/native-idf/main/idf_pager_runtime.hpp). Its actual native I2C, display, keyboard and power adapters feed the existing Meshable Shell, Controller, Runtime and Presenter. The detached synthetic self-test is deliberately unchanged as the current app_main. This does not yet produce a publishable runtime image.

The session uses a verified prepared board owner. It runs the existing narrow charger-inhibit operation first, then takes a coherent fuel-gauge/charger sample before admitting keypad events and display strips. The keyboard is the existing TCA8418 FIFO driver; no assumed physical map. The display uses the real RGB565 strip writer and shared SPI gate; no synthetic sink. The app uses a volatile workspace; SD, RF, audio and persistent storage are not enabled. Offline adapters definitively reject both network activation and transmission. Every awake screen explicitly labels RF off and audio unavailable. Loss of custody, clock, power, keyboard or SPI terminates the session, hides the display through the independent path, and latches recovery; no automatic retry or relabeling.

[IdfPagerI2cBus](../../../firmware/native-idf/main/idf_pager_i2c_bus.hpp) now creates and owns the actual ESP-IDF synchronous I2C0 master/resource graph on SDA3/SCL2 and three 7-bit device handles (charger 0x6b, gauge 0x55, keyboard 0x34) at 100 kHz. It requires independently established charge inhibition and prepared external pullups before initialization. It never scans unknown addresses. Explicit consumer retirement permits reverse-order handle removal; an uncertain SDK allocation/removal or authority loss stops further operations without guessing at cleanup. This is not yet wired to an actual boot owner.

## External evidence and scope

- [LILYGO hardware overview](https://github.com/Xinyuan-LilyGO/LilyGoLib/blob/master/docs/hardware/lilygo-t-lora-pager.md) and [vendor product page](https://wiki.lilygo.cc/products/t-lora-series/t-lora-pager/) corroborate controller types and MCU bus pins. Vendor quick-start descriptions of expander signals do not consistently match the reviewed pinned variant; do not infer rail polarity, actual matrix, LCD offsets or power safety from those descriptions.
- [ESP-IDF v5.5.6 ESP32-S3 I2C API](https://docs.espressif.com/projects/esp-idf/en/v5.5.6/esp32s3/api-reference/peripherals/i2c.html) specifies the synchronous master bus/device allocation interfaces used here.
- [TI BQ25896 datasheet](https://www.ti.com/lit/ds/symlink/bq25896.pdf) specifies active-low CE and charge enable behavior. The existing [charger bootstrap review](charger-bootstrap.md#remaining-physical-safety-gate) describes the unresolved pre-host current and watchdog/reset conditions; this code does not establish external inhibition. Never assert that the battery is protected by a software flag or waiver.
- [TI TCA8418 datasheet](https://www.ti.com/lit/ds/symlink/tca8418.pdf) establishes keypad configuration and FIFO register semantics, not the physical installed matrix.

## Tests and remaining work

The [runtime integration fixture](../../../firmware/tests/test_idf_pager_runtime.cpp) and [bus allocation fixture](../../../firmware/tests/test_idf_pager_i2c_bus.cpp) execute actual driver API paths against SDK doubles: charger-before-UI ordering, valid gauge sample, active strips and backlight, key dispatch/sleep/wake, offline RF, loss/revocation, incorrect/faulty power, input or display and resource teardown failures. They also verify no I/O before preparation and no retries after a terminal failure. Native entry retains compile-only behavior. No actual SDK compiler or physical device was available in this development session.

Next actual hardware implementation: compose the bus allocator with the concrete board initialization owner, reviewed XL9555 startup/rail polarities, ST7796U init/window and AW9364 backlight sequence, TCA8418 setup/exact map and encoder, and independent power-safe cold-start/reset conditions. Hook the actual UI session into the target entry and run it with a native scheduler once these dependencies exist. The successful genuine firmware build itself must automatically publish via the v195 build-terminal-to-live-installer integration. No separate upload or publication. Do not publish this detached probe as firmware.

[Durable ledger](../../../.uai/long-term-memory.uai).

## Unpublished follow-up: v198 hosted build outcome, panel startup

Owner reported that the live automatic v198 build reached "Build finished. No
installable firmware is available yet" after 9m47s on 2026-12-17. The current
source entry still runs a detached diagnostic; its binary cannot meet the
experimental runtime marker contract. The exact hosted terminal receipt has
not been retrieved. Do not repeat an unchanged diagnostic build.

A concrete ST7796 SPI startup transport and base physical keyboard mapping
are in [pager_panel_startup.hpp](../../../firmware/native-idf/main/pager_panel_startup.hpp).
The values and landscape window are derived from [pinned manufacturer
source](https://github.com/Xinyuan-LILYGO/LilyGoLib/blob/7d81fa3690783fb5f97ae11e1c11b052af63c486/src/LilyGo_LoRa_Pager.cpp).
See root third-party notices. The display stays dark until the runtime
presenter completes the initial frame. Fault injection covers each command/data
transfer. Keyboard modifiers, actual hardware owner, cold-start and watchdog
power safety, expander, GPIO setup and scheduler hookup remain outstanding.
This is local development, not a new deployable milestone or firmware release.
Do not insert the runtime marker to make the diagnostic publishable.

## Unpublished connected board session

The local next milestone now has the concrete [SDK board owner](../../../firmware/native-idf/main/idf_pager_board.hpp)
and [foreground session](../../../firmware/native-idf/main/idf_pager_session.hpp).
The allocator adds the XL9555 handle on the existing I2C bus and startup
preloads inactive rail latches before output directions, keeps radio, NFC,
GNSS, haptics, audio and SD unpowered, powers/resets the keyboard, configures
its 4x10 matrix and verifies write readbacks. SPI2 and panel CS/DC are set
up using the actual GPIO/API paths and manufacturer panel values. AW9364
brightness uses a clean off interval and bounded low pulse observations;
exact physical waveform and timing still require measurement. Encoder A/B
and active-low center button flow through the existing checked quadrature
and button decoder. The preview maps ALT to Back and CAPS to Controls
until full modifier support exists. The session owns the application graph
and services it from one yielding FreeRTOS foreground task.

Evidence: manufacturer
[ESP-IDF Pager board definition and setup](https://github.com/Xinyuan-LILYGO/LilyGoLib/blob/7d81fa3690783fb5f97ae11e1c11b052af63c486/lilygo_boards/lilygo_t_lora_pager/setup_device.c),
[TI TCA8418 data sheet](https://www.ti.com/lit/ds/symlink/tca8418.pdf),
[AW9364 data sheet](https://doc.awinic.com/doc/20230609wm/9f53ac5f-650f-41d3-9787-4aabfabd27cc.pdf),
[ESP-IDF SPI master documentation](https://docs.espressif.com/projects/esp-idf/en/v5.5.6/esp32s3/api-reference/peripherals/spi_master.html).
Independent board commissioning is required before the first GPIO write;
it is not a software flag inferred from a detected peripheral. The host
integration test drives actual SDK-shaped calls through all startup stages
to live pixels, then forces authority loss, verifies dark display and
no further traffic. It also exercises foreground session start, encoder
samples and terminal retirement. SDK allocation and panel failure cases
remain fail-stop. The native entry test still verifies the diagnostic
performs no GPIO/I2C/SPI activity. No ESP-IDF compiler, physical PMIC
measurement, target runtime, installer publication or new deployable ZIP
was produced in this local round. Remaining critical issue: implement or
establish real board-specific safe power/reset authority, then wire the
session into the actual build entry, compile and verify on the existing
hosting SDK; do not publish a synthetic probe or add its release marker.

## Stock entry connected — unpublished follow-up

The actual ESP-IDF target now selects `MESHABLE_NATIVE_STOCK_PAGER`.
Its real `app_main` owns static `StockPagerCommissioning` and
`IdfPagerSession` instances and runs the offline UI in a yielding
foreground task. The detached host diagnostic remains a separate test
configuration. The stock PMIC policy is the first peripheral transaction;
see [stock power policy](charger-bootstrap.md#stock-software-managed-bootstrap).
The board then prepares the rails, verifies all matrix keys initially released,
and starts the display and encoder. The first screen is rendered before
backlight admission. RF, audio, SD and durable messages remain unavailable.

Local SDK-double regressions exercise the actual entry to first pixels
and simulated terminal PMIC reset, full board graph to visible frame,
charger transfer failure/reset paths, I2C ownership, keyboard, panel and
power interfaces. No pinned ESP-IDF compilation, measured target stack or
physical cold-boot/reset evidence exists for this changed source. At that stage the experimental marker was absent. The automatic same-host build and
validated artifact delivery remain the required route for the next
eligible firmware; do not add a separate administrative publish operation.
Do not deploy another locked diagnostic as a solution. The installer now
distinguishes a completed but ineligible image, failed release
verification, and a request that ended without a verified candidate.

## Start-up, restarts and the keyboard light (v0.1.245)

Both devices start the same way: light pins low, identity line, start reason, storage, first picture, light, 300 ms, then the LoRa radio. [`contacts/startup.hpp`](../../../firmware/core/include/meshable/contacts/startup.hpp) keeps that order and [`restart.hpp`](../../../firmware/core/include/meshable/restart.hpp) records each step in RTC memory, which a restart leaves alone and a power cut does not; a checksum tells the two apart.

- Reasons: power on or RST, supply voltage dropped, program fault, watchdog, USB, software, other. A plain watchdog reset counts as "other" because the installer restarts devices that way.
- Unexpected (dropped, fault, watchdog) within a minute of the last start counts as "in a row". From the third, if the radio had been starting or running, LoRa stays off until the user chooses "Try LoRa again" or starts the device normally. LoRa's saved setting is not touched.
- After 60 s the log also says how much of the main task's stack was never used.
- The keyboard light follows the screen and Energy Saver. A light that does not answer never stops the device; the T-Deck Plus asks again every 2 s. T-Deck keyboards with firmware from before 2024-12-25 do not know the command.
- A LoRa chip that stops answering is started again after 1 s, then 5 s, 30 s and every 2 min; two good minutes forget earlier faults. One that does not start is tried after 30 s, 2 min and 10 min more, then only when the user turns LoRa off and on or changes a setting ([`contacts/radio_starts.hpp`](../../../firmware/core/include/meshable/contacts/radio_starts.hpp), v0.1.250). The boot log counts both (`LoRa radio trouble: N`), the network page says what happens. **Until v249 a chip that kept failing was switched off and on in every pass of the main loop**, about 50 times a second in the simulation and as fast as the chip starts on a device, each time with the current peak of a start; one failed start left LoRa off for good.
- Device settings live in NVS "devsettings" and stay with the device when an SD card brings another identity.

Why this exists and what it was tested with: [review section 14](../reports/code-quality-review.md#14-follow-up-in-01245-owner-2026-12-23-restarts-with-a-half-drawn-screen-dark-keyboard).
