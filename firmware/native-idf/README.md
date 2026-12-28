# Native ESP-IDF migration candidate — offline Pager runtime candidate

v202 hardware update. Mike reported successful live USB installation, boot and a visible battery percentage on the LILYGO T-LoRa Pager LR1121. The installed version was not independently read back. Percentage flicker during sampling is addressed with a display-only previous sample bounded by the original freshness deadline. Verify on hardware. The new /install?device=deck route uses a separate build-deck-v202 slot, octal PSRAM, distinct runtime marker, manifest and consent for the LILYGO T-Deck Plus 915 MHz u-blox model. The first trial supports a local RAM note, keyboard and trackball click. No RF, GNSS, touch, SD or persistent notes. Keep both profiles separate. T-Deck Plus target build and physical testing are pending. See https://wiki.lilygo.cc/products/t-deck-series/t-deck-plus/ for pin mapping and recovery.

This project is deliberately separate from the Arduino 3.3.0 diagnostic and root host CMake project. It reuses canonical `firmware/core` and Pager application sources; no copied core. The target entry now invokes the stock board I/O and offline runtime from a yielding FreeRTOS foreground task. The separate diagnostic path remains tested. No native protocol engine or production storage integration yet. This unpublished source has not passed the pinned SDK build or physical qualification. `sdkconfig.defaults` is an experimental configuration, not a production partition/security layout.

## Offline Pager board integration (unpublished)

The concrete SDK board owner and foreground session are in
`main/idf_pager_board.hpp` and `main/idf_pager_session.hpp`. The session
allocates the real bus handles, holds inactive SPI targets deselected,
configures the documented expander rails and 4x10 keyboard, initializes
the ST7796 display, and services the actual Meshable runtime. The
encoder rotates to navigate and its center button selects. In this early
offline mapping, Enter selects, ALT goes back, CAPS opens Controls,
and Backspace erases. Symbols and full modifiers remain unavailable.
RF, audio and SD are intentionally not enabled.

The stock Pager uses a distinct software-managed PMIC bootstrap. The
BQ25896 identity and charge-off/current-limit settings are checked before
other board initialization and rechecked during the session. This is not
independent electrical charge inhibition: stock /CE is tied low in the
published schematic and reset can restore hardware defaults. The external
inhibit fixture remains separate. Do not treat SDK test-double results as
an installable image or verified physical startup. The existing root ZIP
and automatic same-host build/publication remain the delivery path. The stock entry logs the experimental profile. It identifies the image only. Physical behavior remains unverified.

## Authorized SDK-host procedure

