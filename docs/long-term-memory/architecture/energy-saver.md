# Energy Saver and screen-off communications — v0.1.16

Status: written before the devices ran (before v200). Its rules hold for the code it describes; where it says that hardware, a driver, a build or an approval is missing, that is from its day. What is true now: [progress](../../../.uai/progress.uai#current-root-milestone); the screen, sounds and key light it asks for run on the Pager, the processor does not sleep.

## Product directive

The owner explicitly authorizes adding this principle to [Totem](../../../.uai/totem.uai): screen shutoff must never disable messaging or message sounds. Energy Saver is a primary, conspicuous, easily reversible control; its purpose is minimum practical consumption while retaining messaging and notification sounds. Full-feature operation is equally easy to restore. The active network is not switched by power policy. This is a product requirement, not a claim of radio concurrency, continuous delivery, battery runtime, or physical audio output.

## Implemented host contract

| Area | Actual behavior |
|---|---|
| [Policy](../../../firmware/boards/lilygo/tlora-pager-lr1121/app/energy.hpp) | Normal default; candidate idle timeout 60 s normal / 15 s Saver, explicit screen off, Saver requests keyboard light off and optional workload suspension, retains messaging and message sound intent in both modes. Clock rollback latches timeout fault; no forced blanking from invalid time. |
| [Controller](../../../firmware/boards/lilygo/tlora-pager-lr1121/app/controller.hpp) | Home menu Energy Saver toggle at last slot (one backward encoder step from first), global logical toggle and screen-off actions; first wake press and held keys consumed, no message confirmation. Toggle does not change draft or active network. Physical shortcut key not assigned. |
| [Runtime](../../../firmware/boards/lilygo/tlora-pager-lr1121/app/runtime.hpp) | Cooperative tick validates local time, runs controls, protocol RX, one queue-pump attempt and alert service before at most one optional read-only power step independently of screen/mode. Receive takes already-decoded messages; valid RX requests independent archive/alert even if inbox capacity rejects it; invalid input has no effects. No automatic display wake. Logical active adapter service and user countdown are now present; native RF/protocol timer and physical clock/wake owners remain absent. Queue pump result is processed, not necessarily submitted, never proof of delivery. |
| [Alert queue](../../../firmware/boards/lilygo/tlora-pager-lr1121/app/alert_queue.hpp) | Eight pending network-labelled or local countdown tone requests plus at most one active tone; at most one start/poll per tick. No message content given to audio port. If queue full, accepted inbox entry retained and request rejection counted; start/poll failure counted separately, no automatic retry or guaranteed audible result. Uncertain release quarantines the audio queue, clears pending alerts and denies new requests; ordinary confirmed failure permits a later independent alert. |
| [Frame model](../../../firmware/boards/lilygo/tlora-pager-lr1121/app/frame.hpp) | 60×13 character grid mapped conceptually to 480×222 at 8×16 cell size; every visible screen shows explicit Saver ON/OFF, network and battery/unknown, counts and shortcut help. Blank frame when display off. Full 80/160-byte draft review and network-qualified inbox fit without truncation under current bounds; control/non-ASCII bytes replaced with `?` for rendering only. Host raster/font and color presentation are implemented; physical panel and full scrolling remain unverified. |
| [Simulator](../../../simulator/pager.cpp) | Explicit `saver`, `screen-off`, `wake`, `tick`, `frame`, `alert-fail` commands; local UI actions blocked while screen off; synthetic RX and cooperative tick continue. `advance` advances virtual time; `tick` runs timeout/pump/alerts. No device or RF. |

Energy intent is advisory to a future board owner, not implemented power gating. Keyboard backlight intent is requested in normal mode when awake; user brightness settings, restoration/persistence, actual rail and codec ownership, quiet-mode preferences and optional service suspension need implementation. Physical screen off must disable only display/backlight operations, not radio, keyboard wake input, audio notifications, safe PMIC service, required protocol scheduling or storage needed for messaging. Logical user mute and zero-volume suppression are implemented independently of Energy Saver; physical audio control remains unverified. No MCU sleep calls or charge writes introduced. No measured savings.

Since v0.1.246 the sounds this principle asks for are built and run in both modes, screen on or off: [sounds and vibration](sounds-and-typing.md#implemented-contract).

## Physical integration and acceptance

Manufacturer [factory firmware guide](https://wiki.lilygo.cc/products/t-lora-series/t-lora-pager/factory) documents display timeout and backlight settings; [hardware reference](https://wiki.lilygo.cc/products/t-lora-series/t-lora-pager/) documents the native display, audio, power and radio. Espressif [ESP32-S3 sleep guide](https://docs.espressif.com/projects/esp-idf/en/v5.3.5/esp32s3/api-reference/system/sleep_modes.html) describes wireless peripheral shutdown during explicit sleep and [power management](https://docs.espressif.com/projects/esp-idf/en/release-v5.3/esp32s3/api-reference/system/power_management.html) describes latency/peripheral clock tradeoffs. Do not assume CPU sleep, RF receive, BLE or audio wake semantics without physical verification. LR1121 is external and its interrupt/service path requires board-specific proof. Keep MCU/runtime awake as necessary until validated low-power policy exists; retain active single-radio ownership, respect explicit offline state and legal RF constraints.

| Acceptance ID | Required physical evidence after G0/G1/G2 and separate approval |
|---|---|
| ENG-01 | For each real network, compare display on vs off in normal mode: repeated peer RX/TX/ACK, notification sound, queue progress and protocol timing. No avoidable loss; record latency/loss relative to controlled baseline. |
| ENG-02 | Repeat in Saver mode with display on/off and during repeated toggles; same active network and retained draft/inbox, no automatic wake on ordinary message unless separately chosen. |
| ENG-03 | Real home toggle and documented physical shortcut; visible text/icon on all screens after wake, easy reversal, restore full optional capabilities and user settings. Validate held-key suppression and no accidental send. |
| ENG-04 | Measure current and runtime over identical workloads with backlight on/off and Saver, including idle RX, message bursts and speaker alerts. Establish target after baseline, not a speculative percentage. |
| ENG-05 | Validate shared SPI, I2C, codec/amp rail start/stop, alert queue overflow and actual audio fault recovery without dropping accepted inbox data. Bound loop latency, audio poll/start and power reads. |
| ENG-06 | Verify safe charger/current/thermal/watchdog and battery monitoring continue; no MCU deep sleep or rail changes until interrupt, power and recovery analysis supports them. Test explicit offline/fault states independently of mode. |

Energy Saver never puts the processor to sleep. Deep sleep is used only for a device its user has turned off: a T-Deck Plus, or a Pager on its cable ([turning off](native-pager-runtime.md#turning-off-and-the-buttons-v01267)); it receives nothing then. None of ENG-01 to 06 has been measured.

Back: [pointer ledger](../../../.uai/long-term-memory.uai), [test plan](../../../.uai/test-plan.uai), [validation](../reports/energy-saver-proof.md#validation).
