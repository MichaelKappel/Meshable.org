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

## 7. Follow-up in 0.1.238 (owner, 2026-12-23: "quality rewriting where optimizing the code quality would help")

| Item | Change | How it was proven |
| --- | --- | --- |
| H5 reformat | All 265 hand-written C++ files in `firmware/` and `simulator/` laid out by `.clang-format` (clang-format 18). The two font tables and four test-vector headers are generated and compared byte for byte by their tools, so they are left alone (a first pass formatted the vectors and `check_project.py` caught it). Longest line now 100 columns apart from long strings and comments (56 lines). `SortUsingDeclarations: Never` added so the reformat moves no code. | `tools/format_cpp.py --write` compares each file's C++ tokens before and after (whitespace, comments and continuations ignored, adjacent string literals joined) and refuses any file whose tokens change. All files passed; host, sanitizer and target builds unchanged. |
| H5 gate | `tools/check_project.py` runs `tools/format_cpp.py --check` first; it skips with a note where clang-format 18 is missing, since other versions lay out differently. `tools/test_format_cpp.py` tests the token proof. | Unit tests; gate passes. |
| H4 CMake | `meshable_add_test(NAME TARGET SOURCES … [INCLUDES] [LIBS] [DEFINITIONS] [WARNINGS])` replaces 69 copy-pasted test blocks; 13 redundant per-target warning blocks removed (the project policy already applies them). `CMakeLists.txt` 660 → about 510 lines. Tests with arguments, properties or loops keep their own lines. | Old and new files configured in the same tree: every compile command (warning flags compared as a set), every link line and all 86 CTest cases with their commands and properties are identical. |
| Record sizes | New `contacts/records.hpp`: one place for the store names and largest sizes of the identity records (contacts, meshkey, meshpeers, corepeers, corechans). The app, the NVS store and the SD identity store use it; the identity file's room is computed from it with a static check. Before, the identity store repeated the sizes by hand and already disagreed on the channel count. | Host tests, including SD identity tests. |
| Duplication | `mesh/recent.hpp` (`Recent<T, N>`) replaces three hand-written rings: Meshtastic and MeshCore duplicate detection and MeshCore's shown-texts ring. Same behaviour, including starting filled with `T{}`. | New `recent_ring` test; all radio tests unchanged. |
| H8 (part) | The T-Deck test reads the version from `version.hpp` instead of a literal. | Test. |
| Static analysis | clang-tidy (bugprone, performance) over the app, MeshCore and T-Deck units: no real defects; unchecked-optional warnings are guarded by invariants the tool cannot see. Bare `memcmp` results in `portable_profile.hpp` now compare with `!= 0`. | Review of each finding. |

Still open from section 5: keyboard fault recovery (C4), the rest of single-sourcing the version (H8), migrating older tests to `check.hpp` (H2), splitting `shell.hpp`, `controller.hpp`, `frame.hpp` and now `contacts/app.hpp` (about 3,600 lines; candidates: the identity change, MeshCore channels and the settings screens), retiring the fixture path (H7), and memory compaction (M1). Rule from 0.1.238: run `python tools/format_cpp.py --write` before every handoff; the check gate enforces it.

## 8. Follow-up in 0.1.239 (owner, 2026-12-23: "Continue quality improvement deepdive")