Use an isolated Linux workstation with network access and no attached device. Acquire official ESP-IDF v5.5.6 at immutable commit `880a203ae603d08a94d06aa01e0d6761958e5e9e` (signed release page: https://github.com/espressif/esp-idf/releases/tag/v5.5.6). Check the tag/signature and commit against the official release before use. Example setup, run manually outside source root:

```sh
git clone --branch v5.5.6 --recursive https://github.com/espressif/esp-idf.git esp-idf-5.5.6
cd esp-idf-5.5.6
git rev-parse HEAD
./install.sh esp32s3
. ./export.sh
```

From the Meshable repository root, with an existing **empty private** evidence directory outside source:

```sh
python tools/build_native_idf.py --evidence-dir /absolute/private/native-evidence
```

The tool checks the pinned checkout, raw tracked file bytes and modes, stage-zero index, recursive gitlinks, cleanliness, submodules and reported SDK version, runs build and size, verifies target configuration and basic Xtensa ELF/ESP32-S3 app headers, and records source/config/artifact hashes. This is consistency evidence, not a signature or attestation. Review compiler/linker and size output, sdkconfig, map and artifact hashes. SDK tools installed by the upstream installer are not yet independently digest-pinned. Repeat in a second clean environment to demonstrate bit reproducibility. No application or toolchain binaries included in the private source package. Do not issue flash/monitor commands. Preserve the existing Arduino diagnostic G0 check separately:

```sh
python tools/check_project.py --embedded --evidence-dir /absolute/private/arduino-evidence
```

## Integration boundary

The VFS adapter performs exact-sized slot I/O with checked close and fsync, under a logical media lease. SessionAccess detects stale insertion generation or CID, denies unverified missing files and latches uncertain release. A real FAT mount, fresh card observations, SPI transaction arbitration, bounded storage worker, and encryption are still needed. Existing CRC workspace records are plaintext; do not bind the native workspace port to private user data before vault design and migration review. No autoformat, fallback persistence or replay. The native I2C port requires externally created, verified handles, enforces read-only register allowlists and latches bus errors. The expander source mapping is not electrical proof; rail polarity, display reset, charger CE/ILIM and RF remain unresolved. No peripheral enable path is present.

## Native bus and media candidates

The detached `IdfSpi` port uses SDK interrupt-queued SPI with zero-tick queue/result calls, a copied fixed-size 512-byte transaction buffer, and exact descriptor completion. `SpiGate` is dispatcher-owned, not thread safe or a physical mutex; radio-pending admission prevents new optional grants, but does not preempt ongoing DMA. A deadline or uncertain release latches the gate. No actual handles or peripheral configuration supplied. This queued port does not handle SDSPI or display command/data sequencing. A separate detached `IdfPanel` candidate behind `GatedPanel` now expresses the six synchronous ST7796-family window/data phases, with a supplied prepared owner and explicit geometry; SDK-double tested only. The owner must verify the actual ST7796U configuration, orientation/offsets, CS/DC, independent light, DMA and sole dispatcher. A stable nonzero continuity epoch for the exact handle is required throughout every strip and light-on/brightness operation; unknown or changed continuity faults the candidate and prevents reuse of cached frames. The external owner must capture transient preparation loss, not infer it from polling. Polling can block, and the gate only detects deadline violations after return. No board binding or initialization. The read-only `inspect_exfat` checks two boot regions of a previously bounded 512-byte-sector volume under a current media lease; it cannot identify partitions, prove whole-media emptiness, mount or authorize a format.

On the authorized SDK host, verify the resulting private evidence directory against the exact source:

```sh
python tools/verify_native_receipt.py /absolute/private/native-evidence
```

This validates source inventory, SDK/target fields, basic ELF/image headers, config and log/artifact hashes, not builder authenticity or physical validation. No private build binaries belong in the distributed handoff.

## Read-only raw media integration candidate

`storage/card_layout.hpp` discovers strict direct or single primary MBR exFAT (07h) and FAT32 (0Bh/0Ch) candidates. FAT32 validates geometry, backup BPB and FSInfo; neither candidate proves filesystem health. It performs at most 25 sector reads and returns a candidate, never a whole-card erase decision. GPT, extended/multiple partitions, blank or damaged media and unknown filesystems are not eligible for initialization based on this result. `main/idf_raw_sd.hpp` implements a detached `SectorReader` using the SDK SDMMC read API, one 512-byte sector per call, checked CSD capacity, current raw-media lease and an explicit offline-exclusive authority callback. It uses `SpiGate` and copies data out only after a successful, timely return and current lease revalidation. Synchronous SDK calls cannot be cancelled by the gate; the timeout is detected after return. Use only in future authorized offline maintenance, not during active reception. The detached `main/idf_sd_session.hpp` now reserves a future board-proven offline window, attaches an SDSPI device and initializes an SD memory card, verifies fresh CMD10 CID against the initialized decoded CID, and checks fresh identity before/after reads and detach. It rejects invalid signed CSD capacity. A detached SDK host-lifecycle owner is now implemented; no concrete electrical owner, actual SPI startup, FAT mount, formatting or live-RX integration exists. Faults retain the external reservation for reviewed recovery; no automatic cleanup after uncertainty. Candidate 10 MHz, 500 ms command timeout and 1 s post-return read/CID deadlines are not measured total-operation bounds. The SDK-stub contract is not cross-compile or DMA memory proof.

## Offline SDK host ownership

`main/idf_offline_sd_board.hpp` owns SPI2/SDSPI initialize/deinitialize behind an OfflineSdPlatform proving authorization, quiescence, rails, CS and current generation. `SpiGate` reserves offline admission before board claim; wrong lease or any ordinary client is rejected, radio arrival faults. `main/idf_sd_detect.hpp` reads XL9555 Port1 input/config/polarity under a verified I2C owner; no polarity guess, register data writes, edge continuity or rail proof. Input reads may acknowledge interrupts. The concrete logical `main/idf_prepared_sd_platform.hpp` binds the detector and SDK owner to an external PreparedSdOwner, brackets observations with stable edge epoch/current authority and denies stale leases. Physical edge/rail owner and actual G0/G1 validation remain required; app_main is detached. See [current evidence](../../docs/long-term-memory/reports/prepared-sd-focus-proof.md#implemented-contracts).

The compile-only synthetic probe exercises the portable inbox filter and network-qualified draft reply, without RF, queue submission or board I/O. See [inbox proof](../../docs/long-term-memory/reports/inbox-browse-proof.md#implemented-contracts).

## Private flash-file preflight

The compile receipt now also validates and records SHA-256 and sizes for the SDK-generated flasher_args.json, bootloader, partition table and native app. Offsets come from the actual build and are checked against the SDK config and the partition table; no default address is assumed for the application. The table holds one place for the program (up to v0.1.256) or two of the same size and ESP-IDF's record of which one starts, whose blank image is checked and left out: a fresh installation finds it blank anyway. The installer writes updates ([two program places](../../docs/long-term-memory/architecture/web-installer.md#two-program-places-v01257)); the device never fetches one itself. After a genuine successful compile and verified receipt, use an existing empty private directory outside the source and evidence:

```sh
python tools/native_flash_plan.py /absolute/private/native-evidence /absolute/private/candidate-files
```

The directory receives flash-plan.json, bootloader.bin, partition-table.bin and meshable_native_probe.bin. Open the local portal `/tools/flash-plan` to inspect hashes, sizes and offsets. Neither the files nor the plan authorize flashing or boot. Do not deploy them; the native probe is synthetic. No release signature, production partition policy, actual device check or serial transport exists. If any validation fails, discard only the failed private staging directory after inspection; do not change generated files to make them pass.

## Private device-free build workshop

For a vetted unprivileged Linux/WSL2 machine (not a shared hosting server), detach all devices and review the matching source and official SDK release first. Use a short ASCII path, outside the source tree, for an empty mode-700 directory. The new `tools/native_build_host.py` runs the same source/SDK pin checks, exported preflight, two independent clean build directories, receipt comparison, offline image/symbol inspection and allowlisted summary. It never enumerates serial devices or invokes flash/monitor. Its explicit `--device-free` flag is an operator assertion, not proof of physical isolation.

For an already acquired, complete pinned SDK with matching installed/exportable tools:

```sh
umask 077
mkdir -m 700 /absolute/private/meshable-build
python3 tools/native_build_host.py /absolute/private/meshable-build --sdk /absolute/private/esp-idf --device-free
```

For an authorized network-connected build host with Git, Bash, Python and the vendor's documented prerequisites, use a different empty directory and explicitly opt in to upstream acquisition:

```sh
umask 077
mkdir -m 700 /absolute/private/meshable-build-new
python3 tools/native_build_host.py /absolute/private/meshable-build-new --acquire --device-free
```

The second route clones the official v5.5.6 tag recursively, verifies commit `880a203ae603d08a94d06aa01e0d6761958e5e9e`, raw tracked bytes, modes, exact index and recursive gitlinks, cleanliness and submodules before running the SDK install script; its `IDF_TOOLS_PATH` is scoped to the private directory. Review [Espressif installation guidance](https://docs.espressif.com/projects/esp-idf/en/release-v5.5/esp32/get-started/linux-macos-setup.html) and upstream authenticity, dependencies and network policy separately. No automatic acquisition for `--sdk`. Neither route is a network sandbox, a full dependency attestation, a signature check, nor a guarantee that no devices are attached. No root account, no system package installation, no changes to the shared served host. If either route fails, preserve the directory; inspect the stage in `workshop-failed.json` and the corresponding private log. Use a new empty directory for a retry; use the existing `--complete-repeat` candidate workflow to reuse a verified first receipt only when applicable.

Successful workshop output contains `preflight/preflight-tools.json`, `first/`, `second/`, `repeat-comparison.json`, `summary.json`, per-stage logs and `workshop-result.json`. A summary alone is not sufficient: privately review the raw map, size, six `.su` reports and both `offline-inspection.json` records and logs. `tools/inspect_native_artifacts.py EVIDENCE_DIR` invokes the exported SDK Python esptool v4 `image_info --version 2` or v5 `image-info` on the local bootloader and app and the selected target compiler's sibling `nm --defined-only` on the ELF. It binds the resulting local diagnostics to exact receipt/image/log hashes; `--verify` rechecks the binding and symbol flags. Missing exact crypto symbols require map/linkage investigation, not assumed failure or success of runtime crypto. The tool records esptool module and nm hashes, not full dependency custody. The raw vendor image output needs human review; an exit code is not a second security certification. See [v4 image inspection](https://docs.espressif.com/projects/esptool/en/release-v4/esp32s3/esptool/basic-commands.html) and [v5 image inspection](https://docs.espressif.com/projects/esptool/en/latest/esp32s3/esptool/basic-commands.html).

Optional `--candidate` uses the existing private candidate staging path only after the two receipts and offline inspection have passed. A candidate remains a diagnostic, not a release, and must not be used when the workshop fails or its evidence changes. Keep the exact logs and candidate private. The owner-authorized root compile-only workflow uses the same workshop without `--candidate` and publishes only the existing allowlisted summary or a fixed failure stage. The legacy selected-source workflow remains historical/compatibility. No workflow dispatch is authorized by these instructions.

## Real host Mbed TLS provider experiment

On a vetted Linux host with a reviewed Mbed TLS 3.6.x development package (CMake config and actual library; AES/GCM/HKDF enabled), the exact native provider and public vector can be tested against real host Mbed TLS instead of the API double. The normal CTest inventory remains unchanged; enable this additional test explicitly in a separate build:

```sh
cmake -S . -B /absolute/private/mbed-host -DMESHABLE_TEST_REAL_MBEDTLS=ON -DCMAKE_BUILD_TYPE=Release
cmake --build /absolute/private/mbed-host --target test_real_mbedtls_workspace
ctest --test-dir /absolute/private/mbed-host -R '^real_host_mbedtls_workspace_integration$' --no-tests=error --output-on-failure
python tools/check_sealed_workspace_oracle.py /absolute/private/mbed-host/test_real_mbedtls_workspace
```

This host test uses the existing OpenSSL RNG only for synthetic test entropy, while Mbed TLS performs HKDF/GCM and zeroization. API-double fault injection is not part of the real-library path. CMake requires the real Mbed TLS target and fails if missing; it never silently substitutes a stub. Record the reviewed package/version/digest and actual linked dependency privately; successful host verification still does not prove the ESP-IDF fork, target ABI, native runtime, entropy, key custody or hardware. Current local configuration attempt is blocked by absent development headers and CMake package. Do not install or repair system libraries silently.

## One-file private admin handoff

After exporting the pinned SDK, from the private source root create a separate empty private directory (mode 700 on POSIX), then run:

```sh
python tools/prepare_native_candidate.py /absolute/private/candidate-work
```

This orchestrates the existing compile-only build, receipt verification and exact flash-plan staging. For an existing matching receipt add `--evidence /absolute/private/native-evidence`; add `--repeat-evidence` for a second verified receipt. Single receipt mode is explicitly not repeat-build proof. It now performs two clean builds by default and writes `meshable-candidate.zip` only after validation and comparison; the build receipt/logs remain outside the uploaded ZIP. Upload that file through the private admin and compare SHA-256. Failed builds do not produce a candidate. Do not flash or boot this diagnostic. A consistency-checked or signed ZIP is not physical approval or authenticated compiler provenance.

## Final offline release and recovery

The session holds the gate reservation through device removal, host teardown and electrical finish. If final gate release fails after finish, propagate the recovery latch even from a closed platform. All clients must remain serialized until session release succeeds; the real external owner must inhibit even after finish. `Stage` reports last attempted lifecycle step, not SDK success or cleanup authority. Keep graph alive; no automatic reset, cleanup or power cycle. [Recovery evidence](../../docs/long-term-memory/reports/sd-release-recovery-proof.md#validation).

## Mounted VFS recovery boundary

Native VfsJournalSlots accepts one shared SessionAccess for settings and workspace. Uncertain I/O or identity/release faults invalidate the session and notify MountedMediaPort::recovery_required once. Verified missing and positively invalid records remain distinct. No hardware recovery in a destructor; owner outlives session and inhibits even after logical relinquish. No actual mount or power-loss proof. See [evidence](../../docs/long-term-memory/reports/mounted-vfs-recovery-proof.md#implemented-contracts).

## Detached native keyboard candidate

`main/idf_keyboard.hpp` uses an externally prepared synchronous I2C device handle and verified `Events` mapping. It polls one register per call, checks both overflow configuration bits and status before and after bounded capture, and passes only validated event batches to the existing controller. Startup requires an empty observed FIFO and independently verified all-released state. No hardware initialization, IRQ acknowledgement, reset or physical pin/rail binding. Input observations can restart before nonempty capture on a UI revision change; uncertain captured history quarantines input, not RX or notifications. Actual input worker, timing, mapping and recovery require G0/G1. See [keyboard evidence](../../docs/long-term-memory/reports/native-keyboard-fifo-proof.md#implemented-contracts).

## Native local clock candidate

The compile-only synthetic probe now uses checked `esp_timer_get_time()` boot-relative microseconds for local runtime ticks, not physical scheduling or RF authorization. Missing, negative or backward clock samples latch local time fault; no fabricated time, battery or expiry, no sleep or RTC changes. This does not prove actual time across sleep or permit device boot. See [clock evidence](../../docs/long-term-memory/reports/native-clock-proof.md#implemented-contract).

## Bounded power observation candidate

Existing detached native IdfPower read-only adapter is now covered by the SDK-stub test with all 15 possible transport failure positions. The portable runtime validates local time first, then services logical messaging/audio before a single power read; complete charger/gauge outcomes only, observed capture timeout and no further reads after clock fault. No real prepared I2C owner, measured latency, attach, configuration writes or physical proof. See [bounded power sampling proof](../../docs/long-term-memory/reports/bounded-power-poll-proof.md#implemented-contract).

## Raw rotary input candidate

The existing Events now includes a full-cycle phase decoder with an externally verified detent phase and orientation; the compile-only probe exercises synthetic input only. No GPIO/ISR or actual hardware configuration. See [rotary proof](../../docs/long-term-memory/reports/rotary-quadrature-proof.md#implemented-contract).

## Repeat-build checkpoint and offline transfer

The compile-only workflow now emits schema 3 receipts. Use a trusted private Linux workstation, no attached devices, with a clean complete pinned Git checkout (including submodules and Git metadata) and separately provisioned tools. Espressif's [offline installation route](https://docs.espressif.com/projects/idf-im-ui/en/latest/offline_installation.html) is an acquisition option, not automatic acceptance of a source archive. An unpacked release ZIP without Git identity does not satisfy the existing checkout gate. Prepare the verified checkout and tool environment on an authorized staging host, record upstream archive digests and signatures separately, and transfer through a private offline channel. Never place SDK archives or compiler binaries into this project handoff. No automated install from this repository.

After `. /absolute/private/esp-idf/export.sh`, use short ASCII paths on a device-free, network-isolated build host:

```sh
umask 077
mkdir -m 700 /absolute/private/native-a /absolute/private/native-b
python tools/build_native_idf.py --evidence-dir /absolute/private/native-a
python tools/build_native_idf.py --evidence-dir /absolute/private/native-b
python tools/verify_native_receipt.py /absolute/private/native-a --compare /absolute/private/native-b
mkdir -m 700 /absolute/private/candidate-work
python tools/prepare_native_candidate.py /absolute/private/candidate-work --evidence /absolute/private/native-a --repeat-evidence /absolute/private/native-b
```

Alternatively invoke `prepare_native_candidate.py` with only an empty private work directory; it now performs two clean builds in separate evidence directories and compares them before staging. Explicit `--evidence` without `--repeat-evidence` still permits single-build diagnostic staging, with a visible warning. Neither mode permits flashing, boot or publication. Actual commands, stdout/stderr (including failed preflight and timeouts), size/size-components/size-files, SDK submodules, tools.json digest, selected C/C++ compiler, Python, IDF, CMake and Ninja hashes/versions, sdkconfig, ELF, map, and three flash-part hashes are retained privately. Fixed epoch, disabled component manager and disabled compiler cache are build settings, not a network sandbox. The exported tool identities are sampled before fresh configuration, compared to the actual CMake selections before the main build, and rechecked after build and each size action; this is not full dependency custody. Compare requires matching source/SDK/policy/tool observations, configuration, three binary artifacts and interpreted layout. ELF/map/flasher JSON equality are separate reported diagnostics; raw debug/path differences do not imply equal ELF. Two directories on one host are not independent-builder attestation. Schemas 1 and 2 remain historical; use their matching source/readers, never upgrade a receipt without a genuine new build. Build log failures do not produce a receipt or candidate ZIP. The exact native entry TU and ten incompatible config cases are tested with host API-shape doubles; they do not substitute for actual SDK compilation.

For this environment, both GitHub and the vendor download host failed DNS resolution. The genuine SDK build is still blocked. The local crypto provider also fails the package's own checksum verification; do not repair or replace system libraries silently, and do not provision real identities here. Use a separately verified clean provider environment. See [native repeat-build checkpoint](../../docs/long-term-memory/reports/native-repeat-build-workflow-proof.md#implemented-contract).

The current detached entry also exercises the shared portable StorageWorker with null ports; host tests require failed completion with no device I/O. See [storage worker proof](../../docs/long-term-memory/reports/storage-worker-and-schema-proof.md#implemented-contract). The same portable StorageWorker now has a ticketed single-coordinator/single-executor host mailbox and real host-thread tests. Target FreeRTOS binding, atomic ABI, physical FAT ownership and timing remain unverified. See [task handoff proof](../../docs/long-term-memory/reports/storage-task-handoff-proof.md#implemented-contract).

The same portable worker now supports exact accepted-baseline revalidation and tentative settings load publication; host proof only. [Storage revalidation](../../docs/long-term-memory/reports/storage-baseline-revalidation-proof.md#implemented-contract).

## Offline public mounted FAT candidate

The detached `IdfMountedFat` candidate reuses the already-acquired prepared SD owner. One drive, exact namespace and BPB extent, checked sector callbacks and explicit drain/close; public offline authority default denied, no autoformat/trim. Native config requires single volume and heap LFN 64. Existing VFS slots bind both paths to owner. Host SDK doubles and independent POSIX journal files only, no actual FatFs execution or target compile. Actual board interlock required. [Proof](../../docs/long-term-memory/reports/native-mounted-fat-owner-proof.md#implemented-contract).

Current write boundary: read-only mounted claims, one explicit replacement window, exclusive create when absent and non-truncating existing open with exact size check. Readback outside window; no sector ACL or actual FatFs proof. [Proof](../../docs/long-term-memory/reports/native-journal-write-window-proof.md#implemented-contract).

## Exported SDK preflight and interrupted repeat recovery

On the separately authorized device-free host, after exporting the verified SDK, use a new empty private directory (not one of the build directories):

```sh
umask 077
mkdir -m 700 /absolute/private/native-preflight
python tools/build_native_idf.py --preflight-only --evidence-dir /absolute/private/native-preflight
```

The optional check shares the real build's exact SDK checkout, submodule, tools manifest and IDF version gate. It observes the exported CMake, Ninja and Xtensa C/C++ executables, hashes their bytes and checks compiler target names. It does not install tools, configure the project, create binaries or emit a native receipt. A passing log is not a Python dependency audit, selected CMake tool attestation, genuine build or physical authorization. Keep `preflight.log` and `preflight-tools.json` privately, including failure evidence. The workshop binds the preflight record digest to each independent build before configuration and compares each verified receipt; the standalone build still uses its own verification. A fresh IDF reconfigure may run compiler identification probes. Actual SDK behavior remains unverified.

If the first genuine build succeeded but the second was interrupted, keep the first unmodified and start a new empty mode-700 work directory:

```sh
mkdir -m 700 /absolute/private/candidate-retry
python tools/prepare_native_candidate.py /absolute/private/candidate-retry --evidence /absolute/private/native-a --complete-repeat
```

This verifies the first receipt before building only the missing second observation, then performs the same two-receipt comparison and candidate validation. Never silently downgrade to single receipt. Explicit single-receipt preparation still works with its warning. Candidate preparation now checks the verified source receipt and interpreted plan before and after staging and against the actual ZIP's decoded plan; repeat comparison is rechecked before the local output is linked into place. Direct flash-plan staging requires a private mode-700 destination, verifies receipt/layout again before writing the plan, and leaves failed partial files for inspection (not a usable candidate). This is local consistency under trusted private custody, not hostile concurrent filesystem protection or release authorization. Never upload or flash automatically. [Proof](../../docs/long-term-memory/reports/native-preflight-and-candidate-custody-proof.md#implemented-contract).

## Public compile contribution route

The complete two-root export contains a manual-dispatch-only root workflow, derived byte-for-byte from `tools/public-native-workflow.txt`. The existing standalone private recipes are retained. A GitHub workflow nested below Meshable is not discovered in the two-root checkout. The public recipe is unexecuted; it requires maintainer review of publication rights and explicit authorization on main. It does not publish binaries, logs or full receipts, produce candidates, or authorize hardware. It acquires the exact SDK on a disposable hosted runner and emits only an allowlisted summary after the existing repeat verifier accepts both builds. Failures report their stage; reproduce locally to retain detailed evidence. On an authorized private SDK workstation, after two verified builds, run `python tools/public_native_summary.py FIRST SECOND` from Meshable. Review the result before sharing. Matching outputs do not establish independently authenticated builder identity or physical safety. The private workstation route remains required for full map/log evidence, candidate retention and provider validation.

## Resource review

The native component requests compiler stack-usage reports. Schema 3 requires one nonempty GCC .su report for each of main.cpp, messaging.cpp, inbox.cpp and wire_frame.cpp in the main component object tree. Each private receipt binds the relative path, exact byte count, SHA-256 and parsed counts/maxima by static, bounded dynamic and unbounded dynamic mode. Verification rescans the exact component inventory and rejects missing, unexpected, duplicate, malformed or changed reports. The public summary contains only fixed translation-unit labels and numeric aggregates. Report summary equality is a separate diagnostic, not a condition of matching binary outputs. Unbounded dynamic values are not upper bounds; no aggregate constitutes a call-chain budget. The expected CMake layout has been checked with real host GCC object output naming, not a real target SDK. Inspect raw reports privately alongside the map and size outputs; if actual SDK layout differs, preserve the failure and review it rather than bypassing the check. Host doubles show individual frame changes, not a target task high-water mark. The synthetic probe exercises paused draft and reviewed discard. See [resource proof](../../docs/long-term-memory/reports/native-resource-budget-proof.md#implemented-contract).

## Display strip resource boundary
Portable logical presentation uses a four-scanline pixel scratch buffer; synchronous port contract and hidden refresh are tested on the host and Arduino doubles, not a native panel transport or target timing. See [display-strip proof](../../docs/long-term-memory/reports/display-strip-proof.md#implemented-contract).

## Display admission candidate

The compile-only synthetic entry now exercises `GatedPanel`, the existing dispatcher-owned `SpiGate` and bounded presenter together. Temporary bus contention defers a strip with no cache advance; clock/deadline/uncertain release faults inhibit grants. Independent light controls, synchronous release, real panel command/CS/DC sequencing and measured deadlines are prerequisites, not native driver support. The synthetic probe adds static display scratch; actual map/size/stack remain required.

The synthetic probe includes linked inbox history and contact-to-history-to-empty-draft in the static portable graph; this is not a device enable path. [Host proof](../../docs/long-term-memory/reports/contact-conversation-proof.md#validation).

## Checked storage completion and retirement

The existing `StorageWorker` accepts the shared mounted `SessionAccess` as its final constructor argument. After executor join and before UI publication, it verifies the same identity under a fresh read-only claim and checked release. Failure retires the worker and controller, drops the completion, invalidates journal baselines, and retains RAM. An explicit retirement revokes authorized tickets or defers discard until execution completes; it is not I/O cancellation or proof of safe eject. After a clean retirement and join, the existing prepared FAT owner's independently checked `close()` is still required. An identity or release fault retains the physical reservation for reviewed recovery. No reattach in the same retired graph, physical mount or electrical proof; native integration tests use SDK doubles with independent host POSIX files.

## December research and checked runtime handoff

The manufacturer documents 16 MB quad-SPI flash and 8 MB quad-SPI PSRAM; these are source-level board candidates, not measured unit capacity. See the [research reconciliation](../../docs/long-term-memory/research/native-research-reconciliation.md#critical-findings). The shared runtime now validates a fresh presentation observation after mandatory services; the detached native keyboard requires fresh pre/post I2C observations with a caller-reviewed budget. Late or uncertain input is quarantined before event publication. Neither change binds actual hardware. See [implementation proof](../../docs/long-term-memory/reports/checked-presentation-keyboard-proof.md#implemented-contract).

For a Windows workstation, use an authorized WSL2 Linux environment and keep the extracted unpublished checkpoint inside the Linux filesystem. Install the exact official SDK and toolchain separately, then follow the existing preflight and repeat-build procedure above. The official container or offline SDK installation is an alternative only if it passes the existing exact checkout/submodule/tool preflight; verify the image and pin, do not trust a tag alone. Never mount USB devices or a Docker socket, forward secrets or publish source to obtain compile evidence. The new research reports recommend these routes; no container or WSL run was performed here.

## Checked shared SPI and display completion

The existing IdfPanel candidate now requires the same dispatcher gate and microsecond clock as GatedPanel. It binds an exact active display grant, checks it before and after D/C selection and after each synchronous transfer, and stops issuing phases on uncertainty. GatedPanel denies light-on/brightness after gate fault; Presenter checks health even without changed rows and requests independent hide. IdfSpi uses the same clock contract around queue and result calls; an exact returned descriptor can be drained without publishing uncertain RX bytes. The board owner must keep all objects alive until checked recovery; no SDK cancellation, physical timing bound or board activation is established.

## Read-only LR1121 version identification candidate

`main/idf_lr1121_probe.hpp` uses the existing queued SPI transport for one explicitly prepared, one-shot GetVersion operation. It does not implement the full synchronous Semtech HAL. The serialized dispatcher reserves an exact radio token across command and response phases, samples BUSY once per wait step, and writes only zero bytes while reading the dummy and four response bytes. Prepared owner, generation, monotonic absolute deadline and exact descriptor custody are checked before publication. Other clients defer even while no descriptor is active. A fault retains the logical reservation and drains only known accepted descriptors; no retry, reset, wake or RF path. A successful type observation is not firmware compatibility or physical acceptance. The required board owner (including NSS wiring, idle state and BUSY polarity) is not implemented or authorized. See [evidence](../../docs/long-term-memory/reports/lr1121-identification-proof.md#implemented-contract).

## Read-only radio retirement and service handoff

The existing read-only LR1121 probe retires explicitly. A clean idle retirement revokes cached observations without new SPI operations; interruption inhibits grants and permits only known accepted descriptor drain. The presentation loop can execute one bounded service step after mandatory logical runtime and before fresh display timing. SDK-double integrated tests preserve synthetic receive/alerts and hide a faulted panel. No actual board binding, physical reception, forced cancellation, reset, wake, retry or RF authorization. See [current proof](../../docs/long-term-memory/reports/radio-retirement-dispatch-proof.md#implemented-contract).

## Prepared radio continuity and queued result custody

The existing PreparedRadioOwner now returns a coherent snapshot rather than a Boolean handle check. The logical probe admits the exact handle and generation, nonzero stable continuity epoch, known continuity, reviewed rails/SPI/NSS/BUSY conditions, awake inspection and exclusive dispatcher. The future electrical owner must change the epoch on any transient preparation loss and mark continuity unknown on overflow, reset or wrap. The probe checks the same epoch through both read operations, BUSY observations and serviced idle state, preserving existing terminal retirement. Invalid output destination during queued SPI completion inhibits the bus and drains only an exact accepted descriptor, without RX publication. No concrete GPIO owner, reset, wake, RF, measured scheduler or physical acceptance. See [proof](../../docs/long-term-memory/reports/prepared-radio-continuity-proof.md#implemented-contract).

## Prepared shared I2C observation continuity

`IdfKeyboard` and `IdfPower` now require the same external serialized `PreparedI2cOwner` contract, not an unqualified handle or Boolean preparation. A nonzero exact-handle epoch must cover every transient preparation loss; charger and gauge must agree. The shared session checks both sides of each bounded synchronous read and stages its output. Unknown/changed preparation or SDK failure inhibits the session and requests external recovery; no automatic reset, reattach or rail change. Keyboard staging and UI revision checks remain; the power monitor revalidates at poll admission, completion and cached view, discarding both observations on owner loss. The logical UI distinguishes transport unavailability from stale or invalid gauge data. Host SDK-double integration verifies input quarantine and independent synthetic reception/alerts. No electrical owner, target compilation, physical timing or recovery proof. See [shared I2C proof](../../docs/long-term-memory/reports/prepared-i2c-observations-proof.md#implemented-contract).

## Reviewed outgoing queue hold

The application can hold both RAM queues from Outbox using P, without stopping active-network receive, timers or alerts. Resume requires a current queue/lifecycle/navigation review, with Keep held selected by default. Not RF silence, persistent state or recall; the actual native compile and hardware acceptance remain open.

The compile-only graph checks runtime-owned decoded reception accounting through screen-off success, inbox saturation, independent RAM history retention and mute suppression. This is SDK-double evidence only; no RF loss, physical audio, durable save or genuine target proof. See [reception health proof](../../docs/long-term-memory/reports/reception-health-proof.md#implemented-contract).

The prepared FAT SDK-double path exercises ticketed offline clean-RAM workspace reload through the existing owner. No genuine target, physical media or crypto proof. [Reload evidence](../../docs/long-term-memory/reports/workspace-reload-proof.md#implemented-contract).

The prepared FAT SDK-double path exercises reviewed preference reload and canceled read publication without sector writes. No physical storage or native SDK proof. [Settings evidence](../../docs/long-term-memory/reports/settings-reload-review-proof.md#implemented-contract).

The compile-only SDK-double probe exercises selective inbox retention and reviewed individual history removal. The portable workspace schema and explicit save path are unchanged; no physical input, storage or native SDK proof. [Selective history evidence](../../docs/long-term-memory/reports/selective-history-proof.md#implemented-contract).

## Prepared SD-detect continuity

SD detect binds the exact externally prepared I2C handle and nonzero epoch; every expander read checks independent offline SD authority before and after, including generation, edge epoch and monotonic time. Unknown/changed preparation, invalid level or clock and read/configuration faults suppress presence and further traffic. Clock checks do not read the expander. Shared keyboard/power/detect tests invalidate uncertain observations; offline SPI/FAT session and late journal completion retire on authority loss. Preserve live RAM; no rollback, physical owner, format, auto recovery, RF or hardware authority. The detector lazily binds under the prepared owner, rejects unknown/invalid polarity and never rebinds after fault. The owner must report every transient preparation loss and every SD removal/authorization loss (including restoration) independently; no physical edge capture is implemented. Faulted sessions must be reconstructed only after verified recovery. [Evidence](../../docs/long-term-memory/reports/prepared-sd-i2c-continuity-proof.md#implemented-contract).

## Shared SPI clock and custody

Reserve UINT64_MAX for unknown SPI time; reject unknown or unrepresentable deadlines across SPI gate, radio inspection, display strips and SD lifecycle. Revalidate raw exclusive media custody after identity inspection and before/after FAT permission; distinguish denial from authority loss and retire uncertain sessions. Known accepted descriptors may drain without publishing uncertain bytes. Preserve live RAM and independent services; no rollback, format, auto recovery, RF or hardware authority. Additional checks may increase I2C traffic; target timing remains unmeasured. The actual owner must report transient loss and restoration independently. Additional custody checks can increase I2C traffic; measure target latency before acceptance. Faulted sessions require verified recovery. [Evidence](../../docs/long-term-memory/reports/shared-spi-clock-custody-proof.md#implemented-contract).

## TX grant continuity

Capture both network TX authorization epochs in resume review and revalidate the active grant after submission. Changed epoch retires the exact affected ID: reported acceptance becomes uncertain, definitive rejection remains failed, and busy cannot retry under a changed grant. Request checked shutdown; failed release remains quarantined. Preserve no replay and independent RX/alerts. No RF, ACK or delivery proof; actual serialized authority must capture transient loss. [Evidence](../../docs/long-term-memory/reports/tx-grant-continuity-proof.md#implemented-contract).

## Storage task return

Exact-ticket offer, serialized execution and coordinator collection gate storage capture, direct execution, media access and completion publication. Persistent lazy host executor replaces per-operation threads; revoked and duplicate tickets cannot execute a replacement. Journal, archive capture/seal and prepared FAT SDK-double share the boundary; preserve checked publication, RAM, independent synthetic RX/alerts and no replay. No actual FreeRTOS task, target timing, physical durability or production encryption proof. [Evidence](../../docs/long-term-memory/reports/storage-task-return-proof.md#implemented-contract).

## Native storage notification dispatch

Detached FreeRTOS notification dispatch binds distinct externally owned coordinator/executor handles, transfers exact StorageWorker tickets, preserves occupied-slot offers, rejects stale wakes and collects exact revoked/completed returns before checked publication. Prepared FAT SDK-double save/reload/revalidation/retirement and gated real POSIX settings read with screen-off synthetic RX and independent alert service are tested. No task creation, physical scheduling, electrical owner, target latency, physical durability or production encryption proof. The external scheduler must own notification slot zero exclusively for the executor, never call from an ISR, and prevent graph/task replacement until all outstanding calls and notifications drain. In the preceding milestone, `service()` could still perform synchronous idle custody I/O; the following executor publication contract supersedes that behavior for native dispatch. No cross-core latency bound or notification-delivery guarantee; an unavailable executor inhibits the graph, not a fallback synchronous path. No task startup or termination added to app_main; the probe checks only detached behavior without a second large StorageWorker allocation. [Evidence](../../docs/long-term-memory/reports/native-storage-dispatch-proof.md#implemented-contract).

## Executor-owned media publication

Native dispatch permanently requires executor-owned fresh media verification and nonzero continuous custody evidence bound to the exact mount/session and request. SessionAccess checks the bound epoch during journal access and the executor performs the fresh idle claim, identity verification and release. The coordinator collects the exact ticket and rechecks the same epoch and current request without CID, I2C or filesystem I/O. Unknown or changed custody retires the session; no synchronous fallback, write rollback or physical recovery. The external physical owner is still absent. The Linux surrogate retains fresh synchronous publication checks. The external owner must positively attest continuous custody from mount through admission, journal and collection, including namespace exclusivity and every transient loss, with zero on unknown or overflow. No task creation, electrical preparation, RTOS timing or actual FAT implementation proof. Existing fresh observations remain required and the pure epoch cannot replace them. The owner must serialize mutable media state and latch faults without coordinator I/O; physical teardown remains separately authorized. [Evidence](../../docs/long-term-memory/reports/executor-media-publication-proof.md#implemented-contract).

## Idle and direct-client storage custody

Native dispatch now binds and checks continuous storage custody on idle service even before a request; unknown or changed custody retires the session without coordinator media I/O. Once bound, SessionAccess and native FAT direct clients also check the same epoch around fresh identity, claim, journal and sector operations, and reject unsafe teardown. Outstanding tasks retain exclusive owner access until exact return; no polling of mutable media state during execution. Preserve RAM and existing fresh checks, no automatic remount, rebind, rollback or physical recovery. A legacy public fixture mount lacking a positive epoch keeps its fresh-check path but cannot qualify for native executor publication. Actual external custody owner remains absent. The external scheduler must call service in the coordinator context, including when no user request exists, and must independently report transient losses. No bound on actual detection delay is measured. Existing direct public fixture mounts without a continuous epoch remain legacy diagnostic-only. Read-only checked return, no automatic recovery, no physical hot-swap proof. [Evidence](../../docs/long-term-memory/reports/idle-storage-custody-proof.md#implemented-contract).

## Compile-candidate envelope validation

Native layout inspection and private candidate intake now share a bounded unsigned ESP32-S3 image envelope checker: segment count/extents, zero padding, XOR checksum and appended SHA-256 when present, exact EOF. Signed or other trailing formats are outside this compile-probe profile. The browser checks the same image envelope and partition structure, but does not recompute partition MD5. Run pinned esptool image-info on both genuine images during G0 review and compare with the actual build plan. No executable-code, secure-boot, silicon, recovery or flash approval follows from envelope consistency. See [candidate envelope evidence](../../docs/long-term-memory/reports/candidate-envelope-proof.md#implemented-contract).

## Adapter report correlation (compile-only)

Bounded terminal observations now correlate opt-in adapter reports to exact local ID, network, adapter key, lifecycle and authorization epoch. Response, negative response and timeout are separate from original submission; duplicate, stale, malformed and evicted reports cannot overwrite results or trigger replay. Pending reports retire when session/grant authority ends. Screen-off service, independent RX/alerts, local result UI, simulator practice and native compile-only synthetic graph exercise the contract. Actual wire/peer/timer mapping, authenticated delivery, target compilation and physical ownership remain absent. See [engineering proof](../../docs/long-term-memory/reports/adapter-report-correlation-proof.md#implemented-contract). No actual native adapter or device authority.

## Authenticated workspace candidate boundary

Linux host tests now exercise a separate sealed workspace journal through the existing controller and storage worker, with AES-256-GCM and per-record HKDF-SHA256 keys, exact encrypted baseline and ciphertext-only backup. This provider is not linked into ESP-IDF, Arduino or the normal simulator. The optional physical observation hooks default to the existing plaintext behavior. No production key provisioning or migration is authorized. Native provider selection, entropy and reset behavior, key custody, anti-rollback and measured RAM/stack, FAT write durability and safe recovery remain open.

## Native authenticated workspace crypto candidate

The shared sealed workspace v1 envelope and A/B journal are compiled with a Mbed TLS provider and an isolated one-shot public-vector diagnostic. AES, GCM and HKDF are required in generated sdkconfig; HKDF defaults off at the pinned commit, so sdkconfig.defaults enables it explicitly. The native receipt now requires six component stack reports including `sealed_workspace.cpp` and `idf_sealed_probe.cpp`; use the matching source and receipt reader. No change to existing workspace record bytes. The native provider never implicitly calls a device RNG: an externally reviewed serialized entropy owner must supply 44 bytes for each new record. The one-shot diagnostic uses only public deterministic inputs and is never provisioning material. Large crypto scratch is owned by the cipher, not nested on the entry stack; review real map and call-chain/heap measurements before considering target execution. Serialized retirement wipes the owned key and crypto scratch after outstanding tasks and tentative publications drain; no reactivation, no key storage, no physical storage binding. Host tests of the Mbed TLS API shape use an OpenSSL-backed double; actual Mbed TLS headers/library and Xtensa compilation remain unverified. See the [native crypto proof](../../docs/long-term-memory/reports/native-sealed-provider-proof.md#implemented-contract). Do not boot or flash.

### External sealed workspace checkpoint

The optional shared journal constructor binds an external per-vault checkpoint owner. The public compile-only crypto probe now also compares the complete encrypted vector SHA-256. A separate installed host Mbed TLS library can be reviewed with `python tools/check_mbedcrypto_host_primitives.py /absolute/path/to/libmbedcrypto`; this exercises only public HKDF and SHA-256 one-shot APIs (no guessed GCM context layout). It does not replace the real provider build or target evidence. The witness used by host VFS tests is synthetic, not a trusted persistent owner. The independently durable checkpoint store, provisioning and recovery policy, power-loss behavior and target resources remain open. No physical storage activation.

### Persistent host checkpoint and offline triage

The [persistent host checkpoint proof](../../docs/long-term-memory/reports/persistent-checkpoint-proof.md#implemented-contract) connects the existing anchored journal to a private Linux POSIX checkpoint fixture and fresh process reopening. No trusted production owner or native activation. The offline inspector compares ciphertext fingerprints without keys or recovery authority. Do not store production keys or checkpoints on the removable medium. The actual pinned workshop again stopped before SDK execution; use a reviewed network-enabled build host or complete offline SDK.

## Real library observations and G1 evidence (current continuation)

On a reviewed host, run `python tools/check_mbedcrypto_host_primitives.py /absolute/path/to/libmbedcrypto --require-gcm-self-test` to add the installed library's own documented GCM self-test to the existing HKDF/SHA-256 public observations. The library owns its context; do not guess ABI layouts or load user data. Requested missing or failed self-test is an error. Inspect verbose output for actual cases and skips. The real C++ Mbed TLS provider and the ESP-IDF build remain distinct, unverified dependencies. See the [G1 source review and genuine primitive evidence](../../docs/long-term-memory/reports/native-acceptance-blocker-proof.md#implemented-contract). No hardware activity or release authorization.

### Pinned SDK tracked-byte verification

The existing offline workshop revalidates the tracked checkout against the pinned Git objects before each export script invocation. It rejects hidden tracked changes even when Git status reports clean. This assumes a reviewed, exclusively owned Linux checkout; ignored extras, installed dependencies/toolchains, upstream authenticity and adversarial concurrent writes are not attested. Actual ESP-IDF validation remains outstanding. This does not authorize adapting the offline workshop to a hosted-root worker; the owner-mandated root-local policy and live gates remain in force.

## Root-local hosted foreground development preview

The separate hosted controller is documented in [owner procedure](../../backend/DEPLOY.md#foreground-native-build-preview). Offline evidence paths and guards remain unchanged. The hosted context accepts only fixed private setup/build directories under the canonical project root, not a caller-supplied destination. Actual ESP-IDF installation and target compilation remain unverified; no device access or release authority follows.

### Native security assurance (v190)

The detached public diagnostic validates both slot/generation vectors and metadata, salt, IV, ciphertext and tag tamper rejection. It uses a synthetic two-sample source through `RecordEntropy`; no physical RNG activation, credentials, ADC or RF calls. An external serialized qualified entropy owner must implement acquisition, read and checked release before any production use. Adjacent duplicate samples are only a local fault signal, not an entropy test or persistent nonce ledger. Format, independent checkpoint contract, and release locks remain unchanged.

## Unpublished custody development checkpoint

The shared 124-byte checkpoint record codec is used by the POSIX owner and the detached `IdfNvsCheckpoint` candidate. It reads an existing fixed NVS record, compares exact state, commits and reopens for readback under separately qualified exclusive custody. `IdfQualifiedEntropy` reads the SDK RNG only under an externally qualified continuous epoch and checked release; no ADC/RF enablement. Neither adapter is attached in `app_main`; the candidate partition is not provisioned and encryption/rollback resistance are not inferred. The detached optional `IdfHmacVault` uses an existing upstream HMAC key only under an external qualified lease and exact reviewed vault commitment. It does not provision eFuses or decide the device-loss recovery policy. Run the three native NVS/RNG/HMAC API-double contracts and existing sealed journal tests. Offline `tools/inspect_checkpoint.py --detail` offers redacted non-authorizing hints, never repair. See the [local development report](../../docs/long-term-memory/reports/unpublished-native-custody-batch.md#implemented-contract). This working draft is not deployable.

### Unpublished board commissioning candidate

`IdfBoardReview` coordinates the existing charger, fuel gauge, cooperative SD-detect and LR1121 version observations under a separately qualified external board owner and exact prepared handles. It halts on unexpected or revoked evidence and publishes only a complete historical capture. One register read per dispatcher step; no physical owner is attached and no GPIO, rail, charging, mounting, RF or boot permission follows. The existing synchronous SD detection remains compatible. See the [Batch C evidence](../../docs/long-term-memory/reports/unpublished-native-custody-batch.md#batch-c--reviewed-native-board-commissioning-capture). The actual board, clock and electrical preparation remain unverified.
