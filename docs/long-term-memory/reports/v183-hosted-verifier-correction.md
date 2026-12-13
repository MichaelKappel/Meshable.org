# Hosted deployment verifier correction

## Implemented contract

The owner returned v182 SSH evidence: both archive digests passed; all 3,213 files were restored to the canonical root, and strict local verification initially returned the expected v182 fingerprint. After application startup, live CLI verification stopped locally on the root deployment controls. A read-only check showed matching normalized manifest, layout, loader and portable guard; the root host overlay was present. Strict root guard verification was false. No served HTTP success was established by that failed invocation. The nested earlier extraction was not removed; extra files remain unreviewed. Python 3.13.18 was active. This evidence establishes an inappropriate strict archive check on the deployed host, not effective Apache access-control proof.

The corrected CLI chooses explicit hosted verification only for `--url`. The existing `verify` API defaults to strict archive mode, including canonical root and backend guard bytes. Hosted mode normalizes only the exact delimited portable guard blocks using the existing runtime contract; it verifies all other manifest bytes and the root loader/layout. Missing, duplicate or altered blocks still fail. The CLI reports root/backend overlay presence without exposing overlay content, and keeps all existing live checks. It does not regenerate the manifest on the host, modify guards, launch an SDK or authorize installation. Deployment guidance distinguishes the two modes.

## Validation

Fresh v183 deployment and deployment-check tests: 22 passed, including strict/hosted mode dispatch, both guard overlays, altered/duplicate guard rejection, source tamper, loader drift and served HTTP comparisons on loopback. Broader tooling test run reached a 15-second timeout; not a full pass. Native firmware and real hosting execution were not performed; live v182 HTTP identity still needs verification. The report is scoped to this software blocker, not comprehensive startup semantic recovery, release or independent acceptance.

## Continuation

Keep the foreground controller unchanged. Verify served identity before separately authorized setup, with actual upstream SDK install/export review and private path protection. Do not repeat host-capacity investigation or reset stage slots. Preserve owner-managed host directives and private runtime. The v183 package is local, not deployed. The owner can verify the existing v182 deployment from a clean trusted local copy, or use v183 after separate deployment approval.

[Durable pointer ledger](../../../.uai/long-term-memory.uai)