| Item | Change | How it was proven |
| --- | --- | --- |
| H8 version | `CMakeLists.txt` is the one source. `tools/version.py` prints it, lists the seven literal copies that cannot read it (firmware header and its number tuple, website constant, bring-up sketch, issue template, README and import headings) plus six memory records, and `set X --previous-archive SHA` changes them all and writes the version transition. `tools/verify_handoff.py` fails on any disagreement. Python, JavaScript and C++ tests read the version (11 test files no longer change per release); `compile_probe.py` reads it too. The 0.1.239 bump was made with the tool. | `tools/test_version.py` (bump on a copy of the real files; refuses older versions, a bad digest and copies that already disagree); all backend, tool and JS tests. |
| C4 keyboard | `IdfKeyboard::resync()`: after a fault with the I2C session still current (a read over its 20 ms budget, a wheel turn during a batch, an uncertain edge) the keyboard starts a new observation instead of stopping the device. The first batch after it is read and dropped; afterwards a release whose press was not seen is dropped; a press of a key already held (a lost release) still faults. The runtime re-anchors input once (`reanchor_input`, shared with the wheel), re-syncs, logs "Keyboard input re-synchronised", and allows five per minute (`Budget`, shared shape with the wheel); a lost bus or a sixth fault still stops. On the stock Pager `keys_released()` cannot see the keys, so the keyboard's own edge tracking carries the safety argument: no key is replayed and no action fires without its press. | `test_idf_keyboard` (late read, dropped FIFO, new input works, dropped release, duplicate press faults, lost bus never re-synced); `test_idf_pager_runtime` (a late read in the real runtime drops the key, the next key works, the sixth in a minute stops). Not yet on hardware. |
| H2 tests | All 62 tests with local `CHECK` macros now use `tests/check.hpp`: file and line on every failure, all failures reported, `main` ends with `meshable_test::summary`. Before migrating, every local macro was compiled with a probe whose return converts only to `int`: none was used in a `bool` function, so no test had been passing failures as successes. | All 86 tests pass; a planted failing check reports its line and exits 1; no `main` returns success early. |

Still open: splitting `contacts/app.hpp` (about 3,600 lines) and the Pager `shell.hpp`, `controller.hpp`, `frame.hpp` (H6); retiring the fixture path (H7); the `dualmesh` names (M2); memory compaction (M1). Release procedure from 0.1.239: `python tools/version.py set X --previous-archive SHA`, edit the next prompt, `python tools/format_cpp.py --write`, then the checks.

## 9. Follow-up in 0.1.240 (owner, 2026-12-23: "Continue improvements")

H6, the monolithic UI, in two places. Neither change alters what any screen shows.

| Item | Change | How it was proven |
| --- | --- | --- |
| Pager `render_frame` | One function of about 1,200 lines drew every Pager shell screen. It is now 99 lines: the common header lines, `FrameInputs` (what every part is drawn from, with the shared scratch `line`), `render_overlay` (a `switch` over 12 per-overlay functions such as `render_network_review`) and `render_screen` (a `switch` over 18 per-screen functions such as `render_outbox`), then the shared hint lines. 40 functions in `frame.hpp`, the longest 115 lines. The split was made by a script: in each extracted case, `return;` (which ended `render_frame`) became `return true;` and a `break` at case level became `return false;`, with `break`s inside loops and inner `switch`es left alone (23 converted, 58 kept). No case fell through to the next. | Differential test against the v0.1.239 renderer kept as a reference copy: the real Pager shell, controller and key map driven by random keys, ALT chords, wheel turns, sleep, incoming messages on both networks and clock ticks, with random alert and failure inputs; 10,000,000 frames compared, none differ, covering 14 of 19 screens and 7 of 12 overlays. A planted one-word change was caught. The five screens random input cannot reach (contact edit, SD initialize, workspace remove, draft replace, archive shelf: they need SD or contact setups) were reviewed by hand, each converted `break` against the original; the existing unit tests render those screens and overlays and pass. The differential harness is not kept in the tree (it needs a 1,400-line copy of the old renderer). |
| `contacts/app.hpp` | The visual language (section hues, title bands, chips, avatars, rows, menus, chat bubbles, failure and match words: 17 stateless helpers) moved to `contacts/look.hpp` as `AppLook`, a private base of `App`, so views call them unqualified as before and nothing new enters the `contacts` namespace. `app.hpp` 4,035 → about 3,810 lines. | All 54 gallery screens (both devices) byte-identical before and after; all tests. |

Still open: `contacts/app.hpp` remains large (state-bound sections: setup, join tags, MeshCore, channels); `shell.hpp` and `controller.hpp` (about 1,500 lines each); H7 fixture path; M2 names; M1 memory compaction.

## 10. Follow-up in 0.1.241 (owner, 2026-12-23: "Continue high quality refactoring and automated testing deep dive")

Testing first: where the host tests did not reach, and what never had a test at all. Firmware behaviour is unchanged; the one source edit outside the tests corrects a comment in `idf_sx1262.hpp` (both image-calibration values are odd).

