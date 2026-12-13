# Meshable v0.1.169 — owner-returned live hosting evidence

Scope: owner supplied the delegated diagnostic JSON in chat. The following are reported live observations, not independent external TLS or hosting-control validation by the assistant. No token, credential, host path, or sensitive logs retained.

- Running and on-disk version: 0.1.169. Loaded and current build ID: `8f866b5e90c8f41a4c23530307752198ecd16b5f896500492aabbf015509f305`. All reported identity flags passed; complete project, root host overlay present, backend overlay absent.
- All ten in-process checks passed; flashing remains disabled. The delegated browser report was successfully returned without a manual review marker.
- Linux x86_64, unprivileged, Python 3.13.18. Git, Bash, Make, GCC, G++, Python 3 on PATH. CMake, Ninja, idf.py and legacy xtensa-esp32s3-elf-gcc lookup absent. No exported SDK hint. Fixed Python child, site-private temporary write/readback, direct TLS HTTP response from github.com and dl.espressif.com: observed.
- Source filesystem free space reported 1,407,184 MiB in active probe; AS, CPU and FSIZE unlimited; NOFILE 262144, NPROC 1400. These do not establish hosting account quotas or actual available RAM.
- candidate_directory_outside_source false; private_filesystem_free_mib null; temporary_write_readback not_attempted. These do not establish a working separate build/candidate workspace. Build authorization false.

## Local source inspection in this turn
All four SHA-256 entries in the v0.1.169 outer checksum file verified. Inspected actual `tools/native_build_host.py`, `tools/build_native_idf.py` and `backend/app/application/build_host_report.py`. The existing workshop already implements pinned SDK acquisition, SDK identity checks, two builds, offline inspection and candidate packaging. Its private evidence path must be new, empty, outside the source tree and mode 700. It requires an explicitly reviewed device-free unprivileged Linux host. The current compatibility report looks up the legacy compiler name `xtensa-esp32s3-elf-gcc`; actual native preflight checks `xtensa-esp-elf-gcc` and `xtensa-esp-elf-g++`. Report both names or use the actual pinned exported tool identities next round.

## Next connected implementation milestone: same-host Build Center
1. Preserve zero-manual-marker owner/delegated access and canonical redirects. Keep delegated diagnostics read-only with no build authority.
2. Provision a private account-owned build workspace outside the public source/document root, on the same host/account. Prove protection and writable capacity; preserve workspace across source ZIP updates. Do not reuse the diagnostic-token directory for compiler work.
3. Check provider permission, account resource quotas, executable filesystem, virtual environment support, actual Python compatibility and worker lifetime. Use a bounded benign detached-worker survival test across HTTP requests; no SDK installation from a request thread.
4. Implement a fixed, authenticated owner-only job action, private durable stage state, single-job exclusion, process-tree resource/time limits, minimal environment, private logs and redacted progress. No arbitrary command input or SDK installs from delegated links.
5. Reuse pinned existing workshop to acquire/install SDK and its tools into private account storage, run real preflight, then explicitly authorized two native diagnostic builds. Keep firmware private; no release authority from compilation. Review exact artifacts and measured resources; physical G1/recovery and separate release approval still required.

No source changes, remote actions, SDK install, compilation, candidate serving, release unlock or device operation performed in this assessment. No version increment. Keep the original recursive prompt and protected records unchanged until a substantive implemented checkpoint.

[Durable ledger](../../../.uai/long-term-memory.uai).
