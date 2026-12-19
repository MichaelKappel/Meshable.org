# Meshable code quality review — 0.1.211

Back: [progress](../../../.uai/progress.uai), [next actions](../../../.uai/next-actions.uai), [ledger](../../../.uai/long-term-memory.uai).

Owner request (2026-12-18): a code-quality deep dive before further feature
work, plus two hardware reports: the firmware does not show USB charging,
and the battery percentage is far from other firmware.

This review covers the C++ firmware and simulator, the native ESP-IDF graph,
the Python website and tooling, the build, the tests and the project memory.
It states what was measured, what was fixed in 0.1.211, and what remains.
Nothing here is hardware verification: the device-side changes are
compile- and host-tested, not yet run on a Pager.

## 1. Verdict

The foundation is careful about types, bounds and ownership, and it is
unusually testable: the native Pager graph runs on Linux against SDK
doubles, and the real ESP32-S3 target builds with zero warnings. Its main
weaknesses are architectural and procedural, not low-level:

1. **Fail-stop was applied to everything.** Any imperfect battery sample,
   a single failed I2C read, a charger register change or a 100 ms gap in
   wheel sampling permanently stopped the session and turned the screen off.
   A dark screen protects nothing; it only hides the problem. This is the
   most likely software cause of the reported "display dies after about a
   second" on USB.
2. **Research did not reach the code.** The project's own power research
   (R05, H01) already specified the charge-current cap, watchdog handling and
   the 1500 mAh gauge configuration. The shipped firmware instead disabled
   charging and never configured the gauge.
3. **Green was claimed while red.** Two C++ tests had failed since v203,
   and one passing test only passed because of an unrelated fault.
4. **Readability and build hygiene lag behind the engineering.** Lines up to
   2,282 characters, 300–900-line header-only modules, inconsistent warning
   flags, tests coupled to implementation details, and 774 KB of
   hand-maintained hot memory.

## 2. Method and baseline (received v0.1.210)

| Check | Result |
| --- | --- |
| Archive | 3,296 entries, CRC clean, no unsafe paths; SHA-256 `a96c633c…0079` |
| Host C++ build (GCC 13, `-Wall -Wextra -Wpedantic`) | clean |
| Host CTest | **71 of 73 passed**; `native_idf_portable_contract` and `native_entry_stub_contract` failed |
| Extra warnings on the largest TU (`simulator/pager.cpp`) | `-Wshadow` 0, `-Wconversion` 1, `-Wsign-conversion` 9, `-Wold-style-cast` 19 |
| ESP-IDF 5.5.6 target build, Pager and T-Deck Plus | both clean, 0 warnings (Pager image 464 KB) |
| Python backend / tooling tests | 233 passed (3 skipped) / 267 passed (34 skipped) |
| JavaScript checks | 14 of 14 passed |
| `ruff` (style and lint) | 3,121 long lines, 1,889 multiple-statement lines, 41 unused imports, no real bugs found |
| Size | C++ production 112 files / 13.3k lines (95 headers); tests 103 files; Python 137 files / 20.8k lines; hot memory 34 records / 774 KB |

The ESP-IDF build was done in a clean workspace (ESP-IDF v5.5.6 from
GitHub, toolchain esp-14.2.0) with the project's own `sdkconfig.defaults`
and `sdkconfig.deck`. This is the first independent target compile the
project has had outside the owner's host.

## 3. Findings

Severity: **Critical** affects the product on the device; **High**
weakens the foundation; **Medium** is maintainability.

### Critical

**C1 — Charging was turned off by the firmware. Fixed.**
`StockPower` cleared REG03 bits 7:4 of the BQ25896, which includes
`CHG_CONFIG`, and then disabled the charger's I2C watchdog, so the setting
persisted while the battery was attached. The top row literally said
`CHARGE OFF`. A Pager running Meshable never charged, which can explain a
flat battery and "starts only on USB". 0.1.211 applies a bounded, verified
policy instead (`power/charge_policy.hpp`): watchdog off first, 640 mA,
4.208 V, termination and the 12 h safety timer kept, charging enabled last;
re-applied automatically if the charger resets.

**C2 — The fuel gauge was never configured. Fixed.**
The BQ27220 boots with a 3000 mAh ROM default; the Pager cell is 1500 mAh.
LilyGoLib and Meshtastic both write 1500 mAh, and the project's research
(R05-S022/R05 gauge section) called for exactly this. Meshable read the
gauge's SOC against the wrong model. 0.1.211 provisions Design Capacity and
Full Charge Capacity once per gauge power-up with the vendor's sequence
(`power/gauge_capacity.hpp`), never writes an already-correct gauge, always
leaves configuration mode, re-seals, and reads back. If provisioning fails,
the UI shows a voltage estimate marked `~` instead of a misleading SOC.