| Item | Change | How it was checked |
| --- | --- | --- |
| Coverage map | `tools/coverage.py`: builds the host tests with GCC `--coverage`, runs CTest and reads gcov's JSON (no other dependency). Reports line coverage per project file, lowest first (`--under`, `--top`, `--json`). A map for writing tests, not a gate. | First run: 87.8% of 20,487 lines. The radio drivers were at 0-2% (the LR1121, SX1262, ST25R3916 drivers and the Pager radio selector), the NVS contacts store at 24%. |
| Radio drivers | `tests/sim_radio_chips.hpp`: simulated SX1262 and LR1121 chips that answer SPI as their datasheets describe (opcodes, status bytes, two-phase LR11xx reads, registers, buffers, IRQ status) and drive BUSY and the IRQ pin. They log every command, can fail the Nth transaction and can hold BUSY high. `test_idf_sx1262` (177 checks) and `test_idf_lr1121` (118) check the real drivers byte for byte: power-up, TCXO, calibration, image calibration, frequency words, modulation and packet parameters, sync words, PA choice and clamps, IRQ masks, transmit and TX timeout, receive with RSSI and SNR, CRC and header errors dropped, the 3 s channel-busy latch, another chip, a crystal error, BUSY stuck (bounded, no hang) and an SPI failure at every step (fault, reset held, rail off). `test_idf_pager_radio` (38) checks the selector: LR1121 and SX1262 editions, an LR1121 fault never falls through to the SX1262 driver, an SX126x that answers then fails keeps its fault, no radio reports LORA ERROR once and the next configure probes again. | SX1262 0.3% → 87%, LR1121 0.4% → 90%, selector 2% → 91%. Writing the SX1262 test showed that a BUSY line stuck at power-up reads as "no chip" (absent), while one stuck after identification is a fault; both are right and now pinned. The simulations moved into one header with no change to either test's checks (same counts before and after). |
| Contacts store | `test_idf_contact_store` (28 checks) against the NVS stub, which now models every key the store uses (`corepeers` and `corechans` added): not opened, a fresh partition, record, key secret and blobs round-trip, damaged and oversized records read as corrupt (not error), a short secret is refused, commit and open failures, unknown keys, the standard ESP-IDF erase-and-retry recovery. | 24% → 100%. |
| Decoders of untrusted bytes | `test_decoder_fuzz`: a deterministic mutation fuzzer (no libFuzzer runtime on the build hosts). Seeds are real encodings: cards, message frames, join codes and saved records from the encoders; NDEF and Type 2 tag images; Meshtastic and MeshCore frames captured from two nodes exchanging announcements, channel text, private messages and acknowledgements. Mutations: bit flips, random and boundary bytes, inserts, deletes, truncation, splices, length bytes off by one. Properties: an accepted record re-encodes and decodes the same; the saved record is a fixed point of decode and encode; a MeshCore packet that parses serializes to the same bytes; returned pointers and lengths stay inside the input; both nodes take 3,000 damaged frames and then still receive a real message; stored MeshCore peers survive 4,000 damaged restores. 101,649 checks, 3.5 s under ASan and UBSan. | Clean under ASan and UBSan. Six bounds checks were removed one at a time to see whether the fuzzer notices: four were caught (MeshCore path length by the round trip, NDEF record length and the protobuf length by ASan, the Type 2 TLV length by the pointer check). The other two (the TLV length checks in join codes and cards) were not, and could not be: the shared `Reader` checks every read again, so those two lines are defence in depth. |
| Whole app | `test_app_monkey`: three devices (two Pagers and a T-Deck Plus) on simulated Bluetooth and LoRa air, each with Meshtastic and MeshCore nodes, driven by random keys and characters, time passing, devices leaving range, storage refusing saves and reboots from the stored record. After every step: printable NUL-terminated rows, at most one focused row, no more rows than the device shows, the stored record always decodes, the book within capacity; a reboot comes back with the identity and contacts held in memory (unless a save was refused since boot); Back always leads to the list or first-run setup. 30,000 steps by default (all 13 views reached, pairing, Bluetooth and LoRa messages, about 40 reboots checked); `MESHABLE_MONKEY_STEPS` and `MESHABLE_MONKEY_SEED` for longer runs. | 600,000 steps and six other seeds of 80,000 each under ASan and UBSan: no failure. A planted save bug (names cut to 8 characters) was caught by the reboot check. |

