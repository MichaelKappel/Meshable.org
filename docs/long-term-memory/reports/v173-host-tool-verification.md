# Owner-returned hosting acceptance and v173 executable verification

Back: [durable ledger](../../../.uai/long-term-memory.uai).

## Current evidence

Owner submitted this redacted owner-dashboard compatibility report after the root-local storage change. It resolves the prior storage-configuration blocker: inside-root, bounded canonical HTTP denial, candidate temporary write/readback and diagnostic temporary write/readback all pass. The legacy outside-source field is deliberately false. The report has no deployment version or build fingerprint; it is consistent with the v172 storage implementation but does not independently establish the exact live source revision. The separate previously returned v171 deployment report matched its expected fingerprint. Fresh independent retrieval of the live acceptance URL was inaccessible in this round. Provider permission, actual account quota, sustained worker, broader privacy, SDK download and native compilation remain unverified. Do not ask for the same storage setup again absent drift or relevant new evidence. No credentials or private paths retained.

```json
{
  "schema": 1,
  "scope": "same-host build prerequisites only",
  "host": {
    "linux": true,
    "architecture": "x86_64",
    "unprivileged": true,
    "python": "3.13.18",
    "tools_on_path": {
      "git": true,
      "cmake": false,
      "ninja": false,
      "bash": true,
      "make": true,
      "gcc": true,
      "g++": true,
      "python3": true,
      "xtensa-esp32s3-elf-gcc": false,
      "xtensa-esp-elf-gcc": false,
      "xtensa-esp-elf-g++": false,
      "idf.py": false
    },
    "tools_in_python_scripts": {
      "cmake": true,
      "ninja": true
    },
    "sdk_export_hint": false,
    "source_filesystem_free_mib": 1410159,
    "process_soft_limits": {
      "AS": "unlimited",
      "CPU": "unlimited",
      "FSIZE": "unlimited",
      "NPROC": 1400,
      "NOFILE": 262144
    },
    "limitations": [
      "PATH discovery is not executable or SDK identity verification.",
      "Filesystem space and process limits do not establish hosting quota or sustained build capacity."
    ]
  },
  "candidate_directory_outside_source": false,
  "candidate_directory_inside_root": true,
  "candidate_http_denial_verified": true,
  "private_filesystem_free_mib": 1410159,
  "temporary_write_readback": "observed",
  "site_private_temporary_write_readback": "observed",
  "fixed_python_child": "observed",
  "direct_tls_http_response": {
    "github.com": "observed",
    "dl.espressif.com": "observed"
  },
  "build_authorized": false,
  "flashing_enabled": false,
  "limitations": [
    "A response from a fixed HTTPS host is not proof of SDK or tool downloads.",
    "Candidate HTTP proof is bounded to harmless canonical GET/HEAD fixtures; no comprehensive external privacy, background worker, account quotas, compiler execution, SDK pin, or native build verified.",
    "No SDK installed, firmware generated, release changed, or device accessed."
  ]
}
```

## Implemented contract

The explicit owner-session POST now prefers the active Python scripts directory for CMake/Ninja, otherwise uses an absolute PATH discovery. After private storage and canonical HTTP protection, successful write/readback and fixed Python child, fixed `--version` calls run with minimal environment, root-local private cwd/HOME/TMPDIR, bounded stdout (4096 bytes), three-second deadline and failure process-group cleanup. Only numeric version, discovery class, selected launcher SHA-256 before/after, and requirements-range match are returned. Neither raw output nor executable paths are returned. This is a launcher observation, not transitive tool provenance or an SDK/compile test. Delegated diagnostics, passive GET and legacy Basic sessions do not invoke the executable probes. The owner POST rechecks deployment acceptance after probing and returns the bound build fingerprint. Dashboard shows per-tool observations; pip instructions are conditional on missing dependencies. Public build guidance distinguishes the not-yet-adapted offline workshop from the mandatory root-local hosted architecture. Runtime version increment is synchronized to v173. Existing SDK/workshop execution guards and installer lock remain intact.

## Planned worker state contract

This is a design, not a running worker or implemented durable job store. Use only root-local meshable-private/ with separate fixed job, SDK, tool-cache, workspace and log areas, independently denied externally and excluded from packaging. Before executing any live worker, obtain provider permission, measured account quotas, a current deployment-bound observation and review isolated process lifetime. Use a fixed compile-only job type; an explicit owner-approved request binds the exact source manifest, pinned SDK identity and policy revision. No delegated job creation, user-controlled command or path. A worker outside Passenger acquires an exclusive lifetime lock, then claims a single immutable job ID; persist each bounded stage using exclusive temporary file, fsync, atomic same-directory replacement, directory fsync and readback. Proposed states: queued, claimed, preflight, compiling-first, compiling-second, comparing, candidate-review-pending; terminal failed, cancelled, interrupted. Cancellation is a durable request, not terminal until verified process-tree exit; loss of owner lock or unknown process identity fails closed and never retries installation or compilation automatically. Stale source, changed SDK, unreadable state or uncertainty leaves release locked. Logs must be size-limited and private; public/admin status uses allowlisted stage codes and counters only. Native workshop adaptation is blocked until permissions/capacity and isolated worker proof, then require two real builds, verified receipts, offline image inspection, maps and stack data. No live execution authorized by this report.

## Verification

Incoming two archive SHA-256 values, combined manifest SHA-256, exact combined manifest inventory, safe entries and CRC passed (3,221 files); intake placeholder-only. Four new focused tool-probe tests passed: version/launcher digest/range, output redaction and cap, deadline, and no execution without owner and private protection. Initial full portal run: 168 discovered, 165 passed and three opt-in Apache cases skipped; it included the owner-session executable-observation/deployment-fingerprint contract. Initial tooling run had a handoff-version failure while the memory edits were unfinished; do not count as a clean run. After synchronizing version, memory and minimal predecessor evidence, all 147 tooling tests passed. The three opt-in local Apache tests passed, including root/backend denial and complete project Apache/WSGI surrogate (not Passenger). All ten Node script contract suites passed, including the new admin handler success/error test with hidden candidate controls. In the receiving sandbox only, actual CMake 3.31.6 and Ninja 1.12.1 were run via the bounded launcher probe and matched required ranges; this was not hosted execution or independent worker proof. Website build fingerprint: `441f129daf0274a9ea2fb3048d3fd5419673c519dd0edff074d142f144e77fd5`. See final external verification for exact final package results. No SDK installation, real native compilation, hardware execution or remote writes; full startup semantic and research-rights review incomplete. Prior v172 ASan selected evidence remains historical, not a new test of v173.
