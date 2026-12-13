# v179 hosting correction and accepted owner evidence

[Durable memory ledger](../../../.uai/long-term-memory.uai).

## Implemented contract

The existing owner-only bounded executable probe accepts the literal Ninja `.git.kitware.jobserver-pipe-` suffix followed by 1–3 ASCII digits, and no arbitrary suffix. It preserves the exact version token, uses the three numeric base components for the existing range check, and retains pre/post launcher digest, fixed arguments, output/deadline bounds, private working directory and owner/protection gates. CMake format is unchanged. No raw path or stderr is exposed. The dashboard presents the full version and range result. The read-only Linux membership probe classifies v1, v2 and hybrid from bounded `/proc/self/cgroup` text. v1 reports membership only; hybrid and v2 examine limits and access hints only for a validated canonical v2 mapping. No mount discovery for v1 paths, group creation, migration, control writes or signaling. Membership, hints and current-group limits do not prove delegation, effective quota or independent process-tree containment. The owner dashboard distinguishes these states. No job mutation route or SDK/native execution is enabled.

## Current evidence

Owner-returned redacted observations for v178 (2026-12-12, selected fields transcribed from supplied reports; not an independent live check). Public acceptance: project_version 0.1.178, build_id bb05dbd10c8a4a0963927d04756c7d5214dda68f68d28f824967611525bae978, package_match=true, layout=complete_project, layout_requirements_match=true, root_loader_matches=true, root_guard_matches=true, root_host_overlay_present=true, backend_guard_matches=true, backend_host_overlay_present=false, manifest_matches_disk=true, loaded_version_matches_disk=true, import_source_generation_matches=true, source_snapshot_matches_manifest=true, loaded_content_matches_manifest=true, startup_snapshot_consistent=true, loaded_identity_matches_current=true, loaded_layout_matches_current=true. Delegated report all ten checks true: deployment_files_match, head_has_no_body, health_live, health_ready, installer_policy, private_file_route_denied, public_write_denied, release_lock, source_identity, unknown_route_denied. Its unattempted owner probes are not failed storage/tool evidence.

Owner-only compatibility report bound to that build: Linux x86_64, unprivileged Python 3.13.18; Git, Bash, Make, GCC, G++, Python3 detected on PATH, CMake/Ninja detected in Python scripts but not on PATH, idf.py and three Xtensa compiler names not detected, sdk_export_hint=false. Both filesystem-free observations 1408936 MiB; soft limits AS/CPU/FSIZE unlimited, NPROC 1400, NOFILE 262144. Not effective account quotas. Root-local storage inside_root=true, outside_source=false intentional, candidate_http_denial_verified=true (bounded canonical harmless GET/HEAD only), both temporary write/readbacks observed, fixed Python child observed, GitHub/Espressif HTTPS responses observed (not downloads). CMake: version_observed, python_scripts, 3.31.10, launcher_sha256=c8068204f7bece3fde80fcab8882e740243dfe14d1bb88747c687419f48e5d3c, requirements_range_matches=true. Ninja: failed, python_scripts. Containment: not_detected. Private job ledger: not_initialized (expected). worker_execution_verified=false, build_authorized=false, flashing_enabled=false. These are owner-returned bounded observations, not comprehensive privacy, actual SDK/toolchain attestation or independent worker evidence.

Owner panel diagnostic v3 (one-time Python script, not WSGI or background worker proof):

```json
{
  "scope": "owner panel one-time Ninja version diagnostic v3; not web-worker proof",
  "python": "3.13.18",
  "ninja_package_version": "1.13.2",
  "cgroup_membership_kind": "v1",
  "private_location_checks": {
    "unique_complete_project_ancestor": true,
    "script_regular_not_symlink": true,
    "runner_unprivileged": true,
    "script_inside_project": true,
    "project_owned_by_runner": true,
    "project_not_group_or_world_writable": true,
    "private_directory_exists": true,
    "private_directory_not_symlink": true,
    "private_directory_is_canonical": true,
    "private_directory_mode_700": true,
    "private_directory_owned_by_runner": true
  },
  "script_parent_is_canonical_private": false,
  "ninja": {
    "state": "exit_observed",
    "exit_code": 0,
    "terminated_by_signal": false,
    "version_token": "1.13.2.git.kitware.jobserver-pipe-1",
    "v178_version_format_matches": false,
    "stderr_category": "empty",
    "elapsed_ms": 3
  },
  "build_authorized": false
}
```

Panel returncode 0. Earlier v1/v2 supplemental location failures came from a faulty script-parent assumption, not storage failure. The exact token reproduces the old regex rejection; new fixture tests pass. Panel execution establishes a runnable Ninja in that context, not the corrected web-worker result. Panel cgroup v1 is not proof of WSGI membership or containment. No more supplemental scripts, storage setup or pip install needed absent drift. Remove only the three uploaded temporary diagnostic scripts if still present. Do not publish or retain them in canonical root.

## Owner action

Deploy both verified v179 parts together, preserving host-managed directives and private runtime; restart Passenger. Open https://meshable.org/admin in the owner session, Run hosting compatibility test (not delegated JSON), return complete redacted JSON including build ID, tool observations, containment and ledger. Expect the full observed Ninja token with requirements_range_matches=true if the WSGI launcher works; v1 membership may return membership_observed. On failure return the redacted report or visible error. Open https://meshable.org/api/v1/deployment/acceptance to confirm exact v179 identity and source_snapshot_matches_manifest=true. Obtain provider confirmation of independent background ESP-IDF compilation permission, CPU/memory/disk/process/duration limits, and supported dedicated process containment, even if unsupported. Next agent reviews evidence and chooses the authorized worker path; no storage changes, installation, build, release or hardware actions without prerequisites and separate authority.

## Verification

Focused tool/membership suite 14/14 passed, including observed hosted token, supported ranges, denied unknown suffixes, v1 with no mount inspection, hybrid, malformed membership, drift and read-only behavior. Admin JS contract passed with exact token and v1/v2 presentation. Fresh regression: 70/70 affected admin, diagnostics and tool/membership tests (including the 14 focused tests); 160/160 tooling tests; ten JavaScript suites; all three opt-in local Apache integration cases passed. Full portal attempt timed out before a final result, so no full portal pass is claimed. The initial targeted owner-test command used the wrong class name; corrected command passed. No firmware host matrix or actual native build rerun. See external verification for archive checks. Actual live v179, native SDK, installed dependencies, provider permission, effective quotas, independent worker, complete startup semantic review, research-rights review and native/physical acceptance remain outstanding.