**C3 — Battery telemetry could stop the device. Fixed.**
In the native runtime, a gauge "not ready", "status changed during sample"
(which happens when USB is plugged in), an invalid value, an overtemperature
flag, a sample timeout or one failed I2C read of telemetry each ended the
session permanently with the display dark. 0.1.211 treats telemetry as
informational: problems are shown (`Battery unknown`, `POWER ?`,
`BATTERY TEMP!`, `CHARGE FAULT`, `CHARGER CHECK FAILED`) and retried. Only
loss of bus custody, the clock or the display transport stops the session.
A failed telemetry read no longer latches bus recovery
(`PreparedI2cSession::read_transient`).

**C4 — Ordinary input interleavings could stop the device. Partly fixed.**
A wheel-sampling gap over 100 ms (for example during a slow microSD write
from Portable Profiles) quarantined input and the runtime turned that into
a permanent stop. 0.1.211 keeps the decoder's strict quarantine but lets the
runtime re-anchor the wheel once keys and the wheel button are verified
released, up to five times a minute. **Still open:** the keyboard path
(`IdfKeyboard`) still stops the session on one failed FIFO read, on a read
slower than 20 ms, or if the wheel changes the input revision while a key
batch is in progress. These need the same recoverable design and a hardware
test, because a lost key event must not be replayed.

### High

**H1 — The test suite was red at handoff. Fixed.**
Since v203 (wheel wakes the screen) the native self-test still expected the
old behavior, so two CTest cases failed. The stock-entry test passed only
because a 260 ms clock jump caused an input fault, not because of the PMIC
behavior it described. Both now test the intended behavior. Rule for every
future handoff: `python tools/check_project.py` must pass, and the result is
recorded; no handoff states a pass that was not run in that round.

**H2 — Tests that cannot explain their failures. Started.**
`native_probe::run_with_clock` returns one boolean built from 23 conjuncts;
finding the failing conjunct required instrumenting a copy. Many tests use a
local `CHECK` that stops at the first failure without a file name. 0.1.211
adds `firmware/tests/check.hpp` (file:line, continues after a failure, one
summary) and uses it in the new power tests. Migrate the rest gradually.

**H3 — Tests coupled to implementation details. Fixed for power.**
At least eight test files and the simulator hard-coded "15 I2C reads per
sample"; the SDK I2C double hard-coded the old no-charge register values.
Adding one gauge read broke them all. 0.1.211 exposes
`pager_monitor::capture_steps`, moves the BQ27220 model into one shared test
header (`fake_bq27220.hpp`) and makes the double check the same rule as the
firmware (`permitted_policy_write`).

**H4 — Inconsistent warnings. Fixed.**
Only 59 `-Werror` flags existed for 75 targets, so several tests built
without warnings as errors. One project-wide policy now applies to every
host target; all 74 tests build and pass under it. Remaining: replace the
587-line, copy-pasted `CMakeLists.txt` blocks with a `meshable_add_test()`
helper (names must stay identical).

**H5 — Readability. Started.**
1,029 C++ lines exceed 160 characters (maximum 2,282 in
`simulator/pager.cpp`, 1,293 in `app/frame.hpp`); Python has 1,889 lines
with several statements. Dense code hides review defects. 0.1.211 adds a
`.clang-format` and formats every new file with it. Next: one dedicated,
behavior-free reformat of the remaining files, then a format check in
`check_project.py`, so functional diffs stay reviewable.

**H6 — Monolithic header-only UI.**
`app/shell.hpp` (919 lines), `app/controller.hpp` (655) and `app/frame.hpp`
(511, 54 KB) hold the model, navigation, input policy and every screen's
rendering. Any change recompiles everything and every test. Split by
responsibility: model, navigation, input gate, per-screen renderers; move
implementations into `.cpp` files where templates are not needed.

**H7 — Speculative code shapes the real path.**
The "fixture" board path assumes an MCU-controlled charger CE pin; the stock
Pager has CE tied to ground, so no such board exists. It still defines
`BoardCommissioning`, `InhibitOwner`, `charge_inhibited()` and the runtime's
`current()` check, and the shipping image still compiles detached diagnostic
probes. Retire the fixture path and the probes from the shipping graph once
the stock path has hardware evidence; keep them in tests only if they guard
something real.

**H8 — Version is not single-sourced.**
The version appears in CMake, `http.py`, `compile_probe.py`, `bringup.ino`,
`README.md`, `GITHUB-IMPORT.md`, six memory records and nine test files.
Generate it from `CMakeLists.txt` and let tests read it.

