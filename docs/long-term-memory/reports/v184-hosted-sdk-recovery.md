# Hosted SDK setup recovery

## Implemented contract

Owner-returned served v183 identity passed (917565aa34d5a31a85eed9a81f78b489b68411ecc578cb09df5beb4eef90f784). Setup ran on the actual site, acquired the pinned ESP-IDF checkout and recursive submodules, and checked 28,181 tracked entries totaling 476,207,820 bytes. The six tool archives downloaded and reached extraction; the installer then failed at Python environment creation, exit 1, because the application virtual environment's interpreter was selected. The owner confirmed the corresponding non-virtual base interpreter is Python 3.13.18. This is a sanitized observation, not proof of working binaries or complete dependency installation. No target compilation occurred. Account-specific paths and raw logs are excluded.

The v184 controller selects the base Python directory ahead of the application environment on a clean PATH and verifies the actual `python3` selection, version and non-virtual prefix before running SDK installation or export. The pinned upstream install script uses `tools/detect_python.sh`, which chooses compatible `python3` first. The application environment's bin directory remains available for existing CMake/Ninja; actual executable selections must still pass native preflight. The source and installer remain pinned, and root-local environment paths remain unchanged.

The explicit `recover-setup` operation is limited to the exact verified incoming v183 source/website identity and native source inventory, the retained sdk-install failure with exit 1 and matching prior stage markers, and no existing build, successful setup or recovery attempt. It reuses the original root-local SDK and tool caches, verifies both old/new private paths and checks the pinned tracked tree before and after invoking the upstream installer. It does not run Git acquisition again. A separate `setup-recovery/` slot contains new evidence and a current-source-bound result; original failure bytes and logs remain untouched. Installer cache reuse is subject to upstream checks; corrupt or missing tool archives may be downloaded by upstream. Build and status use the recovery receipt when present. No automatic retry or deletion. Redacted failure stage, exit code and exception type are returned when a terminal record exists. No HTTP launcher, detached process, firmware unlock, or remote action.

## Validation

Local controlled fixture tests passed for foreground output, authority, private paths, base Python selection, successful setup, exact recovery with retained failure, wrong prior identity, wrong SDK, no replay, build receipt use, status, interruption and source drift. No SDK was downloaded or installed in the local tests and no actual native firmware compile or real hosting recovery is claimed. Broader regression and complete semantic startup review remain unverified. See the standalone delivery verification for fresh test counts and package checks.

## Owner continuation

Deploy both v184 root parts together only with owner authorization, retaining the existing `meshable-private/` tree and host directives. Verify served v184 identity using `python backend/verify_deployment.py --url https://meshable.org` with the application interpreter. Separately invoke `python -u backend/run_hosted_native.py recover-setup` from the canonical root; expect `state: setup-complete`, `flashing_enabled: false`. If blocked, preserve both attempts and return sanitized stage, exit code and exception type. Only after successful setup and separate compilation approval invoke `python -u backend/run_hosted_native.py build`; expected `candidate-review-pending`. Actual native acceptance gates remain unchanged.

[Durable pointer ledger](../../../.uai/long-term-memory.uai)