Coverage after this round: 91.6% of 20,493 lines (from 87.8%). Still low: the ST25R3916 NFC driver (0.4%, next to simulate like the radios), `idf_worker.hpp` (19%, FreeRTOS task glue), `bq25896.hpp` (48%), the Pager `frame.hpp` (69%, the screens random input cannot reach; see section 9).

Still open: the ST25R3916 simulation; `contacts/app.hpp` remains large (state-bound sections: setup, join tags, MeshCore, channels); `shell.hpp` and `controller.hpp` (about 1,500 lines each); H7 fixture path; M2 names; M1 memory compaction.

## 11. Follow-up in 0.1.242 (owner, 2026-12-23: the v0.1.241 next prompt, continue)

The next gaps on the coverage map, closed with simulations as in section 10. Two firmware faults found and fixed, both in the NFC driver.

| Item | Change | How it was checked |
| --- | --- | --- |
| NFC reader | `test_idf_st25r3916` (1,477 checks): a simulated ST25R3916 (register spaces A and B, FIFO load and read, direct commands, IRQ registers that clear on read, FIFO status) passing each frame to a simulated NTAG (REQA, two cascade levels, READ, WRITE with a 4-bit ACK, write locking). Bring-up and receiver settings; a real join tag read back to its link (short and 3-byte NDEF lengths); a tag written and read from the tag's memory; read-only, too small, unformatted, NAK and non-sticking writes; no tag, then one arriving; the tag pulled away at each of 30 frames while reading and writing; CRC and collision errors; another chip, the ST25R3916B, no oscillator (bounded), no power, bus down, an SPI failure at every bring-up step and during reads; 400 tags with random capability containers and contents. | 0.4% → 98%. **Fault 1 (memory safety):** a capability container claiming more than 888 bytes (any size byte above 111, possible on a forged or odd tag) let the read loop copy up to 8 bytes past the 888-byte buffer. It stayed inside the driver object, so ASan could not see it; the random tags showed it as a 896-byte result. The loop now stops at the buffer. **Fault 2:** a read-only tag (byte 3 of the container: low nibble write access, 0xF read-only, per the NFC Forum Type 2 layout) was written anyway and reported "failed"; the driver checked the high (read-access) nibble. It now reports "locked" without writing. |
| Crypto worker | `test_idf_worker` (119 checks). The FreeRTOS queue and task stubs can now be real (opt-in: `sdk_queue_stub::real`, `sdk_task_stub::spawn`; bounded queues, a detached host thread per task; default behaviour unchanged for every other test). Jobs leave the caller's thread for core 1, a done job must be reset before reuse, the queue takes 8 with one running and refuses the ninth (left idle, accepted later), four owners submitting 64 jobs at once each run once, and inline fallback with its log line when the queue or task cannot be made. | 19% → 100%; clean under ThreadSanitizer (three runs) and ASan with leak checks. |
| Charger status | `test_bq25896` (43 checks): all 65,536 status and fault byte pairs decoded and compared with a reference written from the SLUSC76C register tables, the derived facts (external power, charging, complete, faulted), every label distinct and short, the three-read telemetry through an I/O failure at each step and wrong identities; the header never writes. | 48% → 96%. |

Coverage after this round: 93.1% of 20,494 lines (from 91.6%). Still below 80%: the Pager `frame.hpp` (69%, screens random input cannot reach), `idf_pager_session.hpp` (77%), `main.cpp` (78%), `idf_portable.hpp` (80%).

Lesson for the fuzz and simulation tests: ASan does not see an overrun that stays inside one object (an array member followed by other members). Check the sizes a driver or decoder returns against what its input declared, not only that the sanitizer is quiet.

Still open: the screens of `frame.hpp` random input cannot reach; `contacts/app.hpp` remains large (state-bound sections: setup, join tags, MeshCore, channels); `shell.hpp` and `controller.hpp` (about 1,500 lines each); H7 fixture path; M2 names; M1 memory compaction.

## 12. Follow-up in 0.1.243 (owner, 2026-12-23: "Quality, Quality, Quality")

Correction first: the coverage totals in sections 10 and 11 were too high. `tools/coverage.py` left out files no test compiles, and one of them was `idf_bluetooth.cpp` (992 lines, all of Bluetooth). With it, v0.1.242 was at about 90%, not 93.1%. The tool now names such files next to the total.

### Bluetooth adapter: nine faults fixed

