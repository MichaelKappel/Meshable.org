# Pager charger bootstrap prototype

Status: written before the devices ran (before v200). Its rules hold for the code it describes; where it says that hardware, a driver, a build or an approval is missing, that is from its day. What is true now: [progress](../../../.uai/progress.uai#current-root-milestone), and the charge policy in use in [the Pager's own program](native-pager-runtime.md#implemented-contract).

## Evidence and scope

Source: [LILYGO Pager hardware documentation](https://github.com/Xinyuan-LilyGO/LilyGoLib/blob/master/docs/hardware/lilygo-t-lora-pager.md) (750 mA ceiling; uninitialized charger defaults near 2 A), [TI BQ25896 SLUSC76C datasheet](https://www.ti.com/lit/ds/symlink/bq25896.pdf), revision C, sections 9.4.4–5, 9.4.7 and 9.4.21, reviewed 2026-12-04. TI specifies 64 mA increments, 2048 mA default, and ±5% charge-current regulation accuracy under specified conditions. 640 mA is a conservative proposed register setting (672 mA at +5% nominal tolerance); not a measured battery current or guarantee for all conditions. No upstream code imported. The original reports remain unchanged; see [hardware safety review](../research/pager-evidence-review.md#hardware-safety).

## Implemented host contract

[Board-local prototype](../../../firmware/boards/lilygo/tlora-pager-lr1121/power/charger_probe.hpp) uses a narrow register I/O port. The configuration routine is not invoked by the diagnostic or any physical transport. Verify documented chip part and revision in REG14; reject reset or unexpected identity before any write. Inhibit charge, OTG and battery load in REG03, preserve low nibble, avoid issuing watchdog reset; require exact readback before setting REG04 to code 10 with pulse control disabled. Read identity, controls and current back again. Return an explicit I/O or mismatch result on failure, not permission to run. Inspect is read-only. The prototype never enables charging, radio, or other peripherals. Failure may leave the physical charger in an unknown state; no physical safe-state guarantee is made. No automatic retry or watchdog reconfiguration. A reset or watchdog expiry can restore defaults, so a successful instantaneous readback is insufficient.

[Test suite](../../../firmware/tests/test_charger_probe.cpp) checks all 256 identity/control/current byte values, ordering, eight independent I/O failures, ignored writes and reset regression. This is a local test of logic, not evidence of charger behavior on a board.

## Remaining physical safety gate

G0: real SDK build of current compile-only diagnostic, no device access. G1 remains open: exact PCB/SKU and battery datasheet, vendor-reviewed power initialization and bus ownership, actual I2C binding, charger /CE and pre-host boot state, reset/watchdog persistence, charge voltage, input limits, thermal and timer protection, fault recovery and measurement plan. Do not choose watchdog policy by guesswork or disable protection to pass a test. Establish hardware current limitation and verified recovery path before powering new firmware; subsequent bench testing requires separate approval and qualified oversight. Confirm charger and current with instrumentation across reset, power cycle, USB insertion/removal, bus faults and watchdog expiry. A chip identity byte is not hardware attestation. No physical boot of the current sketch, no release approval, no flasher unlock. See [stage gates](pager-roadmap.md#stage-gates).

Back: [architecture memory](../../../.uai/architecture.uai), [risk memory](../../../.uai/risk-register.uai), [ledger](../../../.uai/long-term-memory.uai).

Current 0.1.15: diagnostic includes charger observation via a detached read-only Wire adapter; the configuration sequence remains uncalled and data writes denied. [Integration safety boundary](pager-integration.md#board-transport-and-safety). G1 remains open.

## Stock PCB finding — local follow-up, 2026-12-17

The official [T-LoRa Pager V1.0 schematic, dated 2025-06-13](https://github.com/Xinyuan-LILYGO/LilyGoLib/blob/7d81fa3690783fb5f97ae11e1c11b052af63c486/schematic/T-Lora%20Pager%20V1.0%20SCH%2025-06-13.pdf)
was retrieved at immutable revision 7d81fa3690783fb5f97ae11e1c11b052af63c486;
Git blob a4f43bee98c9a9faf2c714773c589385c102f53a; PDF SHA256
23ed5e6623aa29872cb7679b611681b6d65844032c82780e16e01a0284556bd3.
Page 1, U1 BQ25896, shows active-low CE pin 9 connected to ground via
R3 (0 ohm). There is no MCU-driven CE node on that published schematic.
This is a source observation, not physical confirmation of Mike's actual
PCB. The ILIM network is not evidence of a verified charging current
limit; do not substitute input-current limits for battery charge current.

Consequently a stock-device firmware implementation cannot honestly
instantiate the existing independently inhibited fixture authority from
a GPIO. The next engineering path is a distinct stock-board, software-
managed power bootstrap aligned with LILYGO's documented charge-current
initialization and TI reset behavior. Treat it separately from the
already-tested external-inhibit fixture runtime; never claim independence
from software based on a successful I2C readback. Use early PMIC identity,
configuration and verified conservative charge policy before UI startup;
review reset/watchdog behavior and preserve battery safety timers and
thermal protection. The upstream library's charger initialization
disables its I2C configuration watchdog, but that is not in itself an
adequate safety argument. Measure actual behavior or obtain suitable
manufacturer evidence for the exact board and battery. No hardware
modification, external jumper, user-side build, or new approval workflow
has been requested. The delivery remains the existing root ZIP and live
site. The stock entry now identifies the experimental profile. Electrical qualification remains open.

## Stock software-managed bootstrap

Current implementation (v211):
[policy](../../../firmware/boards/lilygo/tlora-pager-lr1121/power/charge_policy.hpp),
[status decoding](../../../firmware/boards/lilygo/tlora-pager-lr1121/power/bq25896.hpp),
[SDK owner](../../../firmware/native-idf/main/idf_stock_pager.hpp).
TI [BQ25896 datasheet](https://www.ti.com/lit/ds/symlink/bq25896.pdf).
Charging is enabled. After an identity check the policy disables the I2C
configuration watchdog first (keeping termination and the 12 h safety
timer), writes 640 mA and 4208 mV, then sets CHG_CONFIG with OTG boost and
battery load off. Every write is read back. The owner re-verifies every
250 ms; a register change (charger reset or foreign write) re-applies the
whole policy, and repeated transfer failures raise an on-screen
`CHARGER CHECK FAILED`. None of these stop the UI. Values match the
project research (cap at or below 704 mA) and LilyGoLib/Meshtastic, except
VREG: the vendor's 4288 mV is not adopted until the cell datasheet confirms
a high-voltage chemistry. The v210 and earlier policy disabled charging;
see [code quality review](../reports/code-quality-review.md#3-findings).
Defaults can return at PMIC reset before firmware runs; cold boot, reset,
USB and thermal behavior on the actual board still require evidence.
Host tests cover each transfer fault, ignored writes, reset re-apply and
degraded health. No flash/release approval or device access.
