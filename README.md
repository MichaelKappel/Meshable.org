# Meshable OS — v0.1.244 development handoff (unpublished local checkpoint)

v244 fixes messages that could go missing, found by a new kind of test that plants small bugs in the firmware and checks that a test notices. On Meshtastic, a message waiting in line could be reported as sent without going out, when another message gave up or was answered at that moment. On MeshCore, a channel message longer than about 150 characters lost its end, and a private one over 160 was never sent and stayed on "retrying"; writing now stops at the length the network carries and says so. The hourly transmit limit that applies in Europe was not enforced on MeshCore. The website installer now restarts the device after installing: the USB tool it used never did, so the device stayed in its loader with a dark screen until RST was pressed. That tool is now served by the site itself, and the whole install is tested in a real browser against a simulated ESP32-S3.

v243 is about trust in what the device tells you. Bluetooth had never been run by a test; it now is, and nine faults are fixed. The important ones: a message could be shown as Delivered when it was not sent, someone could become a contact without a code being compared, and strangers could block Bluetooth by connecting and doing nothing. An SD card identity now survives a momentary read error instead of falling back to an older copy, and is tested against power loss at every byte. Every Pager screen is exercised by random input. Test coverage is 95.2% of lines. The 93.1% given for v242 left out the Bluetooth file; the true figure was about 90%.

v242 fixes two faults in the Pager's NFC reader, found by testing it against a simulated reader chip and tag. A tag claiming to hold more than the reader's buffer could make it write a few bytes past that buffer. A read-only tag was written anyway and reported as a failed write; it now says the tag is locked. The crypto worker and the charger status decoding now have tests too. Host test coverage is 93.1% of lines.

v241 is a testing round; the firmware behaves as before. A new coverage tool showed which code the host tests never ran. The biggest gaps were the LoRa radio drivers, which now run against simulated SX1262 and LR1121 chips that answer as the datasheets describe. The tests check every byte the drivers write and every way a chip can fail, including a stuck BUSY line and a failed transfer at each step. Every decoder of bytes from the air, an NFC tag, a link or storage is now fuzzed with damaged real messages under the address and undefined-behaviour sanitizers. A random-input test drives the whole app on three devices at once, including reboots from storage. Host test coverage went from 87.8% to 91.6% of lines.

v240 continues the code-quality work with no change to any screen. The Pager's screen drawing was one 1,200-line function; it is now one short function per screen and per review overlay (checked by comparing ten million randomly driven frames with the previous version). The contacts app's drawing helpers moved to their own file (every gallery screen is unchanged to the byte).

v239 continues the code-quality work. On the Pager a keyboard hiccup (a slow read, or turning the wheel while keys are being read) no longer stops the device. The keyboard re-synchronises, drops the keys pressed at that moment rather than repeating them, and carries on. More than five in a minute still stop it, as a sign of hardware trouble. The version number now lives in one place with a tool that updates its few copies, and every test reports the file and line of each failure.

v238 is a code-quality round with no change to what the devices do. All C++ is now laid out by one style (with a check that only layout and comments changed in each file), and the build script declares tests with one helper (proven to produce the same build). The identity record names and sizes are in one place, and three copies of the same packet-memory code are now one. A format check runs with the project checks.

v237 makes touch two-step everywhere on the T-Deck Plus: the first tap on a row only highlights it, and a second tap on the highlighted row chooses it. A tap on another row moves the highlight there. The bottom row says "Tap again to choose". This follows the owner's first field test, where a tap meant for USA/Canada chose EU.