Found by reading the file, by scripted tests and by random event orders. The v0.1.242 adapter fails the new test in all 40 random seeds.

| Fault | Effect | Fix |
| --- | --- | --- |
| A message timed out after 20 s on a connection the contact had opened; NimBLE keeps waiting for 30 s, and the late answer was taken for the next message. | The next message shown as Delivered although it was never sent. | The timed-out link is closed; late answers are ignored; a message sent meanwhile is told "busy". |
| A device with a bond left from an earlier, failed or removed pairing could finish pairing while pairing mode was on without a code being shown. | A contact added without comparing codes. | Pairing needs a code accepted on that connection; choosing a device deletes any old bond first. |
| A pairing that was given up (rejected later, bad card, time limit) kept its bond. | Leftover bonds (see above) and used-up bond places. | The bond is dropped however the pairing ends, except a contact's. |
| Anyone could connect and do nothing. | Three idle connections blocked Bluetooth until they left. | Closed after 45 s unless secured (contacts) or paired. |
| A connection that opened just as the time limit cancelled it ran on without a limit. | A message or pairing that could hang. | Closed at once, reported as timed out. |
| A contact pairing again on a link carrying our message shared one "done" flag with it. | The message got no result; after an earlier message the pairing was refused. | The message ends with "busy" and the pairing starts afresh. |
| Giving up twice on a link slow to close. | Two results for one message. | Reported once. |
| Services and characteristics found on an earlier use of a link were kept. | Stale handles could be used. | Cleared for each use. |
| If NimBLE failed to stop, the next start initialised it a second time. | Two hosts over the same memory (read from the code, not seen happening). | Bluetooth stays off until a restart, and the log says so. |

`test_idf_bluetooth`: 658 checks including 40 seeds of 20,000 random events (connections, codes, answers, refusals, damaged data, time, closings). Before hand-off 6,000 seeds (120 million events) ran clean, and it is clean under ASan, UBSan and library assertions.

### SD card identities

`test_identity_files` (1,368 checks) runs the real card service and `SdFiles` on real files: a failure at every file call of a save, power lost after every possible number of bytes, 400 rounds of damaged copies, a swap during a save, two cards, and the task on its own thread. After any of these the card holds the old or the new identity, whole. One weakness fixed: a momentary read error on the newer copy at insertion silently brought back the older identity, and the next save replaced the newer one. Each copy is now read up to three times before it is given up.

### Every Pager screen

`test_pager_monkey` drives the real Pager shell with saved work, an archive and storage that answers, fails and changes. 200,000 steps reach all 19 screens and all 13 reviews (section 9 reached 14 and 7) and draw each in both looks; 4.5 million steps ran clean under the sanitizers. No fault found.

### Static analysis and stricter checks

clang-tidy 18 (clang-analyzer, bugprone, performance) over all 87 test programs and the firmware they include: no analyzer finding. 31 places read an optional without a visible check; they rely on screen state and are now exercised by the test above with library assertions on. The rest were style or false alarms, and were left. Every copy of untrusted or variable-length data in the contacts, mesh and driver code was read for overruns like the one in section 11: none found. `_GLIBCXX_ASSERTIONS` (empty optionals, array and string bounds) is now part of the ubsan and asan profiles; the whole suite passes with it. An attempt to detect overruns inside one object automatically (checked `memcpy` with `__builtin_dynamic_object_size`) did not catch the v0.1.241 NFC fault and was dropped.

### State

Coverage 95.2% of 21,227 lines, with no file left out: Bluetooth 96%, Pager `frame.hpp` 93% (from 69%), `idf_portable.hpp` 90% (from 80%). Below 80%: `idf_pager_session.hpp` (77%) and `main.cpp` (78%).

Still open: `contacts/app.hpp` remains large (state-bound sections: setup, join tags, MeshCore, channels); `shell.hpp` and `controller.hpp` (about 1,500 lines each); H7 fixture path; M2 names; M1 memory compaction. Removing a contact while Bluetooth is off leaves its bond stored; it can no longer be used to pair, but it takes one of 16 bond places. It is not purged automatically because identities on SD cards share the bond store.

## 13. Follow-up in 0.1.244 (owner, 2026-12-23: enterprise quality and automated test deep dive)

