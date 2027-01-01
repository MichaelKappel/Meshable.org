# Verification and release gates

Status: written before the devices ran (before v200). Its rules hold for the code it describes; where it says that hardware, a driver, a build or an approval is missing, that is from its day. What is true now: [progress](../../../.uai/progress.uai#current-root-milestone); the checks in use: [test plan](../../../.uai/test-plan.uai#what-runs-and-when).

## Local baseline

Current consolidated command: `python tools/check_project.py`; nine native CTest suites, both simulators (including scripted end-to-end scenario), 18 portal and 22 development-tool tests, Node scripts and UAIX integrity. `--embedded` and `--browser` require those real environments; skips explicitly reported. [Integration evidence](../reports/pager-integration-proof.md#validation).

Run from repository root: `cmake -S . -B /tmp/meshable-native -DCMAKE_BUILD_TYPE=Release`, `cmake --build /tmp/meshable-native`, `ctest --test-dir /tmp/meshable-native --output-on-failure`; execute simulator. Run `(cd backend && python -m unittest discover -s tests -v)`, `python -m unittest discover -s tools -p 'test_*.py' -v`, `node backend/tests/check_installer.js`, `node backend/tests/check_file.js`, `python tools/verify_handoff.py`. Local CTest exercises messaging (including stop and partial-start failures), inbox, the actual sketch with an Arduino stub, and the host-only charger probe. Node mocks the DOM and release API. They do not prove hardware, browser or deployment behavior.

[Charger contract and remaining physical gate](charger-bootstrap.md#remaining-physical-safety-gate).

## Physical and release evidence

| Gate | Required verification | Proof owner |
|---|---|---|
| G0 | Real SDK compilation and memory report; verify source and binary receipt; no upload | Development operator |
| G1 | Board revision, vendor charger initialization sequence and readback, bus/rail state, safe failure, recovery baseline; review before powering new firmware | Hardware engineer/operator |
| G2 | Controlled physical USB and reboot test with no RF; demonstrate approved recovery | Operator with separate permission |
| G3 | Display, keyboard/encoder, wake, low-battery/charge state, measured power in fixed workloads; compare baseline not anecdotes | Hardware test |
| G4/G5 | Legal test profile, real peers, repeated ACK cycles, timeouts, duplicate/invalid packets, authentication and protocol limits | Protocol integration test |
| G6 | Manual network switching/lease failures, queue and inbox saturation, accurate delivery states, persistence/privacy if added | Integration + hardware |
| G7 | Reviewed binary/flash layout, provenance, recovery, actual Chrome/Edge Web Serial and disconnect behavior, private path checks, HTTPS and production smoke, explicit release approval | Release operator |

Acceptance is not inferred from compile receipts or native tests. Measure RAM/flash/latency/power only on target; define thresholds after baseline, not arbitrary percentages. No live host or physical operation is authorized by a local source handoff. The current sketch lacks charger init: no physical boot even after G0 until G1. Full browser and database checks remain conditional; MySQL unused. Verify private-source and secret exclusion when packaging, and hash every durable record. See [roadmap](pager-roadmap.md#stage-gates).

Back: [test memory](../../../.uai/test-plan.uai), [pointer ledger](../../../.uai/long-term-memory.uai).

[Release failure coverage](radio-lifecycle.md#integration-and-compatibility) is native-only; G6 needs a real board arbiter and driver fault tests.

## Full flagship acceptance

Use [capability inventory](../decisions/flagship-capabilities.md#capability-inventory) and [cross-network acceptance](../decisions/flagship-capabilities.md#cross-network-acceptance) to track each feature in supported network modes, as well as offline behavior and transition failures. Do not mark overall coverage complete on the basis of G7 or basic messaging alone. Unsupported combinations require explicit evidence, explanation and review.

[Energy acceptance ENG-01–06](energy-saver.md#physical-integration-and-acceptance) extends G3/G4/G5: explicit screen-on/off and normal/Saver matrix, real sound, RX/TX/ACK, current and recovery.

0.1.18 owner SD-first preference and persistence acceptance: [storage specification](sd-first-state.md#product-directive). Host preference journal only; history, profiles, keys and physical card remain pending.