v236 makes an SD card a complete identity. Each card carries its own name, contacts, keys, Meshtastic and MeshCore settings and channels. Swap cards to switch from one identity to another; with no card the device uses its own (base) identity. The screens are the same with or without a card. A blank card starts a new identity with the usual first-run setup. A card whose identity cannot be read is left untouched and the base identity is used. Keys on a card are not encrypted (owner's choice) so a card works in any Meshable device, and anyone holding the card can read them. Inserting a card no longer takes over the screen with the old SD notebook.

v235 fixes the Pager stopping at boot (`Pager stopped: keyboard or encoder`, reported on v0.1.234). The key and signature arithmetic for Meshtastic and MeshCore took 0.2-0.6 s per operation on the device's main loop, which the Pager's input checks treat as a fault after 100 ms. It now runs on the second core. The installer also names the device it is building ("Compiling T-Deck Plus firmware (1 of 2)"; each device is compiled twice to check both copies match), and once one device's firmware is ready it starts the other's, so switching devices does not start from zero.

v234 MeshCore channels (experimental, untested on air). My network and tags → **MeshCore channels**: type a name to join a hashtag channel such as #test (the key comes from the name, as in the MeshCore app; anyone who knows the name can read it), up to four beside Public; joined channels appear in your list under Public, and choosing one on that screen leaves it. Delivery confirmations sent twice by MeshCore companions (multipart ACKs) are understood, and a MeshCore contact shows how messages reach them (in range, or how many repeater hops).

v233 People nearby and Announce me now (experimental, untested on air). My network and tags has **People nearby**: everyone the running network has heard (MeshCore adverts or Meshtastic node info), newest first, with a check by people already in your contacts; choosing someone opens a contact you can message straight away. Its first row, **Announce me now**, sends your advert or node info at once (at most once a minute) so phones and other devices list you without waiting.

v232 MeshCore messaging (experimental, untested on air). The LoRa radio on the Pager (LR1121 or SX1262) and the T-Deck Plus can run MeshCore instead of Meshtastic, one network at a time: in My radio settings choose MeshCore USA/Canada (Recommended), and "LoRa uses" switches to it. The device acts as a built-in MeshCore companion: it announces itself, people it hears become contacts, private messages are acknowledged and learn their route, and Everyone becomes the Public channel. It never repeats other people's packets. Ed25519 is checked byte for byte against MeshCore's own library. Design record: [MeshCore](docs/long-term-memory/architecture/meshcore.md#files).

v219 updates keep your contacts: the web installer's Keep contacts and settings option (on by default) skips the full erase when the device already has the same partition layout. The Pager's Device tools Home uses the new legible look, and the Getting started page shows real screenshots drawn by the firmware's renderer.

v218 easier to operate (experimental, not yet seen on a physical display): colour by section, status chips, keycaps, avatars, unread badges, chat bubbles and icons; a clearer 8x16 font on the T-Deck; the Pager opens straight into Meshable (old Home is Device tools); LoRa now starts right after setup and the setup name is kept. Design record: [visual language](docs/long-term-memory/architecture/visual-language.md#elements); screens render to PNG with `meshable_ui_gallery`.

v217 Pager SX1262 Meshtastic LoRa (experimental, untested on hardware): the Pager build checks which radio chip it has at the first LoRa start and drives the LR1121 or the SX1262; the boot log names the chip. Radios without 2.4 GHz do not offer that region.

v216 T-Deck Plus Meshtastic LoRa (experimental, untested on hardware): the SX1262 driver joins the same Meshtastic channel as the Pager after the two-question setup; a unit without the LoRa module shows LORA ERROR. Two device-variant research reports are preserved and reviewed in [variant reports](docs/long-term-memory/research/variant-reports-intake.md#claim-dispositions).

v215 simple setup, Meshtastic LoRa and NFC join tags (experimental, untested on hardware). On the Pager, B opens a two-question setup (name, where you are) and joins the public Meshtastic channel over the LR1121: acknowledged direct messages, a channel chat, node info, duty-cycle limits, never rebroadcasting. One https://meshable.org/join# link on an NFC tag joins a network and adds its creator as a contact: phones open it as a page with a Meshtastic app link, the Pager reads it with its ST25R3916 reader. Tags are made on the Pager or at /join (Chrome on Android), and the maker chooses whether a private key goes on the tag. Each contact has Send by: Auto, Bluetooth, Meshtastic or All. The T-Deck Plus has no NFC reader. See [design and limits](docs/long-term-memory/architecture/meshtastic-lora-and-join.md#implemented-contract).

v213 Bluetooth contacts round. Pair a Pager and a T-Deck Plus side by side: open Bluetooth contacts (Pager: B on Home; T-Deck Plus: the home screen), choose Pair on both, compare the six-digit code and each device saves the other as a contact. Contacts carry each device's Meshtastic and MeshCore settings; a mismatch never blocks the contact, it is shown with "Switch to their settings?" and a legality notice, and the next message from the contact clears it once the settings match. Messages travel over encrypted Bluetooth LE between paired devices, with delivery status and retries; history is RAM-only. LoRa still never transmits. Host simulations, sanitizers and ESP-IDF target builds pass; physical Bluetooth behavior is untested. See [Bluetooth contacts](docs/long-term-memory/architecture/bluetooth-contacts.md#implemented-contract) and the [/bluetooth guide](backend/app/templates/bluetooth.html).

v211 code-quality and power round. The Pager now charges from USB under a bounded, verified BQ25896 policy (640 mA, 4.208 V, safety timer kept, re-applied after a charger reset) and shows USB and charge state in the top and status rows. The BQ27220 gauge is set once to the real 1500 mAh cell, so the percentage tracks the battery; if that setup fails the UI shows a `~` voltage estimate. Battery telemetry problems are shown, no longer fatal, and a wheel-sampling stall recovers. Earlier builds turned charging off. See [code quality review](docs/long-term-memory/reports/code-quality-review.md). Host and ESP-IDF 5.5.6 target compile verified; not yet verified on a physical Pager.

v210 verifies both copies at profile creation, checks the mounted card identity, drains stale input on card transitions, distinguishes ambiguous mounts and asks before replacing notes. Physical reader, power-loss and shared bus timing tests are pending. See docs/portable-profiles-review.md.

v209 adds the Portable Profiles homepage announcement and shared /portable-profiles guide. New notebooks use MSHNOTE2 with a card profile identifier. Keep MSHNOTE1 readable and writable. Preserve removal gating and never claim full account transfer or physical verification.

v208 introduces experimental portable microSD profiles. One card carries one offline display name, note, draft and view between Pager and T-Deck Plus. Local RAM resumes on removal. Test both real boards and hot swaps before claiming hardware support.

v207 makes the shared installer use the viewport width and available height. Keep instructions readable on wide monitors and give remaining space to the live log. No change to flash behavior. Physical Pager power diagnosis remains open.

v206 shared installer polish. The console tracks actual build stages until USB work starts. Preserve local timestamps, the live elapsed clock and target-specific transitions. The Pager power issue remains open.

v205 shared live flash console. One installer across targets. Preserve real write progress, verification, separate reset and startup evidence, USB monitoring without installing, and explicit consent before erasure. Physical testing pending. Pager USB startup issue unresolved.

v204 owner requirement. Use one shared device selector and reusable layouts across variants on /getting-started and /install. Add families and variant overrides to the catalog. Never duplicate a page per model or infer firmware compatibility from a family. Pager USB-only startup and one-second display failure reported, cause unresolved.

v203 adds /getting-started with #pager and #deck guides. Test one wheel step from a blank Pager screen and a key or center click after 60 seconds on Deck. Check for unchanged selection or draft. Physical wake checks remain pending. Preserve automatic site builds and single root ZIP delivery.

v202 hardware update. Mike reported successful live USB installation, boot and a visible battery percentage on the LILYGO T-LoRa Pager LR1121. The installed version was not independently read back. Percentage flicker during sampling is addressed with a display-only previous sample bounded by the original freshness deadline. Verify on hardware. The new /install?device=deck route uses a separate build-deck-v202 slot, octal PSRAM, distinct runtime marker, manifest and consent for the LILYGO T-Deck Plus 915 MHz u-blox model. The first trial supports a local RAM note, keyboard and trackball click. No RF, GNSS, touch, SD or persistent notes. Keep both profiles separate. T-Deck Plus target build and physical testing are pending. See https://wiki.lilygo.cc/products/t-deck-series/t-deck-plus/ for pin mapping and recovery.

v202 installer update. Read-only polling shows the current recorded build stage. The waiting installer transitions to fresh consent on availability. It checks the version, target and three image locations before loading the USB tool. Retry only reloads the installer. No hardware or hosting deployment is implied.

v202 experimental offline Pager trial. The actual stock LR1121 app_main logs the experimental runtime identifier. Only a successful matching same-host build with validated repeat receipts, bundle and image can populate the installer. The diagnostic remains excluded. The first hardware trial covers screen, keyboard, encoder and local UI only. Radio, audio and persistence are unavailable. Physical startup, PMIC reset behavior, recovery and Windows USB are unverified. The profile identifies the application and confers no hardware qualification. Deploy one root ZIP preserving host overlays and private data, restart the existing app, then visit /install. The missing version builds automatically. No manual promotion.

**Owner workflow:** [Established root deployment and firmware path](.uai/operations.uai#established-root-deployment-and-firmware-path). Deploy one root ZIP to the existing Spaceship site. The present package contains source and fixes; actual on-device runtime and flashable firmware still require engineering and target compilation. Do not repeat completed SDK setup or use GitHub Actions for the device build.

This predeployment checkpoint is supplied as a single complete root ZIP. It integrates the local installer risk review and the [public discovery and answer interface](backend/DEPLOY.md#public-discovery-and-answers). The owner’s v192 diagnostic reached private candidate review. Preserve it separately. The new website version does not authorize USB access or a firmware release.

Flash First: owner-recorded v186 repeat compilation and v188 inspection/candidate preparation completed. v189 adds exact historical receipt continuity and a read-only ELF/candidate review. Original firmware identity is preserved. No reinstall, rebuild, flash, runtime crypto or release approval. See [candidate linkage review](docs/long-term-memory/reports/v189-candidate-linkage-review.md#implemented-contract).

Owner-directed [administration setup and HTTPS navigation](docs/long-term-memory/reports/admin-access-https-proof.md#implemented-contract): use the setup page to create an offline owner credential verifier if not configured.

Owner-directed same-site firmware build initiative: use the current read-only candidate review procedure above. The owner already verified SDK installation and reported repeat compilation; do not repeat setup or storage diagnostics. The public installer remains locked.

Current production milestone: [Source-only application generation](docs/long-term-memory/reports/source-generation-execution-proof.md#implemented-contract). Both supported Passenger entries compile one captured application source generation, including lazy imports; stale bytecode caches cannot replace these modules. Readiness and delegated diagnostics require the snapshot and current complete-project identity to match. Exact served-behavior verification remains necessary; actual Passenger, native and physical acceptance remain open.

Retained milestone: [Persistent host checkpoint and recovery triage](docs/long-term-memory/reports/persistent-checkpoint-proof.md#implemented-contract). A Linux host-only PosixCheckpoint fixture implements the existing external CheckpointOwner contract using a separate private directory, an exclusive advisory lifetime lock, canonical 124-byte vault-bound record, exact compare-and-advance, exclusive pending file, file fsync, atomic same-directory replacement and directory fsync followed by checked readback. Explicit empty provisioning is separate from journal open; missing or damaged existing evidence cannot authorize a journal write. Observed directory identity loss retires the owner; pending evidence blocks fresh access. Existing VFS worker saves and fresh executable process recovery now exercise real filesystem persistence, cross-process lock exclusion and old-media denial. Independent read-only Python fingerprint triage and actual C++ byte oracle match canonical record bytes and reject stale media without keys, repair or authority. This is a cooperative host test fixture; rolling back both directories or compromising the host defeats the model, separate physical failure domains and power-loss behavior are unverified, no production key custody, hardware or native activation.

Retained milestone: [Native sealed workspace provider candidate](docs/long-term-memory/reports/native-sealed-provider-proof.md#implemented-contract). Shared authenticated journal and OpenSSL/Mbed TLS API boundary; explicit entropy, permanent serialized retirement and known public vector integrated into compile-only native source; native provider is API-double tested, not actual Mbed TLS, target compilation or production identity. Exact authenticated pair, worker save/readback and ciphertext copy/restore retained; no migration or rollback protection.

Retained milestone: [Queued public fixture correlation](docs/long-term-memory/reports/queued-public-fixture-proof.md#implemented-contract). Linux host practice now binds an explicitly armed queued Meshtastic public-fixture destination to the exact local ID, network, authorization epoch and session. The existing public test-key encoder, reserved outgoing wire ID, shared scheduler and checked local sink perform actual local frame admission; only accepted sink output establishes a five-second simulated response window. Replay-checked routing ingress matches the exact request; positive/negative response and expiry retain separate public-fixture provenance in the Outbox without modifying submission disposition. Wrong, damaged, duplicate or stale frames cannot publish results. Grant loss, sink uncertainty, storage retirement and clock faults close the expectation without automatic retry or fallback. Mounted public fixture reservations retain non-reuse across restart. No actual RF, production key trust, authenticated delivery, native protocol adapter or target proof.

Retained milestone: [Adapter report correlation](docs/long-term-memory/reports/adapter-report-correlation-proof.md#implemented-contract). Bounded terminal observations now correlate opt-in adapter reports to exact local ID, network, adapter key, lifecycle and authorization epoch. Response, negative response and timeout are separate from original submission; duplicate, stale, malformed and evicted reports cannot overwrite results or trigger replay. Pending reports retire when session/grant authority ends. Screen-off service, independent RX/alerts, local result UI, simulator practice and native compile-only synthetic graph exercise the contract. Actual wire/peer/timer mapping, authenticated delivery, target compilation and physical ownership remain absent.

Retained milestone: [Compile-candidate envelope](docs/long-term-memory/reports/candidate-envelope-proof.md#implemented-contract). Native build inspection, receipt/staging and private raw/ZIP intake now share a bounded unsigned ESP32-S3 envelope parser checking segment extents, zero padding, XOR checksum, optional appended SHA-256 and exact EOF. Browser preflight checks the same image structure and partition layout; it does not recompute partition MD5, which the private server checks when present. Synthetic rehashed malformed files are rejected. No actual SDK, executable-code, secure-boot, physical or release proof.

Retained milestone: [Idle storage custody](docs/long-term-memory/reports/idle-storage-custody-proof.md#implemented-contract). Native dispatch now binds and checks continuous storage custody on idle service even before a request; unknown or changed custody retires the session without coordinator media I/O. Once bound, SessionAccess and native FAT direct clients also check the same epoch around fresh identity, claim, journal and sector operations, and reject unsafe teardown. Outstanding tasks retain exclusive owner access until exact return; no polling of mutable media state during execution. Preserve RAM and existing fresh checks, no automatic remount, rebind, rollback or physical recovery. A legacy public fixture mount lacking a positive epoch keeps its fresh-check path but cannot qualify for native executor publication. Actual external custody owner remains absent.

> **Public project — developers and hardware testers wanted.** Join [the community invitation](https://github.com/MichaelKappel/Meshable.org/issues/1). The public website includes a versioned user manual, feature status and safety guidance. Firmware remains pre-alpha.

Meshable (formerly DualMesh OS) is the umbrella brand; Meshable OS is the multi-platform communications firmware, Meshable Core the portable messaging engine, and Meshable Flash the web installer. Meshable Flash is official-release-first; portal 0.1.238 verifies the locked release API with retry and explicit failure states, and supports private application-only build retention. The full Pager reports and delivery gates are retained; The earlier radio lifecycle release-failure contract remains; the host-only charger prototype remains unchanged. Local file verification and complete three-part compile-only preflight are separate advanced tools; private-file owner sessions and optional legacy authentication protect candidate packages without publication or flashing. Diagnostic source is 0.1.238; host-tested board/application integration. Internal C++ names and UAIX record IDs remain stable.

**Independent communications. Multiple platforms. One operating system.**

Native runtime milestone: explicit terminal LR1121 probe retirement, checked idle observation revocation, known-accepted descriptor draining and bounded service handoff into the presentation loop are SDK-double tested. Synthetic messaging/alerts continue on peripheral faults; no physical RF or target build proof.

Meshable OS is a standalone, offline-first LoRa mesh communications operating system for an expanding ecosystem of handhelds, wearables, portable communicators and embedded devices. Native MeshCore and Meshtastic are primary development objectives. The LILYGO T-LoRa Pager LR1121 (ESP32-S3) is the initial flagship development platform, not the exclusive hardware target. New platforms must extend reach without reducing flagship features. Primary deployment target: https://meshable.org (registration reported by operator; operator reported using the new installer; live version and TLS not independently verified). Legacy site https://mesh.builttoresist.com was reported working earlier. Spaceship hosting and MySQL when persistent storage is needed remain the plan. The repository is intentionally public; development source is not firmware release authorization.

This is the canonical repository root README. Read [CONTRIBUTING.md](CONTRIBUTING.md) and [SECURITY.md](SECURITY.md) for public onboarding. Source-preview check-in does not authorize flashing or deployment.


Current website improvement: the known public page routes accept both canonical and single trailing-slash forms, including the manual and tool pages; deployment verification checks exact alias content and a narrowly allowed directory-slash redirect. Hosting-layer file access remains a separate verification gate. See [deployment guide](backend/DEPLOY.md#unified-root-route-and-access-checks).

## What's working
- Canonical workspace and history-only archive validation before materialization; invalid records preserve decoded scratch, archive search avoids full workspace clones, and Linux seal verification uses bounded owner-held scratch. [Resource and fault evidence](docs/long-term-memory/reports/bounded-record-validation-proof.md#implemented-contract). Host only; no target memory or physical storage proof.
- Checked delayed storage completion and terminal media retirement: joined executor, fresh same-media identity and checked release before acknowledgement; loss revokes or drains outstanding tickets, blocks subsequent storage access and retains RAM and messaging. [Storage recovery evidence](docs/long-term-memory/reports/media-completion-retirement-proof.md#implemented-contract). No physical eject or rollback claim.
- Bounded offline archive page search streams validated segments and retains at most eight rows; no partial publication on late corruption. Loaded history preserves its exact selection across unrelated draft edits, restores the previous scope selection only when current, and visibly warns at capacity. [Host storage evidence](docs/long-term-memory/reports/bounded-history-page-proof.md#implemented-contract).
- Bounded offline wire-envelope inspection for MeshCore v1 and Meshtastic 16-byte headers. Explicit network, opaque payload, exact byte preservation, no authentication or native messaging yet. `meshable_frame_inspector mc|mt HEX` is a host fixture diagnostic, not a radio interface. Existing synthetic regional ledger can account for structurally checked frame lengths across user/ACK/relay/timer intent labels. See [wire-envelope proof](docs/long-term-memory/reports/wire-envelope-proof.md#implemented-contract).
- Explicit synthetic `mt-data` and `mt-routing` inspector modes for the bounded Meshtastic plaintext Data subset; no authentication, delivery, messaging or TX authority. [Plaintext proof](docs/long-term-memory/reports/mt-plaintext-data-proof.md#implemented-contract). Optional local `python tools/check_plaintext_oracle.py /path/to/meshable_frame_inspector` uses preinstalled protobuf; no runtime dependency.
- Linux simulator `pki-fixture HEX` uses public deterministic legacy PKI vectors only; installed OpenSSL 3 development headers and Crypto library are required for Linux host builds. No target linkage, real credentials or radio. Run `python tools/check_pki_fixture_oracle.py` with local cryptography to check fixture generation. [PKI fixture proof](docs/long-term-memory/reports/mt-pki-fixture-ingress-proof.md#implemented-contract).
- Regional admission candidate: volatile authorization epoch at messaging submit boundary, default-denied physical interface, synthetic-only profile/rule checks and bounded SF7–12 airtime model. No actual RF rules or regional menu. See [regional evidence](docs/long-term-memory/reports/regional-admission-proof.md#implemented-contracts).
- C++17 messaging service, bounded outbound queue, validated inputs, explicit adapter lifecycle and manual network switching, pending-message cancellation and per-network queue counts. The native simulator uses fake adapters only.
- Python WSGI portal with device catalog, release API, portal version endpoint `/api/v1/status` and health endpoints. HTML/CSS and vanilla JavaScript with no third-party runtime dependencies. Dedicated device-first installer, recovery and release pages; no published versions, passive capability checks, same-origin catalog lookup with retry and a preparation checklist without USB access. The optional `/tools/file-check` page calculates local SHA-256; no upload.
- Bounded volatile incoming-message FIFO for already-decoded messages; stable local IDs, cross-network rotary browsing, ASCII and unread-only filtering, explicit local read/unread and reviewed exact-ID removal, and reply-to-draft. No sender authentication or native RF support.
- Compile-only ESP32-S3 diagnostic sketch that exercises messaging, application controller and intentionally unattached SDK-facing power ports using fake protocol adapters, tested with a host Arduino stub; actual ESP32 compilation and physical testing pending. See the [board guide](firmware/boards/lilygo/tlora-pager-lr1121/README.md).
- Native C++ contract checks and standard-library Python tests.

## Run locally
Requires CMake 3.20+, a C++17 compiler and Python 3.10+.

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
./build/dualmesh_simulator
```

On Windows with multi-config generators, add `--config Release` to build, `-C Release` to ctest, and run `build/Release/dualmesh_simulator.exe`.

```sh
cd backend
python -m unittest discover -s tests -v
python run.py
```

Open http://127.0.0.1:8000/install. Optional local checks: from the repository root run `node backend/tests/check_installer.js`, `node backend/tests/check_file.js` and `python tools/check_browser.py` (Playwright/Chromium, if installed and permitted). The local server is not for public deployment.

## Compile-only diagnostic
On a development machine with Arduino CLI and Espressif core 3.3.0 installed, run `python tools/compile_probe.py --receipt ../dualmesh-compile-receipt.json`. The wrapper stages the canonical core and board application/power/bus/display/audio/input sources into a temporary Arduino library, requires a nonempty app binary within the 3 MiB candidate partition and discards it by default; the optional receipt records source and app hashes, not release approval. No upload; see the board guide. Verify a returned receipt against this checkout with `python tools/verify_compile_receipt.py ../dualmesh-compile-receipt.json`. An optional `--application` argument compares a separately retained local app file. A consistent receipt is not independently authenticated compiler evidence or approval. Run `python -m unittest discover -s tools -p "test_*.py"` to test the wrapper without Arduino CLI.

To retain the application-only diagnostic privately, use `python tools/compile_probe.py --receipt ../meshable-receipt.json --application ../meshable-diagnostic.bin`, then `python tools/verify_compile_receipt.py ../meshable-receipt.json --application ../meshable-diagnostic.bin`. Outputs must be distinct new paths outside the source tree. No flash layout or release approval is implied; do not upload or flash this file.

## Source layout
- `firmware/core/`: portable message queue and protocol interface.
- `firmware/protocols/`: future real protocol adapters.
- `firmware/boards/`: first physical target and bring-up requirements.
- `simulator/`: native simulation only.
- `backend/`: read-only portal, WSGI entry point and tests.
- `docs/`: scope, architecture and next steps.

## Boundaries and limitations
No genuine embedded compilation or physical test yet. Host protocol codecs and public fixture crypto are implemented, but no actual radio driver, native protocol engine, physical RF receive path, production encryption, physical pager GUI, flashable binary or USB flasher. A simulated submission is not an RF transmission or delivery acknowledgement. The live outgoing queue and inbox are volatile; separate explicitly saved preferences, opt-in archive, contacts and draft records persist in the desktop SD surrogate. No automatic replay or real RF receive adapter; public fixture verification and bounded duplicate suppression are host-only, not production authentication. Manual switching only; no hybrid or bridge. The first physical target is in development, not supported for installation. Operator reports using the Meshable installer at the new domain after a Passenger startup error; the live version and hosting configuration are not independently verified. No deployment was performed by this agent. No MySQL connection has been tested. Optional authenticated private candidate intake exists; no public release writes or flashing endpoints. The portal cannot flash a device. The owner has selected GPLv3 as the intended license for project-owned software. Rights, dependencies and third-party research redistribution remain subject to review before public release; see [Licensing](LICENSING.md).

See `docs/architecture.md` and `backend/DEPLOY.md`.

## AI handoff and distribution
Read [AGENTS.md](AGENTS.md) and the [human memory guide](.uai/readme.human). See the [distribution plan](docs/long-term-memory/decisions/distribution.md) and [engineering practices](docs/long-term-memory/architecture/engineering.md). For v193 extract the verified full root ZIP once into a clean project directory. Keep generated runtime files, local credentials and host-specific configuration out of the ZIP and repository. Run `python tools/verify_handoff.py` and `python tools/package.py --output /tmp/meshable-packages` from the repository root.

## Hardware research and next delivery gates
See [full report index](docs/long-term-memory/index.md), [evidence review](docs/long-term-memory/research/pager-evidence-review.md#hardware-safety), and [hardware roadmap](docs/long-term-memory/architecture/pager-roadmap.md#stage-gates). The stock Pager firmware programs and verifies a bounded charge policy before any other peripheral and keeps it under periodic verification; see [battery and charging](backend/app/templates/doc-controls.html) and [code quality review](docs/long-term-memory/reports/code-quality-review.md). Physical charging behavior and recovery still need hardware confirmation. Portal 0.1.238 retains private candidate review and adds public user manual, feature status, contributor and draft legal pages; no deployment performed.

## Charger prototype
See [host contract](docs/long-term-memory/architecture/charger-bootstrap.md#implemented-host-contract) and [remaining safety gate](docs/long-term-memory/architecture/charger-bootstrap.md#remaining-physical-safety-gate). The candidate register-write routine is not invoked by the diagnostic. The read-only observation code is included, with transport unattached. No physical boot or flash.

## Radio lifecycle reliability
See [contract and failure paths](docs/long-term-memory/architecture/radio-lifecycle.md#contract-and-failure-paths). A failed stop or partial startup blocks further activation and submissions until explicit confirmed shutdown; queued messages are retained. TX busy now retains the exact queued head; uncertain admission removes that ID without retry and requests checked stop. Network menu includes a queue-only outbox with reviewed exact-ID cancellation; last-attempt diagnostics do not imply delivery. See [TX evidence](docs/long-term-memory/reports/tx-backpressure-outbox-proof.md#implemented-contracts). This does not establish actual radio safety or hardware interoperability.

## Flagship product principle

The owner-directed [Totem](.uai/totem.uai) makes complete Pager hardware enablement the product destination. See the [capability inventory and network acceptance strategy](docs/long-term-memory/decisions/flagship-capabilities.md#capability-inventory). Portal now 0.1.238; diagnostic 0.1.238.

## Fuel gauge

Read-only BQ27220 snapshot prototype, host-tested, not connected to hardware. See [contract](docs/long-term-memory/architecture/fuel-gauge.md#implemented-host-contract).

## Power monitor

Read-only board-local service combines staged charger inspection and gauge data, with at most one read per runtime tick after logical messaging and audio. Incomplete, stale and clock-fault samples are hidden; observed capture timeout is not a measured physical deadline. [Host contract](docs/long-term-memory/architecture/power-monitor.md#implemented-host-contract); host application integration via Shell; actual hardware and graphical renderer remain unverified.

## Flagship application integration

Read the [integration specification](docs/long-term-memory/architecture/pager-integration.md#implemented-host-contract) and [validation report](docs/long-term-memory/reports/pager-integration-proof.md#validation). The Pager shell and logical input controller implement network-bound drafts, review/confirm, inbox, network selection and power views. The real SDK-facing Wire read adapter is intentionally unattached in the compile-only diagnostic. No device I/O.

Run the actual application in a native terminal (synthetic data only): `./build/meshable_pager_simulator` (Windows: `build/Release/meshable_pager_simulator.exe` for multi-config generators). Type `help` for commands. For a basic scenario, enter `networks`, `mc`, `compose mt`, `to peer`, `text Hello`, `review`, `confirm`, `networks`, `mt`, `pump`, `power`, `quit`. Submission is not delivery.

Complete local verification: `python tools/check_project.py`. On a development host with the pinned SDK, `python tools/check_project.py --embedded --evidence-dir /path/to/existing/private-directory` requires a real compile and verifies the retained private receipt/application. Optional `--browser` requires a real browser smoke test. All retained evidence paths must be new and outside source. No flash or deploy.

## Screen-off messaging and Energy Saver

The owner-directed [Totem](.uai/totem.uai) makes screen-off messaging and sounds, conspicuous Saver and easy reversal core requirements. [Host energy/runtime contract](docs/long-term-memory/architecture/energy-saver.md#implemented-host-contract). Native commands: `saver`, `screen-off`, `wake`, `tick`, `frame`; `receive mt peer hello` injects synthetic decoded input while display off; `tick` pumps and services tone requests. No physical audio/display or measured power savings; no physical boot. [Physical acceptance](docs/long-term-memory/architecture/energy-saver.md#physical-integration-and-acceptance).

## Integrated display, PCM and adapter service

[Current I/O contract](docs/long-term-memory/architecture/pager-io-integration.md#implemented-host-contract). Native RGB565 raster, bounded PCM alert generator, explicit input-event decoder and active adapter service path run against synthetic ports. The raster test can export a 480x222 PPM: `./build/test_pager_io /tmp/meshable-frame.ppm` (use a new private path outside source). Values are synthetic. No panel/codec/keyboard wiring is initialized. Do not flash the diagnostic.

### SD-first device preferences (host)

Use `./build/meshable_pager_simulator --state-dir /path/to/existing/private-directory` to simulate persistent SD state with local files. Commands: `settings`, `next`, `select`, `save`, `reload`, `frame`. On Linux the simulator uses the shared mounted-session VFS and holds a cooperative exclusive directory lock until exit; backup refuses a live owner. Detected directory loss or unsafe slot entries inhibit both stores and retain live RAM. Non-Linux retains the prior stream surrogate and requires stopped writers. Settings restore at startup, but network starts offline. No actual card or hardware. See [SD-first state](docs/long-term-memory/architecture/sd-first-state.md#product-directive). Do not flash the diagnostic.

## SD workspace and initialization (host)

The same private `--state-dir` supports opt-in `archive-on`, `contact mt peer Label`, `history`, `contacts`, `draft-save`, `draft-open`, `workspace-save`, and `workspace-status`. Explicit save persists the archive and draft; restart remains offline and does not replay any messages. Use synthetic content only; records are plaintext. Back up recognized state files while writers are stopped with `python tools/backup_state.py backup SOURCE EMPTY_BACKUP`, verify with `verify BACKUP`, restore with `restore BACKUP EMPTY_RESTORE`. No overwrite or automatic repair. [Workspace contract](docs/long-term-memory/architecture/sd-workspace.md#implemented-host-contract).

Standalone contact UI (synthetic only): `contacts-view`, wheel via `next`, `select` an Add entry, `select` toggles network, `next` changes field, `type p` enters one character, `confirm` commits RAM. Type a label, address or network to filter contacts; the bounded list invalidates stale selection after contact changes or reloads but not incoming history. Existing contacts: `confirm` opens Cancel-first contact actions (retained conversation or rename); `select` composes a draft. From contact history, `confirm` opens a blank draft even with no records, and Back returns to the contact. No queue replay or automatic save. Back cancels edits. `workspace-save` is a separate explicit SD-surrogate save; contact edits alone never persist or transmit. [Contact proof](docs/long-term-memory/reports/contact-editor-proof.md#implemented-contracts).

Owner requires a user-facing offer to initialize incompatible/unformatted SD cards, not automatic formatting. Try the synthetic workflow `sd-demo unsupported`, `sd-review`, `sd-confirm ERASE SD` while offline; `sd-cancel` cancels. This does not format a card or touch a state directory. Physical SD detection, safe exclusive ownership, FAT32 formatter and LCD controls remain unbound. [Initialization policy](docs/long-term-memory/architecture/sd-workspace.md#owner-directed-sd-initialization).

## Native workspace and SD media lease

Native workspace/history/contacts navigation, reviewed initialization and explicit save requests remain. In 0.1.21 SDK-facing FS slots hold one verified owner lease across each full journal read/save, check identity around slot I/O and publish loaded data only after confirmed release. Preference saves require an observed baseline; explicit recheck of the exact previously accepted pair can regain eligibility without replacing RAM in the current host workflow. No physical mount or format. [Specification](docs/long-term-memory/architecture/workspace-ui-media-lease.md#implemented-host-contract).

## Research-enabled handoff

The engineering and hardware research reports, eight returned independent reports and earlier user research are intentionally public project research; retained originals and reports are indexed below. The separately withheld creative-method manuscript is not part of this public research corpus. [Original inventory](docs/long-term-memory/research/originals-manifest.md#exact-byte-inventory); [integrated specification and backlog](docs/long-term-memory/research/integrated-engineering.md#dependency-ordered-backlog). Detailed verification remains open. The prior research integration round preserved the originals. Current 0.1.238 retains the native ESP-IDF compile-only candidate, source-verified pin map, detached I2C and VFS journal/session contracts with detached queued SPI transport, exFAT/card-layout inspection, offline raw reader, guarded SDSPI attach/CID/release, lease-qualified offline SPI reservation, detached SDK SPI2/SDSPI host lifecycle, read-only XL9555 snapshot and guarded logical prepared platform. Stale leases are rejected. Controller-owned focus metadata prevents untrusted text from selecting pixel rows. Compose/review now shows current RAM byte usage with native wire limits explicitly unknown; see [current UI proof](docs/long-term-memory/reports/composer-byte-budget-proof.md#implemented-contract). The inbox supports bounded cross-network browse, filter, exact decoded sender/network/origin scope and ordinary nonreserved reply-to-draft without activation or enqueue. Confirm opens sender scope in inbox; Back restores prior selection/query. History view supports read-only text filtering of at most 16 loaded RAM archive records; no native disk search or canonical thread identity; separate Linux offline archive shelf supports bounded disk scans. Contact UI adds network-qualified creation and label-only rename; Confirm commits to RAM and explicit workspace save is required. Valid decoded RX rejected by inbox saturation still attempts opt-in RAM archive and notification; visible Miss count, separate results and no overwrite. No actual electrical owner or physical mount. Distributed topic and section coverage (79 curated engineering topics, 91 supplemental focused engineering sections and 55 focused hardware routes) is verified structurally, not comprehensive semantic ingestion. See [native migration](firmware/native-idf/README.md). Portal now includes optional authenticated private firmware candidate intake; original v186 hosted repeat compilation and static review are owner-recorded; no physical operation yet.

[Distributed research map](docs/long-term-memory/research/distributed-research-map.md#coverage-registry) · [Current development proof](docs/long-term-memory/reports/rotary-quadrature-proof.md#validation).

Section-level audit (not complete semantic ingestion): [coverage ledger](docs/long-term-memory/research/section-coverage-ledger.md#coverage-and-review-boundaries). The native candidate now includes read-only direct/single-primary exFAT layout discovery and detached offline SDK sector-read adapter; no mount/format or hardware authorization.

Portal adds optional private signed candidate review and stored bundle revalidation. See [deployment](backend/DEPLOY.md#optional-signed-candidate-review). No production release or USB transport.

Private one-file candidate preparation: [SDK build-host procedure](firmware/native-idf/README.md#one-file-private-admin-handoff). Upload the exact ZIP in `/admin`; it is not approved for flashing.

## SD release recovery

Native SDK-stub recovery now propagates a fault after electrical finish and preserves last attempted lifecycle stage. See [recovery proof](docs/long-term-memory/reports/sd-release-recovery-proof.md#validation). No physical or target validation. Website unchanged.

FAT32 read-only geometry candidate checks are integrated in the existing raw session; no physical mount/format or writable support. [Proof](docs/long-term-memory/reports/fat32-candidate-proof.md#implemented-contracts).

Ten hardware and regional research reports preserved separately from the original eight engineering reports. See [hardware intake](docs/long-term-memory/research/hardware-originals-manifest.md#exact-byte-inventory) and [pin contract](docs/long-term-memory/reports/hardware-intake-pin-contract-proof.md#implemented-contracts). Additional models are not supported targets.


## Community and repository

Official repository: https://github.com/MichaelKappel/Meshable.org. See [contribution guidance](CONTRIBUTING.md), [governance](GOVERNANCE.md), [brand policy](TRADEMARKS.md), [security](SECURITY.md), [compatibility](COMPATIBILITY.md), and [third-party notices](THIRD_PARTY_NOTICES.md). For importing the complete single-root project, see [GitHub import guide](GITHUB-IMPORT.md). The project and both source trees are public by owner direction. Review internal memory, research redistribution rights and sensitive data separately before publication.

## Synthetic regional airtime admission

The detached host-only gate now models frame-length airtime, expiry, conservative sliding-window charges and single-use access observations; no native RF rules, approved regional profiles or physical transmission. The public installer remains locked. [Current proof](docs/long-term-memory/reports/airtime-window-proof.md#implemented-contract).

Current SD journal continuity: both settings/workspace use exact full observed-slot snapshots and final scans with unchanged peer; host-only verification; typed history has a separately versioned schema extension; no physical durability claim. [Current proof](docs/long-term-memory/reports/two-slot-continuity-proof.md#validation).

Current user countdown: one RAM-only 1/5/15/30/60 minute timer, explicit start on next runtime tick, cancel/acknowledge, screen-off/Saver continuity, typed local sound and independent mute. No physical wake, clock or audio proof. [Countdown runtime proof](docs/long-term-memory/reports/countdown-runtime-proof.md#implemented-contract).

## Automated testing

Owner-required tests: run `python tools/check_project.py` then `--profile ubsan`, `--profile asan`, `--profile coverage` (GCC on Linux) and `CXX=clang++ python tools/check_project.py` on a supported Linux host. Private CI workflow files are prepared for pushes and pull requests, with browser and fresh-extraction jobs, and manually dispatched native compile-only gates. Confirm private repository and branch checks before enabling. See [automated verification proof](docs/long-term-memory/reports/automated-verification-proof.md#implemented-contract). No automatic flashing, publishing or release.

Storage parser testing and continuity: failed write acquisition disarms stale journal observations; explicit verified reload needed. All host profiles include the required deterministic mutation suite. Private CI includes bounded Clang ASan/UBSan libFuzzer smoke. [Storage mutation proof](docs/long-term-memory/reports/storage-mutation-proof.md#implemented-contract).

The checked native local clock is wired to the compile-only synthetic probe; local clock loss faults countdown, automatic idle blanking and battery freshness without fabricating time. No actual native compilation or physical timing proof. See [native clock proof](docs/long-term-memory/reports/native-clock-proof.md#implemented-contract).

## Power observation completion guard

The native compile-only runtime uses fresh pre/post-I/O clock observations and rejects late or uncertain power results. No blocking-I/O cancellation or physical timing proof. [Current proof](docs/long-term-memory/reports/power-completion-proof.md#implemented-contract).

Current input slice: [Rotary quadrature proof](docs/long-term-memory/reports/rotary-quadrature-proof.md#implemented-contract). Verified phase decoding is host-tested; GPIO, physical timing and native build remain unverified.


Owner version policy: Every delivered software continuation increments the actual Meshable OS source/diagnostic semantic version (normally the patch component by one), synchronizes CMake, current memory, README, diagnostic banners, compile/package metadata and tests, and emits a ZIP named with that new version. Never reuse a source version with only a new filename suffix. Website and firmware use one identical project version, advanced together on substantive software continuations; memory-only maintenance does not advance the software version. Preserve historical evidence and protected anchors unchanged. Always deliver the complete next recursive prompt as an identical embedded and standalone file and full copyable response, even when blocked. A private version bump is not release authorization.


Bounded text assignment now clears unused field bytes after a successful checked copy; decoded adapter fields are normalized. Not secure erasure. [Proof](docs/long-term-memory/reports/fixed-text-tail-proof.md#implemented-contract).

Current bounded-text metadata guard: [proof](docs/long-term-memory/reports/fixed-text-view-proof.md#implemented-contract).

Current workspace field boundary: [proof](docs/long-term-memory/reports/workspace-field-boundary-proof.md#implemented-contract).

Current workspace encoder semantic parity: [proof](docs/long-term-memory/reports/workspace-encode-parity-proof.md#implemented-contract).

Both SD journals now distinguish unrecognized port states from positively invalid records; see [slot-state uncertainty proof](docs/long-term-memory/reports/slot-state-uncertainty-proof.md#implemented-contract).

### Workspace lifecycle milestone

In the synthetic Pager simulator, `history-view` supports filter, Confirm (exact peer/network/origin scope), Select (new empty reply for ordinary nonreserved RX only), Back (leave scope). In contacts, `dismiss` opens a Cancel-first removal review for the focused exact contact. `history-clear` and `draft-clear` open reviewed local clears; `next` changes focus, `confirm`/`select` applies only a current review, `back` cancels. Existing saved draft replacement requires its own review on `draft-save` or `draft-save-key`. All removal changes RAM only until `workspace-save`; prior slots can retain plaintext, so this is not secure erase. The save request ID and revision protect the single-owner UI boundary, not real physical SD durability. See [workspace lifecycle proof](docs/long-term-memory/reports/workspace-lifecycle-proof.md#implemented-contract).

The logical Control Center and revision-bound network transition reviews are now host-tested. See [network controls milestone](docs/long-term-memory/reports/network-controls-proof.md#implemented-contract). Physical key binding, radio ownership and native interoperability remain unverified.

[Mounted host persistence lifecycle](docs/long-term-memory/reports/mounted-directory-workflow-proof.md#implemented-contract).

Linux public-fixture persistence: with `--state-dir` use `pki-ledger-status` and explicitly initialize an absent public test ledger offline via `pki-ledger-init INITIALIZE PUBLIC FIXTURE`. No implicit create or fallback, no real keys. `pki-provider` reports compile/runtime versions; older backups may permit replay. [Persistent fixture replay proof](docs/long-term-memory/reports/persistent-pki-fixture-replay-proof.md#implemented-contract).

Linux offline public profile vault experiment: `vault-init INITIALIZE PUBLIC VAULT`, `vault-open PUBLIC FIXTURE`, `vault-edit mt|mc NUMBER`, `vault-save`, `vault-status`, `vault-lock` (dirty requires `DISCARD PUBLIC EDITS`). Existing private `--state-dir` required. No real credentials, production trust or live identity selection; forced lock discards public edits with notice. Backup copies both opaque slots exactly. See [public fixture vault proof](docs/long-term-memory/reports/public-fixture-vault-workflow-proof.md#implemented-contract).

Linux public MeshCore group workflow: `mc-group-fixture HEX`, `mc-group-schedule DELAY_MS TIMESTAMP NAME: TEXT`, `mc-group-status`, `mc-group-cancel`. Group sender unverified; local schedule only, exact synthetic frame admission, no RF. See [group and scheduler proof](docs/long-term-memory/reports/mc-group-scheduler-proof.md#implemented-contract).

Owner-supplied [creative engineering method](docs/long-term-memory/research/invention-and-recursive-engineering.md#operating-practice) is now routed through the typed memory. The current engineering handoff applies this method to a shared typed ingress boundary, spanning runtime, archive and reply controls. [Typed ingress proof](docs/long-term-memory/reports/typed-ingress-provenance-proof.md#implemented-contract).

Current native checkpoint: [repeat-build workflow and exact entry contract](docs/long-term-memory/reports/native-repeat-build-workflow-proof.md#implemented-contract). Current source requires schema 3 receipt and default private candidate preparation compares two clean builds. Host SDK doubles and receipt-format tests are not real target evidence.

Current storage checkpoint: [cooperative storage worker and schema compatibility](docs/long-term-memory/reports/storage-worker-and-schema-proof.md#implemented-contract). Normal simulator save/reload use one owned request/result worker. Unknown intact fixed-size schema blocks loading/writing; no safe downgrade. See current ticketed host task handoff below.

Current [ticketed storage task handoff](docs/long-term-memory/reports/storage-task-handoff-proof.md#implemented-contract): optional ordinary threaded host saves, exact ticket and deferred discard, live RX during a gated real filesystem transaction. Native task/FAT and physical timing remain unverified.

Current [exact baseline revalidation](docs/long-term-memory/reports/storage-baseline-revalidation-proof.md#implemented-contract): Settings and SD workspace menus or `settings-recheck` / `workspace-recheck`, read-only exact pair, tentative settings load adoption, separate explicit save. Media discontinuity and uncertain replacement remain blocked; no physical recovery.

Current [offline archive shelf](docs/long-term-memory/reports/offline-archive-shelf-proof.md#implemented-contract): explicit Linux-only `archive-seal SEAL HISTORY`, `archive-find all|mt|mc PAGE [QUERY]` (pages 1–16), eight immutable history-only files, plaintext synthetic diagnostic data only. No automatic clear, eviction, repair, reply or replay. Use separate reviewed live clear and explicit save; compatible offline backup copies shelf exactly. No production index, encryption or native proof.

Current [archive browser workflow](docs/long-term-memory/reports/archive-browser-workflow-proof.md#implemented-contract): shared validated frozen capture, bounded RAM coordinate index, capability-gated SD Workspace menu and exact scope/filter. Linux plaintext diagnostic only; no persistent index, native binding or measured target memory.

Current [archive task and streaming capture](docs/long-term-memory/reports/archive-task-streaming-proof.md#implemented-contract): one existing ticketed executor, streamed unpublished capture, navigation revision and pending UI. Linux host only, no schema or native memory proof.

Current [reviewed archive seal and shared task](docs/long-term-memory/reports/archive-seal-task-proof.md#implemented-contract): shared ticketed read/write executor, Cancel-first review, immutable history-only export, checked exact streamed after-catalog verification. No automatic clear/save/replay, host diagnostic only.

Current [direct fixture and shared dispatch](docs/long-term-memory/reports/direct-fixture-shared-dispatch-proof.md#implemented-contract): public outgoing direct text encoding, one shared retained synthetic admission ledger across MT/MC, exact ticket and routing correlation. No actual transmission, production identity, native engine or application delivery update.

Current [outgoing fixture ID custody](docs/long-term-memory/reports/outgoing-fixture-id-custody-proof.md#implemented-contract): optional separate bounded persistent outbound IDs for public direct fixtures, exact append before schedule, explicit next-ID allocation and backup. No real nonce custody, delivery or RF.

Current [checked local fixture dispatch and bound ingress](docs/long-term-memory/reports/checked-fixture-dispatch-and-ingress-proof.md#implemented-contract): exact admitted frame invokes explicit local sink, charge retained on refusal, uncertain inhibits both fixture networks, direct routing only via bound verified receiver. No RF or delivery.

Current native source candidate: offline guarded FatFs on the existing prepared SD owner, with exact VFS namespace binding. Host SDK doubles only; actual target/physical proof pending. [Engineering proof](docs/long-term-memory/reports/native-mounted-fat-owner-proof.md#implemented-contract).

Current native journal refinement: explicit write window and non-truncating replacement. [Native journal write-window and non-truncating replacement](docs/long-term-memory/reports/native-journal-write-window-proof.md#implemented-contract).

Current native build tooling adds optional local SDK preflight, recovery of a missing second repeat observation, and receipt/flash-plan continuity through candidate ZIP validation. Actual target compilation remains blocked; no firmware feature or installer unlock. [Current proof](docs/long-term-memory/reports/native-preflight-and-candidate-custody-proof.md#implemented-contract).


Inbox triage: `dismiss` opens Keep-first message actions. Use `next` or the logical wheel, then `select`/`confirm` to mark read/unread, remove only the selected volatile message, or switch between all/unread. `back` keeps. Read/unread is local RAM state, not a protocol receipt; archive copies remain. Unread-only view can be exited even after the last unread message is marked. See [inbox proof](docs/long-term-memory/reports/inbox-triage-review-proof.md#implemented-contract).

## New contact workflow

Use Inbox actions → Add local contact to capture the selected unverified sender's exact network and address, type a local label, and Confirm. Back cancels. Search the live inbox and loaded history by label, address, body or network. Labels do not authenticate senders or change reply routing. Existing workspace save is explicit; use synthetic state only. See the [storage manual](https://meshable.org/docs/storage#sender-label) and [guided contact lesson](https://meshable.org/learn#lesson-contact).

## Website documentation and support

The synchronized public preview includes a five-chapter searchable manual, dedicated device compatibility, support and issue-report guidance, contribution paths, evidence gates and legal drafts. Read [website maintenance](docs/website-maintenance.md). The canonical project has one root; the root WSGI entry loads the canonical backend/ without duplicating it. All components share one version. The owner deploys separately; no public firmware release is implied.

## Website capability registry and support workflow

The shared capability registry drives the public status table, machine-readable API and suggested contributor tasks. Evidence describes current maturity, not support percentages or release approval. The support center includes a local-only issue report composer with explicit review, invalidation after edits and manual copying to GitHub. No server intake or application browser storage. See [website maintenance](docs/website-maintenance.md).

## Public native compile contribution

The complete GitHub export includes a proposed root-level manual compile-only workflow and a local allowlisted repeat-build summary. See [native build guide](firmware/native-idf/README.md#public-compile-contribution-route) and the website developer manual. It has not run and cannot close G0 or G1 by itself; no public firmware or automatic CI dispatch is authorized.

## Contributor source review

Use the canonical flat source-preview package and review the actual staged Git diff. Run `python tools/package.py --check-public-root` and `python tools/verify_handoff.py` after staging; the former checks the admitted inventory and staged blob identities against the reviewed working-tree bytes. The narrower `tools/public_review.py` archive is a legacy compatibility format, not the current publication package or permission to publish. See [source review proof](docs/long-term-memory/reports/public-source-review-proof.md#implemented-contract).

## Pause and resume an unsent draft

Back from Compose pauses one RAM draft and returns Home. Use the inbox, network controls, settings, power, timer or outbox, then select the Home Resume draft row (simulator `resume`). The original network, destination, body and editing focus are retained; resume always returns to Compose, never directly to send review. New compose/reply and the saved-draft/SD workspace are unavailable while paused. Discard opens a Keep-first review; move to Discard and confirm only the current draft. Screen-off/input fault cancels review. No implicit save, transmission, archive or queued-message changes. See [draft continuity proof](docs/long-term-memory/reports/draft-continuity-proof.md#implemented-contract) and the versioned website manual at `/docs/messaging`.

## Native diagnostic resource milestone

The diagnostic now reuses caller-owned frame storage, separates detached SDK checks and exercises the paused editor and reviewed discard in the native synthetic graph. Host stack measurements are not target budgets. See [resource proof](docs/long-term-memory/reports/native-resource-budget-proof.md#implemented-contract).


Current native evidence checkpoint: [receipt-bound stack usage](docs/long-term-memory/reports/native-stack-receipt-proof.md#implemented-contract). Raw per-unit compiler reports are required and verified; public numeric aggregates are diagnostic, not target call-chain or runtime safety. No genuine native compilation yet.

Current logical display: four-scanline bounded synchronous strips with captured row continuity, hidden initial refresh, cancellation on sleep and fault isolation; [display-strip proof](docs/long-term-memory/reports/display-strip-proof.md#implemented-contract). No physical panel or latency proof.

Shared-bus display admission: [current proof](docs/long-term-memory/reports/display-bus-admission-proof.md#implemented-contract). Temporary radio/SD contention defers a bounded strip; checked clock and release distinguish uncertain faults. Both diagnostics exercise only detached synthetic ports. No physical panel support.

Current native display milestone: [detached native panel transport](docs/long-term-memory/reports/native-panel-transport-proof.md#implemented-contract), six checked synchronous SDK command/data phases per strip, explicit prepared geometry, SDK-double tested only; no physical panel binding.

### Website redesign and exact version verification

The website now has a product-first homepage, recorded host simulator interface tour, linked manual topics, and an exact deployment fingerprint. From the unchanged extracted complete root run `python backend/verify_deployment.py`, then after owner deployment and Passenger restart `python backend/verify_deployment.py --url https://meshable.org`. The live build must match the local manifest, not just a displayed version. See [website deployment identity](docs/long-term-memory/reports/website-deployment-identity-proof.md#implemented-contract) and [deployment instructions](backend/DEPLOY.md#exact-deployment-version-and-fingerprint-check). No physical firmware or live deployment is claimed.

The public manual offers a self-contained offline field guide at https://meshable.org/docs/offline; it is versioned documentation, not firmware.

Use https://meshable.org/tools/deployment-check to compare public reported deployment identities locally; use the unchanged extracted website Python verifier for actual file and HTTP content checks.

The queued outbox supports a separate Keep-first review to move a still-queued item back into the one RAM editor; no adapter recall, freeze, replay or saved-copy change. See [proof](docs/long-term-memory/reports/queued-draft-return-proof.md#implemented-contract) and the website fourth guided practice lesson.

Inbox capacity: `discard` on Inbox opens the separate Keep-first review of already-read current-query/sender-scope matches. Alternate focus and confirm remove the exact reviewed read set; unread arrivals and archived copies stay. The missed counter is not reset. See [reviewed inbox cleanup](docs/long-term-memory/reports/inbox-read-cleanup-proof.md#implemented-contract).

## Build readiness and integration review

See [native build integration review proof](docs/long-term-memory/reports/native-build-integration-review-proof.md#implemented-contract) and the [build readiness workshop](https://meshable.org/build-readiness). Use the read-only selected archive overlay reviewer against a clean local Git checkout. No publication authority or genuine target build inferred.

## Project branding

Owner-supplied hero, favicon and compact embedded mark: [branding proof](docs/long-term-memory/reports/owner-brand-assets-proof.md#implemented-contract). 97-byte indexed pixel asset; target placement unmeasured.

Transparent branding refinement: [transparent compositing proof](docs/long-term-memory/reports/transparent-brand-compositing-proof.md#implemented-contract). Same 97-byte packed mark, no matte.

### Linked sender history
Confirm in the inbox opens sender scope; Confirm again opens matching retained history. Back restores the scoped inbox. See [manual workflow](backend/app/templates/doc-messaging.html) and [host evidence](docs/long-term-memory/reports/sender-history-navigation-proof.md#validation). No target or physical acceptance; this checkpoint is not a release.

Current unpublished conversation draft continuity: [implementation and validation](docs/long-term-memory/reports/conversation-draft-continuity-proof.md#validation). Project research is public. Keep release locked; no target or physical acceptance.

## December native research and private build path

See [12 retained public research originals](docs/long-term-memory/research/native-research-intake.md#exact-original-inventory) and [verified findings and unresolved contradictions](docs/long-term-memory/research/native-research-reconciliation.md#critical-findings). Native clock and keyboard checked completion are host/SDK-double verified; the target build and physical gates remain open. The preferred next build environment is a device-free authorized WSL2/Linux workstation with the pinned SDK, not intermediate GitHub publication.

Current unpublished milestone: [checked shared SPI completion and display concealment](docs/long-term-memory/reports/checked-spi-completion-proof.md#implemented-contract). Existing native candidates use a shared checked microsecond clock and exact grants; delayed descriptors cannot publish uncertain RX bytes, and a shared-bus fault requests independent display hide. SDK-double evidence only; no target compile or physical activation.

Current unpublished milestone: [checked LR1121 version identification](docs/long-term-memory/reports/lr1121-identification-proof.md#implemented-contract). A one-shot read-only probe reserves the shared SPI path across both BUSY waits, rejects stale timing or prepared authority and observes only the LR1121 type/version; SDK-double tests only, no physical binding or RF.

Current source-preview check-in: [prepared display continuity and staged Git quality gate](docs/long-term-memory/reports/quality-checkin-proof.md#implemented-contract), retaining [prepared radio continuity and SPI completion](docs/long-term-memory/reports/prepared-radio-continuity-proof.md#implemented-contract), retaining [active memory audit and status/error inspection](docs/long-term-memory/reports/source-checkin-radio-status-proof.md#implemented-contract). The owner intends the next source-only GitHub check-in after this round; G0/G1, native interoperability and installer release gates are unchanged. The canonical source and public project research remain reviewable; see [import instructions](GITHUB-IMPORT.md).

## Prepared I2C observation continuity

The local 0.1.128 continuation binds the native keyboard, charger and fuel-gauge read-only paths to exact prepared I2C handles and a shared continuity epoch. Staged input and cached battery/charger data are suppressed on owner loss, while logical reception and alerts remain independently serviced. This is SDK-double evidence, not an electrical owner or a target build. See [implementation and limits](docs/long-term-memory/reports/prepared-i2c-observations-proof.md#implemented-contract) and the website controls/developer manuals. The installer remains locked.


### v129 integrated outgoing result and full flagship milestone

The [local TX results proof](docs/long-term-memory/reports/local-tx-results-proof.md#implemented-contract) covers exact-ID terminal metadata, busy counts, read-only Pager navigation, native compile-only synthetic graph and guided manual examples. Press R from the outbox in the host simulator; no stored message content or retry operation. The public devices page now displays the complete [20-capability strategy](docs/long-term-memory/decisions/flagship-capabilities.md#capability-inventory), without suggesting hardware approval. Meshable OS, Meshable Core, Meshable Flash and public portal remain one product family.

## Reviewed outgoing queue hold

The application can hold both RAM queues from Outbox using P, without stopping active-network receive, timers or alerts. Resume requires a current queue/lifecycle/navigation review, with Keep held selected by default. Not RF silence, persistent state or recall; the actual native compile and hardware acceptance remain open.

The [queue hold proof](docs/long-term-memory/reports/queue-hold-proof.md#implemented-contract) documents session-only TX HOLD, reviewed resume, reference-model validation and independent synthetic reception. All four products and full flagship goals remain the public destination, not claimed physical readiness.

## Reception health and alert lifecycle

The Diagnostics wheel/Select cycles summary, Meshtastic RX, MeshCore RX and Alert queue. Runtime counters distinguish inbox misses, independent RAM history retention (including the exact overlap), disabled/unavailable/rejected history, alert requests and muted events. The actual alert queue accounts for accepted RX/timer requests through port-reported completion/failure, confirmed cancellation, mute/fault discard and uncertain release. No sender/body retained by metrics, no RF loss/durable save/audible proof, no automatic recovery. See [reception and alert proof](docs/long-term-memory/reports/reception-health-proof.md#implemented-contract).


Current native-build workshop: [private device-free acquisition and offline inspection](firmware/native-idf/README.md#private-device-free-build-workshop) consolidates the pinned acquisition/reuse, two builds and diagnostic handoff. [Real host Mbed TLS experiment](firmware/native-idf/README.md#real-host-mbed-tls-provider-experiment) is opt-in and fails if the actual development package is unavailable. G0/G1 remain open; no device operation or release approval.

Current authenticated-storage milestone: the separately selected external checkpoint owner binds the latest generation and SHA-256 identities of both authenticated slots; write success requires the complete readback and checked checkpoint advance. Host VFS tests use an in-memory synthetic witness only. A mismatched or missing external checkpoint denies publication and writes; no rollback or automatic reconciliation. See the [anchored workspace proof](docs/long-term-memory/reports/anchored-workspace-proof.md#implemented-contract). Actual workshop acquisition failed before SDK execution; installed Mbed TLS 3.6.5 host HKDF/SHA256 public fixtures pass, but full native GCM/provider and G0/G1 remain unverified.

Current limited acceptance-evidence continuation: [Native acceptance blocker and real primitive evidence](docs/long-term-memory/reports/native-acceptance-blocker-proof.md#implemented-contract). Actual SDK acquisition remains blocked. The real installed library GCM self-test is now an explicit opt-in observation; no native provider or hardware proof. The build-readiness guide describes the missing G0 and G1 evidence.

## Optional read-only website diagnostics

The authenticated owner control center retains candidate intake and offers live application smoke checks. A separately enabled one-use diagnostic URL is issued to a private file, expires in 15 minutes, and rotates before a report is returned. It is not an owner login. See [hosting and token configuration](backend/DEPLOY.md#one-time-diagnostic-access-optional-owner-controlled). No tokens in source, memory or evidence; host query logging/caching protections must be independently verified. Optional unauthenticated GitHub status is not build dispatch. Native SDK work remains on a separate authorized runner.

### Private diagnostic access
The owner-controlled web diagnostic file now uses in-site `meshable-diagnostics/admin-access.private`; the portable Apache `.htaccess` rule denies private and legacy filenames. Fresh harmless HTTP mapping and denial proof, durable suspension and recovery rotation precede access; preserve host configuration and independent query-log review; see [deployment instructions](backend/DEPLOY.md#one-time-diagnostic-access-optional-owner-controlled) and [verification](docs/long-term-memory/reports/private-extension-proof.md#implemented-contract).

Unified production deployment: [full-project proof](docs/long-term-memory/reports/unified-production-deployment-proof.md#implemented-contract). This handoff uses one complete root ZIP. Preserve the existing host-specific Passenger directives when merging the portable root `.htaccess`; do not commit live runtime files.

### Diagnostic access and deployment identity
The file-manager review marker needs no trailing newline; one LF or CRLF is accepted. The read-only report separately identifies the on-disk version, manifest match and loaded identity match. Keep the existing backend Passenger registration and restart after source replacement. See [deployment guide](backend/DEPLOY.md) and [diagnostic proof](docs/long-term-memory/reports/diagnostic-redemption-identity-proof.md#implemented-contract).

### Network triage

The host application now provides independent session-only network views for inbox, outgoing queue/results, retained history and contacts. Use Control Center → View network, or `view-network` in the simulator. Filtering does not switch networks or transmit. Reviewed cleanup is constrained to visible read matches; linked conversations retain exact provenance. See [implementation and evidence](docs/long-term-memory/reports/network-triage-proof.md#implemented-contract). Native and physical acceptance remain open.

## Contextual conversation editing

Fixed network-qualified recipients and checked return to the originating view after queue or reviewed discard. See [contextual reply workflow](docs/long-term-memory/reports/contextual-reply-proof.md#implemented-contract). Host only; no delivery, SD-save, native or hardware claim.

### Automatic private access (v169)

Visit `/admin` and retrieve the automatically generated `meshable-diagnostics/owner-access.private` URL in File Manager. No manual enablement marker is required for owner login. The fragment is exchanged via same-origin POST; both current owner and delegated links use fragments and require no marker. Legacy query clients still require explicit review. See [deployment guide](backend/DEPLOY.md#private-file-owner-access) and [proof](docs/long-term-memory/reports/automatic-owner-access-proof.md#implemented-contract).

## Attached same-host build preparation
The v180 owner panel receipt remains accepted, and the v181 experiments remain historical. v182 introduces a separate root-local, owner-invoked foreground SDK setup and repeat compile-only controller. It reuses the pinned SDK, preflight, repeat receipt and private candidate contracts; the owner-only status view cannot launch a job. Actual SDK installation and target compilation have not occurred. See [foreground controller](docs/long-term-memory/reports/v182-hosted-native-controller.md#implemented-contract) and [owner procedure](backend/DEPLOY.md#foreground-native-build-preview).

## v190 native security assurance

Two public known-answer sealed-record vectors and bounded tamper rejection now run in the detached native probe source. The qualified record-entropy lease rejects uncertain reads/releases and consecutive identical complete samples. No real board entropy source or production key/checkpoint store is enabled. The v186 candidate remains intact; the v190 hosted build is separately authorized and uses a fresh fixed slot. See [v190 proof](docs/long-term-memory/reports/v190-native-security-assurance.md#implemented-contract).

Unpublished native runtime development: [v196 prepared Pager UI session and I2C allocator](docs/long-term-memory/architecture/native-pager-runtime.md#implemented-v196-checkpoint). The current target entry remains diagnostic and is not installable. Automatic publication remains the production delivery contract.