Coverage says a line ran. `tools/mutate.py` asks the next question: if the line were wrong, would a test notice? It plants one small bug at a time (a flipped comparison, an off-by-one, `&&` for `||`, a wrong return) in a copy of a file, rebuilds the named tests and lists the bugs nobody caught. Reading that list found the faults below.

### Firmware faults fixed

| Fault | Effect | Fix and proof |
| --- | --- | --- |
| Meshtastic: the packet on the air was known by its place in the send queue, but giving up on an unanswered message, or putting an acknowledgement in front, moved the queue without it. | The next message was taken for the one just sent: shown as sent but never transmitted, or transmitted twice; an acknowledgement could be lost, so the sender saw "not delivered". | `sending_` moves with the queue (`Node::drop`, priority insert). `queue_moves_while_sending` fails 4 checks on 0.1.243. |
| MeshCore: a channel message shares 160 bytes with "name: " and was cut to fit. | The end of a long message was missing at every receiver, and it was shown as sent. | Nothing is cut; the composer stops at `App::text_limit` and says "Longest message here: N characters." |
| MeshCore: a private message of 161-200 characters was refused by the radio side as "busy". | "Retrying" for hours, never sent. | The same limit; a message written while another network ran fails at once with "too long for MeshCore". `meshcore_message_length` fails 7 checks on 0.1.243. |
| MeshCore: transmit time was remembered for the last 64 packets only. | The 10 % hourly limit (EU 868) never took effect. The preset offered on the device is the US one, which has no such limit, so this needed settings copied from a paired contact. | `mesh/airtime.hpp` counts per minute for both networks and never less than what was sent. Meshtastic's own count could be up to a minute short; also fixed. |
| MeshCore: an advert was dropped if the crypto worker's queue was full. | A person missing until their next advert, up to 12 hours later. The queue holds more jobs than exist today, so it is not known to have happened. | It keeps its place and is checked a moment later. |

### Web installer