### Medium

**M1 — Memory and documentation drift.** 774 KB of hot `.uai` records cannot
be read in one session, and active records contradicted each other at
pickup: two-ZIP delivery versus the single-ZIP rule, `README.md` saying not to
boot the firmware on a Pager after the owner had installed it, `CHARGE OFF`
on screen versus "safe battery management" in the Totem. A compaction pass
should keep one current claim per topic and move history to the durable
ledger.

**M2 — Naming.** The `dualmesh` namespace, `DualMeshCore` library and
`dualmesh.*` record IDs coexist with `meshable`. Rename in one mechanical
change when convenient; it is cosmetic but confuses new contributors.

**M3 — Python.** Stdlib-only, well tested and defensive. 10 unused imports
were removed from production modules; the remaining lint findings are style.
`B023` loop-closure warnings were checked and are false positives.

### Strengths to keep

- Bounded, typed, allocation-free core; strict warnings are nearly clean.
- Real target compile: 0 warnings on ESP-IDF 5.5.6 for both boards.
- SDK doubles let the actual native graph (board, runtime, entry) run in CI.
- Deterministic tests with fault injection at every transaction.
- No credentials or private runtime in the source tree.
- Sanitizer profiles (UBSan, ASan) and coverage are supported by CMake.

## 4. What changed in 0.1.211

| Area | Change |
| --- | --- |
| Charging | `charge_policy.hpp`: bounded, verified, re-applied BQ25896 policy with charging enabled; transport write whitelist |
| Charger status | `bq25896.hpp`: decode VBUS, charge phase, power-good and faults (REG0B/REG0C), one read per step |
| Gauge | `gauge_capacity.hpp`: one-time 1500 mAh provisioning with checksum, exit-always and reseal; DesignCapacity in every sample |
| Percentage | `battery_level.hpp`: gauge SOC when provisioned, otherwise a `~` voltage estimate (Meshtastic OCV table) |
| UI | Top row `CHARGING / CHARGED / USB POWER / ON BATTERY / CHARGE FAULT / CHARGER CHECK FAILED / BATTERY TEMP! / BATTERY CRITICAL`; status row `72% CHG`, `FULL`, `USB`, `~64%`; Power screen shows gauge profile, charger input, phase, faults and limits; no flicker during refresh |
| Runtime | Telemetry non-fatal; failed telemetry reads do not latch the bus; wheel gap recovery (5 per minute); storage and power share one header |
| Tests | New `test_power_policy` (charge policy, status decoding, gauge provisioning paths, level), rewritten stock-commissioning test, board test covers reset re-apply, USB charging, gauge faults, degraded charger and wheel stalls |
| Build | One warning policy for all host targets; `.clang-format` |
| Website | Manual "Battery and charging", Support items for charging and differing percentages, homepage banner, device summary |

## 5. Recommended next steps (in order)

1. **Hardware check of 0.1.211 on the Pager** (owner): plug in USB and see
   `CHARGING`; compare the percentage with the factory firmware after a full
   charge; confirm the display no longer dies after a second. Report what
   the Power screen shows.
2. Make keyboard faults recoverable (C4), with a test for every interleaving
   and no event replay.
3. One behavior-free reformat commit, then a format and lint gate.
4. CMake helper, single-sourced version, `check.hpp` migration.
5. Split `shell.hpp`, `controller.hpp` and `frame.hpp`.
6. Retire the fixture path and detached probes from the shipping image.
7. Memory compaction to one current claim per topic.
8. Gauge refinement after bench data: Design Energy, taper current and EDV
   thresholds (the research lists them; they need a measured discharge).

## 6. Verification for this round

| Check | Result |
| --- | --- |
| Host CTest, one project-wide `-Werror` policy | 74 of 74 passed (adds `power_policy_contract`) |
| UBSan profile | 74 of 74 passed |
| ASan profile | 74 of 74 passed |
| ESP-IDF 5.5.6 Pager target (clean workspace) | built, 0 warnings, image 469,072 bytes (v0.1.210: 464,336) |
| ESP-IDF 5.5.6 T-Deck Plus target | built, 0 warnings, image size unchanged (344,272 bytes) |
| Python backend / tooling | 233 passed (3 skipped) / 267 passed (34 skipped) |
| JavaScript checks | 14 of 14 passed |
| `tools/check_project.py` (simulator scenarios, tour captures, manual examples, handoff verifier) | passed; browser and on-host embedded stages not run |

Not verified: anything on a physical Pager, including that charging starts,
that the gauge accepts the capacity write on this board revision, and that
the displayed percentage matches other firmware.
