# v182 foreground native controller

## Implemented contract

Local continuation of the two checksum-verified v181 archives. Added `backend/run_hosted_native.py` with explicit setup/build selection; fixed `meshable-private/hosted-native/` paths; separate immutable setup and build slots; one foreground operation lock; fresh harmless canonical and nested GET/HEAD denial; shared SDK pin, tracked-tree validation, native inventory, executable identity, repeat receipts and candidate inspection. Hosted compilation uses the verified CMake executable and serial build targets. Offline guards remain. Bounded direct-child output, timeout and failure/interrupt handling do not establish descendant containment. The read-only owner-session status endpoint cannot start jobs. Existing probe/native ledger evidence is preserved; the new fixed operation markers are separate, not a second active worker.

## Validation

Ten controlled tests passed under an actual unprivileged Linux account, including real foreground process output/exit, timeout/output limits, fixed path/permission/symlink checks, mocked setup-to-build orchestration, source/SDK drift, failure, interruption, concurrent lock, no replay and owner status access. Existing offline workshop tests: eight passed. No actual SDK download, native compile, target toolchain custody, live privacy or deployed revision proof. Full Python tooling suite: 186 passed after correcting the source-review allowlist and a duplicate-route fixture missing a separating newline. All ten JavaScript check scripts passed (deployment comparison updated for the new entry). Full backend suite exceeded the execution limit; no complete backend pass claimed. Extended firmware and live Apache/host acceptance remain unverified.

## Remaining boundary

Review upstream install/export behavior and actual panel argument support before separate live authorization. The fixture workshop result is not a real candidate. No host resource investigation, release, flash, deployment or publication. Complete startup semantic assimilation and independent pickup are not claimed. Preserve G0/G1, protected anchors, retained original research and open rights/evidence gaps.

Back: [durable pointer ledger](../../../.uai/long-term-memory.uai).
