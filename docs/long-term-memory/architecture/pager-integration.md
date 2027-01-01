# Flagship application and board integration — v0.1.15

Status: written before the devices ran (before v200). Its rules hold for the code it describes; where it says that hardware, a driver, a build or an approval is missing, that is from its day. What is true now: [progress](../../../.uai/progress.uai#current-root-milestone), and [the Pager's own program](native-pager-runtime.md#implemented-contract).

## Implemented host contract

The current source closes the gap between independent messaging and power prototypes at the application boundary. This is a compile-only candidate, not a hardware-supported firmware. The actual [Shell](../../../firmware/boards/lilygo/tlora-pager-lr1121/app/shell.hpp), [Controller](../../../firmware/boards/lilygo/tlora-pager-lr1121/app/controller.hpp), [input gate](../../../firmware/boards/lilygo/tlora-pager-lr1121/app/input_gate.hpp), and [Wire power adapter](../../../firmware/boards/lilygo/tlora-pager-lr1121/bus/wire_power.hpp) are used by the [diagnostic sketch](../../../firmware/boards/lilygo/tlora-pager-lr1121/bringup/bringup.ino). The sketch uses fake protocol adapters and an intentionally unattached power adapter, never begins I2C, never performs a transaction, and has no charge-enable operation. It remains prohibited to boot on hardware until G1 is closed.

| Layer | Implementation and boundary |
|---|---|
| Portable messaging | Adds active-network observation only while online; FIFO peek is non-destructive; previous ownership and queue semantics remain |
| Flagship application | Fixed-size draft, explicit network namespace, review/confirm, inbox read/dismiss, network selection, independent battery/status views |
| Logical input | Stable raw ID 0–63, press edge filtering, sleep consumes wake key and all held keys, no action from encoder until release; physical key mapping/debounce not implemented |
| Menu controller | Home choices: Networks, Compose Meshtastic, Compose MeshCore, Inbox, Power, Diagnostics; network menu: Meshtastic, MeshCore, Offline/Recover |
| Terminal renderer | [Native simulator](../../../simulator/pager.cpp) exercises the same shell; synthetic power and adapters; control bytes in inbound text are replaced before terminal rendering |
| SDK-facing candidate | Narrow Arduino TwoWire adapter: fixed power IC addresses, allowlisted read commands, pointer-only writes/repeated start, exact read count, unchanged output on failure, all register data writes denied |
| Build staging | [Compiler wrapper](../../../tools/compile_probe.py) stages canonical messaging, power, application and bus headers into a temporary Arduino library and hashes all actual staged inputs; receipt verification rejects old input inventories |
| Test orchestration | [Check runner](../../../tools/check_project.py) creates isolated Release build, runs CTest, both simulators, Python, Node and handoff; optional actual SDK/browser checks fail rather than falsely pass |

No runtime dependency beyond the candidate Arduino SDK is introduced, and no upstream source or binary is imported. New application logic is deliberately rich for the Pager; renderer, mapper, storage, board initialization and protocols remain independent. No physical display, keyboard, radio, NFC, GNSS, audio or other driver is claimed.

## User experience and acceptance

A draft captures its selected protocol at creation, independent of active RF mode. The user must fill address and body, review the exact draft, then use a distinct confirm action. Selection never confirms and inbox selection never deletes. Queue insertion is not transmission; the pump submits only to its active adapter, and a full queue preserves the draft. No automatic network switching, fallback, forwarding, ACK inference, or delivery claim. A network-qualified incoming message remains in FIFO until explicit dismiss. This initial editor accepts printable ASCII, append/backspace and two focused fields; UTF-8 editing, cursor selection, copy/paste, contacts, message history and persistence are future requirements, not permanent product exclusions.

Power/status data is independently available to the app across all logical network modes, including release-pending. The power service preserves its previous freshness and monotonic-clock policy. A stale or failed sample is unknown, not zero. Charge configuration observation is not charge status or electrical proof. No GUI renderer yet; the terminal uses labeled synthetic readings.

Wake guard: only a new press after all wake-associated keys have released can produce an action; repeated down events and encoder navigation during suppression are ignored. Board mapper must supply trustworthy edges and distinguish confirm from selection; this is not debouncing or a physical sleep driver. Hardware review must verify keyboard rail/reset, TCA8418 matrix, debounce/rollover, rotary direction and key mapping. The physical power/reset/boot button behavior remains unverified.

## Board transport and safety

Manufacturer [hardware table](https://wiki.lilygo.cc/products/t-lora-series/t-lora-pager/) documents shared SDA GPIO3/SCL GPIO2 and separate BQ25896 and BQ27220. The [vendor quick start](https://wiki.lilygo.cc/products/t-lora-series/t-lora-pager/quick-start.html) identifies the power stack. These are reference facts, not validation of the owner's PCB. The pinned [Arduino ESP32 3.3.0 Wire header](https://raw.githubusercontent.com/espressif/arduino-esp32/3.3.0/libraries/Wire/src/Wire.h) exposes the relevant method signatures; SDK implementation has not been executed in this environment.

The adapter has no implicit I2C begin and starts unattached. A future exclusive board owner must configure pins and bounded timeouts before attachment; 100 kHz and 20 ms are proposed values only, not configured by this code. It does not own the bus lock or recover a failed repeated start. Address-pointer buffer failure may leave SDK state/lock held; the port faults permanently rather than retrying, and the future owner must establish safe SDK/bus recovery. Successful reads are non-atomic, and a shared bus fault can prevent both charger and gauge observations. No charger data writes are permitted through this port. The existing inhibited charger configuration routine is linked as a header but never invoked. This does NOT solve the pre-boot charger default, CE wiring, watchdog, thermal, rail, recovery or physical protection risks. G1 remains open; do not flash even after a successful G0 compile.

## Dependency and protocol integration plan

The vendor quick start lists Arduino ESP32 >=3.3.0-alpha1 and a tested bundle including LVGL 9.4.0, RadioLib 7.4.0, XPowersLib 0.3.1, SensorLib 0.3.3 and TCA8418 1.0.2. Treat these as candidates; obtain pinned source hashes and exact revision-specific examples on an SDK host. The existing 3.3.0 candidate stays fixed for the minimal compile-only integration; do not silently upgrade for an unrelated library. Compare actual vendor bundle requirements before selecting the physical build baseline. The vendor table's sensor section has inconsistent keyboard labeling and different interrupt number from the keyboard section, so use schematic and verified variant source rather than guessing. No direct GPIO or bus configuration is performed in this release.

Protocol integration is not generic LoRa chat. [MeshCore upstream](https://github.com/meshcore-dev/MeshCore) identifies an MIT-licensed portable library; [Meshtastic upstream](https://github.com/meshtastic/firmware) identifies GPL-3.0 firmware. Confirm exact component-level licenses, notices, transitive dependencies and source distribution obligations before integrating or redistributing either. Do not copy a commercial/freemium GUI or assume that a license on a repository applies to every dependency. The [reported LR1121 MeshCore ACK issue](https://github.com/meshcore-dev/MeshCore/issues/1376) motivates repeated RX/ACK/TX cycle regression tests; do not assume a particular release fixes our own implementation. Use approved peers and legal RF profiles only after G0/G1/G2. Initial physical sequence remains safe bootstrap, display/input and basic MeshCore interoperability, then Meshtastic and unified switching, while keeping every flagship capability in scope.

## Next integration gates

1. Obtain real compile evidence for the exact expanded 0.1.15 diagnostic. Save the private receipt, app hash and redacted memory report, verify against this source; fix genuine SDK errors. The receipt inventory is expanded, so prior receipts cannot satisfy G0.
2. Establish board schematic, exact revision and qualified PMIC review; implement and test an explicit exclusive board bus owner, verified charger initialization, fault recovery and safe lifecycle. No physical execution until authorized, G1 evidence and recovery reviewed.
3. Choose pinned vendor display/keyboard dependencies with license audit. Bind Controller logical actions to actual matrix and encoder; bind Shell/status to native 480×222 display, retaining a distinct explicit send confirmation. Validate frame/heap/stack budgets and screen wake on hardware, not just terminal output.
4. Integrate real LR1121 driver and MeshCore/Meshtastic in bounded, tested working slices. Maintain feature coverage from the [flagship inventory](../decisions/flagship-capabilities.md#capability-inventory); no feature dropped for other boards.

Back: [architecture memory](../../../.uai/architecture.uai), [pointer ledger](../../../.uai/long-term-memory.uai), [validation](../reports/pager-integration-proof.md#validation).
