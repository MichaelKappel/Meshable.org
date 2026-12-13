# v178 tool selection contract

[Durable memory ledger](../../../.uai/long-term-memory.uai).

## Implemented contract

The existing offline compile-only workshop now binds six executable observations (Python, IDF, C/C++ compiler, CMake and Ninja) before configuration, comparing fixed exported tool selection against the actual CMake cache after a fresh `idf.py reconfigure` and before the main `build` action. A configure action may itself perform compiler identification probes. Observations contain executable SHA-256 and bounded version strings; compiler target names are checked. When an expected identity is available, changed executable bytes are rejected before its version invocation. Repeat checks follow main build and each size action. Exported tool and CMake identities, project source and the pinned SDK are revalidated at stage boundaries; no receipt is written on mismatch. The explicit offline preflight writes a private `preflight-tools.json` in addition to its private log. The workshop validates its exact schema, records its digest, supplies that identity to both build invocations before configuration, checks each resulting receipt and rechecks the record before success. The result binds the preflight digest. Native receipt schema 3 is unchanged; source inventory binds the implementation. The public build-readiness guide explains the gate. This is consistency under a reviewed, exclusively owned offline host, not a toolchain authenticity/dependency attestation, sandbox, race-free proof, or hosted execution authorization. Actual IDF configuration and CMake selection behavior remain untested with the real SDK. The existing offline workshop's guards and the separate root-only hosted rule are preserved.

## Current evidence

Local executable fixtures test actual version invocation and reject changed bytes before invocation. Synthetic orchestration checks reject a previous-preflight mismatch before configure, CMake selection mismatch before main build, post-build drift before size/receipt, invalid/changed/duplicate preflight JSON and changed first receipt before second build or candidate. These are not actual ESP-IDF or native compile results. No new hosting report accompanied this assignment; public acceptance retrieval remains unavailable. Earlier owner-returned root-local storage evidence remains valid within its bounded scope. Provider permission, effective quotas, independently sustained worker, dedicated containment, actual SDK checkout, ignored dependencies and installed-toolchain custody remain open. No live entry, job mutation route, SDK acquisition/installation, native compilation, deployment, publication or hardware operation performed.

## Verification

See current progress and external delivery verification for exact fresh results and limitations. Complete startup semantic/research-rights review, real browser, firmware matrix and native/physical acceptance remain incomplete.