esptool-js 0.7.1 ends an install with a reset that only releases the reset line and never asserts it ([espressif/esptool-js#279](https://github.com/espressif/esptool-js/issues/279)), so the page does not restart the ESP32-S3; on the simulated chip it stays in the loader. (Corrected in section 14: the owner's log of a 0.1.243 install shows the device starting about four seconds after the page finished. Whether the page or the RST button did that is not known.) The page now restarts the device itself, as Espressif's Python esptool does: it clears a forced download boot and pulses reset, or lets the watchdog restart the chip when BOOT had been held. It also no longer stays locked if the cable is pulled during the last step. The USB tool is served by the site instead of a third-party CDN (finding A09-F001), unmodified, pinned by SHA-256 in a test, with its licences; the installer page may run scripts from the site only.

`tools/check_installer.py` runs the shipped page in Chromium against a simulated ESP32-S3 (`tools/sim_esp32s3.js`: USB, loader protocol, flash, reset and watchdog) and compares all 16 MB of flash afterwards. Twelve scenarios: fresh install, update keeping data, changed layout, manual download mode, wrong chip, a flipped bit, a pulled cable, refusals. It passes with the real Pager images. With the old reset the simulated device never restarts.

### Checks GitHub runs

Two GitHub jobs would have failed on 0.1.243 because the hand-off checks did not include them: Clang (four errors, all in test code) and the browser check (it still expected the old install page). Both are fixed and now part of the hand-off procedure.

### Tests

- `codec_limits` (4,526 checks): every writer (MeshCore, Meshtastic, join links, NFC, cards, messages, the saved record) at every buffer size, every reader at every truncation, in buffers of exactly that size.
- `identity_store_contract` (18,516): the SD identity format byte by byte, all limits, and 3,000 random changes against a model.
- `test_meshcore` 388 to 6,391 checks, `test_meshtastic` 503 to 552, NFC driver 1,544.

Planted bugs caught, before and after (random samples of 60-100; some survivors make no difference, such as `<=` for `<` where the values cannot be equal):

| File | Before | After |
| --- | --- | --- |
| `contacts/identity_store.hpp` | 62% | 91% |
| `mesh/meshcore.hpp` | 69% | 91% (all 290) |
| `contacts/card.hpp` | 69% | 92% |
| `contacts/book.hpp` | 46% | 73% |
| `mesh/meshcore_node.hpp` | 44% | 71% |
| `mesh/meshtastic.hpp` | 83% | 83% |
| `mesh/node.hpp` | 71% | 73% |
| `idf_st25r3916.hpp` | 71% | 77% |
| `contacts/join.hpp` | 77% | 72% (another sample) |
| `idf_bluetooth.cpp` | 83% | not repeated |

Coverage 95.4% of 21,241 lines. The Python tests for the host tools were also run as an ordinary user, where the 65 that root skips take part: 323 passed (one fixture depended on the developer's own git settings; fixed). They need the usual umask 022; with 002 the host tools refuse group-writable folders, as they should. A wait in the browser check that the page's content policy could block on a slow machine is replaced.

Still open: survivors in `node.hpp`, `meshcore_node.hpp`, `join.hpp` and `book.hpp`; the two networks count transmit time separately, so switching within an hour starts a second count; and the items left open in section 12.

## 14. Follow-up in 0.1.245 (owner, 2026-12-23: restarts with a half-drawn screen, dark keyboard)

The owner sent an install log (0.1.243, LR1121 Pager on Meshtastic) and a photo: "Seemed to have a problem, also keyboard should illuminate and it is not ... The issue in the image seemed to go away after a disconnected reboot."

### What the evidence says

| Seen | Meaning |
| --- | --- |
| "display ready" at 4.7 s, USB gone 4.5 s later; next start gone again after "LoRa radio: LR1121" at 4.3 s | The device restarted twice by itself. The page then stopped reconnecting, so later starts were not recorded. |
| No crash text, though the page was reading and crashes are printed over USB | Not a program crash, most likely. |
| Photo: painted down to about row 96, below it random display memory; light on; battery 8%, charging | The display itself had lost power. The firmware lights the screen only after a full picture, so the chip had been reset and its light pin was floating. |

Best explanation: the supply dropped when the screen light and the LoRa radio start added up on a nearly empty battery. This is an inference. Nothing in 0.1.243 recorded why a device started; now it does.

### Fixed or added

| What | How | Proof |
| --- | --- | --- |
| The start reason is known | `restart.hpp`: `RestartTrail` in memory that survives a restart keeps the stage, the seconds and the number of unexpected restarts in a row. Log line "Start reason: ...", and a note on the first screen when power dropped or the program failed. | `test_startup`; in the emulator a device that faults after every radio start reports 1, 2, 3 in a row |
| Screen first, then radio | `contacts/startup.hpp`: LoRa waits until the first screen is lit, plus 300 ms. After the third unexpected restart in a row it stays off ("LORA PAUSED"; My network, "Try LoRa again"). | `test_startup`; emulator: fourth start stays up |
| No stale picture | The light pins are driven low before the app starts (`MESHABLE_LIGHTS_OFF_EARLY`). | Linked in both images; not seen on hardware |
| Start 1.7 s shorter | `CONFIG_SPIRAM_MEMTEST=n` | Estimated from the owner's log timestamps |
| Keyboard light | Pager: LEDs on GPIO 46, 1 kHz PWM at the vendor's level 127. T-Deck Plus: command `{0x01, duty}` to the keyboard. On while the screen is on, off with Energy Saver; ALT+B, Device tools Settings, or the row in the T-Deck list. The setting existed since the first shell but nothing drove the LEDs. | `test_idf_pager_runtime`, `test_tdeck_contacts` |
| Device settings are kept | Brightness, volume, keyboard light, mute and Energy Saver in NVS "devsettings", outside every identity, saved 1.5 s after the last change. They were offered but forgotten at every restart. | `test_startup`, `test_idf_contact_store` |

### Found on the way

- **Restart loop on MeshCore with saved people** (0.1.235 to 0.1.244; shown with the Pager's call chain, and the T-Deck Plus had the same code and stack size). Reading the saved people needed 6.2 KB of stack in one function and about 8.7 KB of the main task's 8 KB along the call chain. The emulator shows "stack overflow in task main" at every start. It does not match the owner's log, which is Meshtastic. The list is now read in place, and the main task has 12 KB. The existing stack check looked at single functions; `tools/stack_depth.py` adds up call chains (portable code of the main task: 5.8 KB; the same check finds 7.7 KB in 0.1.244 and fails).
- **A tap on the title or the hint row moved the highlight one row down** on the T-Deck Plus, except when it was already on the last row, which is where the old test looked. With the two-tap rule that could make the next tap choose a neighbour.
- **The website gave up after two disconnections** and called one after "display ready" normal. It now follows up to six, names an unexpected one, shows the reason, and gives advice once. "Monitor USB" follows restarts too.
- **Seven website script checks were never run** by `check_project.py`, among them the one for the installer's console. All passed; the list is now the folder.

### State

Host coverage 95.7% of 21,544 lines; 101 host tests, 328 tool tests, 240 website tests and 14 installer scenarios. Not run on hardware. Still open: whether power really was the cause (the next log says), the items of sections 12 and 13.

## 15. Follow-up in 0.1.262 (owner, 2026-12-29: once and only once)

The owner: "Let's do a code debt round focused on quality and "once and only once" and dry "do not repeat yourself" coding standards."

**Measured first.** `tools/repeats.py` finds pieces of 70 words or more with the same shape, whatever their names, numbers and texts, because a copy is made to change exactly those; tables of data do not count. A finder that wants equal names sees 22% of it in the firmware.

| Area | Repeated words before | After |
| --- | --- | --- |
| Firmware, without the two font tables | 8,013 (1.8%) | 4,388 (1.0%) |
| Website (server and scripts) | 773 (0.9%) | 388 (0.5%) |
| Tools | 6,349 (3.2%) | 1,638 (0.9%) |
| Tests | 16,941 (2.6%) | 13,188 (2.0%) |

**What has one place now**

| What | Before | Now |
| --- | --- | --- |
| Numbers in bytes, CRC-32 | about 25 places, 6 times the CRC | `base/bytes.hpp` |
| Kinds of characters, hexadecimal and decimal digits, clipped text | 10 files | `base/text.hpp` |
| Lines of waiting things that move up | 6 loops in the two mesh nodes | `base/queue.hpp` |
| SHA-256 and SHA-512 | two classes | one method with the numbers of each, `mesh/sha2.hpp` |
| Starting the radio, asking it, the queue, the hourly limit, one packet on the air | both mesh nodes | `mesh/sender.hpp` |
| The LoRa chips | two drivers of 420 and 380 lines | `idf_lora_chip.hpp`, a table of command numbers for each chip, and what only one of them does |
| Connecting the parts of a device | written twice in `main.cpp` | `idf_device.hpp` |
| Marked row, keys, notes that go away | three groups of pages, and 18 times in the app | `contacts/choosing.hpp`, `App::moved()` |
| Private files of the website | six ways to open and check one | `app/domain/private_files.py`, `strict_json.py` |
| The list of the site's pictures of a screen | four files | `app/deployment.py` |
| Checks of the owner's reports | nine programs with the same rules | `tools/kept_reports.py` |
| A browser with the site | five programs | `tools/site_browser.py` |
| Invented radios, folders, screens in tests | up to eleven copies | `shell_doubles.hpp`, `instant_air.hpp`, `screenshots.hpp`, `temp_folder.hpp`, `gate.hpp`, `test_tools.hpp` |

**Proof that behaviour stayed:** all 240 pictures of the device pages are the same, byte by byte, before and after; every byte that both radio drivers send to their simulated chips in 3,676 checks is the same, except that the SX1262 driver reads one register a step later; the records older versions saved are read as before; both device programs are a little smaller.

**Found on the way**

- **Two messages sent in a row could arrive in the wrong order.** Each waits a random moment before it goes, so the second one could go first: about half of the time when both were waiting, on both networks. Now the second never goes before the first. The order test in `test_places` had passed by luck; `two_in_a_row` in `test_meshcore` and `test_mesh_relay` fails without the change.
- The LR1121 driver took no notice when it could not clear a damaged frame; the SX1262 driver called it a fault. Both do now, checked by a failure at every step (`failures_on_the_air`).
- MeshCore devices spread their waiting times by their own key now, as Meshtastic ones did by their number.
- The bad-input search had its own build and had not followed two merges. It is compiled with the host tests now (`bad_input_builds`).
- Nine tests of the host's build ran five times, because test classes were built on each other: 67 runs, now 23 different tests.

**Left on purpose:** pieces that only look alike (lists of words for states), the fixed records of the older Device tools and the SD workspace, which no device writes any more, and repeated steps in long tests, where a reader wants to see them.

