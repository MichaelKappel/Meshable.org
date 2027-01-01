# Meshable OS agent entry

Meshable OS is firmware for the LILYGO T-LoRa Pager and T-Deck Plus, and for the SenseCAP T1000-E as their tracker, with the website https://meshable.org that builds it and installs it over USB. This is the single project root for people and agents. Nested AGENTS.md files, where present, add rules for their folder.

## Start here

1. Check the copy you have: [picking the project up](.uai/operations.uai#picking-the-project-up). Start from the newest delivered ZIP; a clone of the repository can lag behind it.
2. Read [.uai/startup-packet.uai](.uai/startup-packet.uai), then the records in the order of [.uai/index.uai](.uai/index.uai). [Progress](.uai/progress.uai#current-root-milestone) says what is true today, [next actions](.uai/next-actions.uai#current-maintenance-priority) what comes first.
3. Look at the code and run its tests before trusting any text, this one included. Correct what you find wrong.
4. Scan both intake folders under `agent-file-handoff/`.
5. Work, then follow the [release procedure](.uai/operations.uai#release-procedure).

Setup and future update URL (preserve verbatim): https://uaix.org/en-us/tools/ai-memory-package-wizard/?memory=docs-folder&file-handoff=1&loops=1

## Authority

- The agent inspects, implements, tests and packages locally. It does not push, deploy, start workflows, release, flash, unlock an installer or operate a device. The owner does these, and checks in personally (2026-12-08).
- [Totem](.uai/totem.uai), [Taboo](.uai/taboo.uai) and [Talisman](.uai/talisman.uai) are protected: change them only when the owner names the file and the change. The amendments of December 2026 are the owner's.
- Never ask for or store passwords, keys, tokens or private logs. Never claim a test, a delivery or a device result without the proof.
- Always tell the owner what is needed from them, in plain words, in every final reply.

## Owner rules for every round

- **Delivery (2026-12-17).** One complete root ZIP, deployed over the existing Spaceship Python application. The site compiles the firmware on its own host and offers a successful build on /install by itself: no GitHub build, no local flasher, no separate upload or publication step. [Established path](.uai/operations.uai#established-root-deployment-and-firmware-path).
- **Version.** Every delivered change to firmware or website raises the one shared version by a patch step; ZIP name, website, firmware, documents and memory all show it (`tools/version.py`). Never reuse a version under a new file name. Memory-only maintenance keeps the version.
- **Size of a round.** Large connected pieces that a user notices, finished end to end, over many small ones. Follow the critical path; when blocked, say why and take the next useful piece. Keep time for the full checks.
- **Quality.** Deep work, refactoring and automated tests are wanted for their own sake; no gate is weakened to make a round larger. Run the whole rehearsal before a handoff; nothing is checked on GitHub, and nothing may be started there (`.uai/taboo.uai`).
- **Website with every round.** Visible, useful improvements and a correct manual, not just a new version number: devices, maturity, setup, recovery, safety, contributor pages. Look at the pages as served. The page for a device model comes from the shared catalog, never from a copy.
- **Plain and easy.** Anyone can set up and reach someone without knowing mesh networks (2026-12-19); more colour and distinctive elements (2026-12-20); two-step touch on every screen (2026-12-22); lit keys (2026-12-23). All directions with their words: [decisions](.uai/decisions.uai#current-owner-approved-build-direction).
- **All device versions (2026-12-18).** Publish every known one, marked Verified (with exactly what was tested) or Unverified, and ask users for reports on GitHub.
- **Flagship first.** All hardware of the Pager LR1121 across several mesh networks is the goal; never reduce it because another board has less. [Capabilities](docs/long-term-memory/decisions/flagship-capabilities.md#capability-inventory).
- **Brand.** Owner-supplied hero and mark, with a transparent background everywhere; no large artwork in the firmware.
- **Method.** Question inherited assumptions, compare different approaches, remove repeated manual work. [Invention and recursive engineering](docs/long-term-memory/research/invention-and-recursive-engineering.md#operating-practice).

## Public project

The repository https://github.com/MichaelKappel/Meshable.org is public on purpose, with this root as its root: reviewed `.uai/` records, reports and research included. Do not treat memory as private because it is memory. Keep out: credentials, account-specific hosting details, the withheld creative-method manuscript, third-party material without redistribution rights, runtime state, build output and raw logs. Three surfaces, three decisions: what the repository publishes, what the website serves (it denies `.uai/` and private folders), and who receives a ZIP. [Disclosure policy](.uai/memory-maintenance.uai), [licensing](LICENSING.md), [import guide](GITHUB-IMPORT.md).

## Website and hosting

The website is `backend/`, loaded through the root entry point. Host-managed `.htaccess` lines and `meshable-private/` on the host are never overwritten. All Meshable storage on the host stays inside the project root (2026-12-11); hosting use and provider notices are the owner's business (2026-12-12). Administration uses the private-file access, with [one owner session](docs/long-term-memory/reports/private-owner-session-proof.md#implemented-contract) and separate read-only [diagnostics](docs/long-term-memory/reports/site-local-diagnostics-proof.md#implemented-contract). `backend/DEPLOYMENT-ID.txt` is written only here, never on the live host; after a deployment `/deployment` must show the same fingerprint. The offline field guide, the guided practice, the manual examples and the screenshots are generated from the real pages and programs and checked against them.

## Memory and research

- Current facts live once, in the record that owns them; what a round did goes to the [version record](docs/long-term-memory/implementation-history/version-record.md#rounds-since-v211). [Rules](.uai/memory-maintenance.uai#keeping-memory-and-handoff-in-step). Obsolete instructions are removed, not archived.
- Loops is enabled: `.uai/next-recursive-prompt.uai`, its copy `HANDOFF-PROMPT.md` and the end of every final reply carry the same next prompt.
- Research originals are kept byte for byte; findings are claims until checked against primary sources. Read the owning record and the original section before changing a subsystem: [routing](docs/long-term-memory/research/distributed-research-map.md#coverage-registry), [section ledger](docs/long-term-memory/research/section-coverage-ledger.md#coverage-and-review-boundaries), [owner continuity protocol](docs/long-term-memory/research/owner-continuity-protocol.md#1-mandatory-startup-and-authority), [batch 1c44](docs/long-term-memory/research/batch-1c44-reports-intake.md#finding-dispositions).
