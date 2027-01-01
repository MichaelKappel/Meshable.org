# Durable index

Design records of what runs on the devices today:

- [Code map](architecture/code-map.md#what-runs-on-the-devices-today)
- [Start-up, restarts, keyboard light, settings](architecture/native-pager-runtime.md#start-up-restarts-and-the-keyboard-light-v01245)
- [Passing messages on: Meshtastic and MeshCore rules](architecture/passing-messages-on.md#implemented-contract)
- [Private networks, invitations, proven deliveries, random numbers](architecture/private-networks-and-delivery.md#implemented-contract)
- [Sounds, vibration, typing on the Pager](architecture/sounds-and-typing.md#implemented-contract)
- [The time and when messages came](architecture/clock-and-message-times.md#implemented-contract)
- [Check this device](architecture/device-check.md#implemented-contract)
- [Places, sharing and maps](architecture/places-and-maps.md#implemented-contract)
- [Passing maps on](architecture/passing-maps-on.md#implemented-contract)
- [Streets on the device](architecture/streets-on-the-device.md#implemented-contract)
- [The way back](architecture/way-back.md#implemented-contract)
- [Sharing a path](architecture/sharing-paths.md#implemented-contract)
- [Rules of the older device tools](architecture/device-tools-contracts.md#implemented-contract)
- [Trackers without a screen](architecture/trackers.md#implemented-contract)
- [Three reports on GPS, maps and sharing](research/places-reports-intake.md#finding-dispositions)
- [Bluetooth contacts](architecture/bluetooth-contacts.md#implemented-contract)
- [Meshtastic LoRa, setup and join tags](architecture/meshtastic-lora-and-join.md#implemented-contract)
- [MeshCore](architecture/meshcore.md#files)
- [SD identities](architecture/sd-first-state.md#sd-card-identities)
- [UI foundation and touch pattern](architecture/ui-foundation.md#what-exists-now)
- [Visual language](architecture/visual-language.md#elements)
- [Code quality review, sections 1 to 14](reports/code-quality-review.md#3-findings)

Evidence and earlier work:

- [Version record: what each round did, newest first](implementation-history/version-record.md#rounds-since-v211)
- [Owner evidence review and inspection diagnostics](reports/v188-owner-evidence-review.md#implemented-contract)
- [Inspection-only recovery and persistent owner operations](reports/v187-inspection-recovery.md#implemented-contract)
- [Hosted SDK setup recovery](reports/v184-hosted-sdk-recovery.md#implemented-contract)

- [Owner operations console](reports/v185-owner-operations.md#implemented-contract)
- [Compiler selection and build recovery](reports/v186-compiler-selection-recovery.md#implemented-contract)
- [Hosted deployment verifier correction](reports/v183-hosted-verifier-correction.md#implemented-contract)
- [Foreground native controller](reports/v182-hosted-native-controller.md#implemented-contract)
- [Attached descendant supervision](reports/v181-attached-descendant-supervision.md#implemented-contract)
- [Attached owner panel probe](reports/v180-attached-panel-probe.md#implemented-contract)
- [Offline executable selection and repeat preflight binding](reports/v178-tool-selection-contract.md#implemented-contract)
- [Pinned SDK tracked-byte identity and export revalidation](reports/v177-sdk-tracked-identity.md#implemented-contract)
- [Read-only containment observations and supervision evidence hardening](reports/v176-containment-observations.md#implemented-contract)
- [Local prerequisite supervisor and bounded private logs](reports/v175-worker-supervisor-proof.md#implemented-contract)
- [Private job ledger implementation](reports/v174-job-ledger-proof.md#implemented-contract)
- [Owner-returned storage acceptance and v173 tool verification](reports/v173-host-tool-verification.md#current-evidence)
- [Owner-required root-local hosting storage](reports/root-local-hosting-storage-proof.md#implemented-contract)
- [Current access-script deployment recovery and version evidence](reports/access-script-recovery-proof.md#implemented-contract)
- [Distribution plan](decisions/distribution.md#package-boundaries)
- [Code map](architecture/code-map.md#actual-components)
- [Engineering practices](architecture/engineering.md#review-checklist)
- [Hardware research boundary](research/hardware.md#evidence-needed)
- [Implementation history](implementation-history/foundation.md#baseline)
- [Setup proof](reports/setup-proof.md#validation)
- [Installer preview proof](reports/installer-preview-proof.md#validation)
- [Hardware preparation proof](reports/hardware-preparation-proof.md#validation)
- [Compile readiness proof](reports/compile-readiness-proof.md#validation)
- [Shared-core diagnostic proof](reports/shared-core-proof.md#validation)
- [Build evidence verification proof](reports/receipt-verification-proof.md#validation)
- [Meshable rebrand and cutover proof](reports/meshable-rebrand-proof.md#validation)
Back: [pointer ledger](../../.uai/long-term-memory.uai).

- [Official installer proof](reports/official-installer-proof.md#validation)

- [Release lookup and private build output](reports/catalog-build-output-proof.md#validation)

- [Full supplied feature and pain-point report](reports/pager-feature-report.md#repository-intake-metadata)

- [Full supplied hardware and ecosystem report with figures](reports/pager-ecosystem-report.md#repository-intake-metadata)

- [Manufacturer safety gate, source conflicts and verification boundaries](research/pager-evidence-review.md#hardware-safety)

- [Stage gates and traceable requirements](architecture/pager-roadmap.md#stage-gates)

- [Risk-based local, physical and release checks](architecture/verification-matrix.md#physical-and-release-evidence)

- [Current source preservation and validation evidence](reports/knowledge-integration-proof.md#validation)

- [Charger bootstrap design](architecture/charger-bootstrap.md#implemented-host-contract)
- [Charger bootstrap proof](reports/charger-bootstrap-proof.md#validation)

- [Radio lifecycle failure contract](architecture/radio-lifecycle.md#contract-and-failure-paths)
- [Radio lifecycle validation](reports/radio-lifecycle-proof.md#validation)

- [Owner-directed flagship capability strategy](decisions/flagship-capabilities.md#product-principle)

- [Fuel gauge read-only contract](architecture/fuel-gauge.md#implemented-host-contract)
- [Fuel gauge validation](reports/fuel-gauge-proof.md#validation)

- [The Pager's own program: start, ownership, turning off](architecture/native-pager-runtime.md#implemented-contract)
- [Power monitor contract](architecture/power-monitor.md#implemented-host-contract)
- [Power monitor evidence](reports/power-monitor-proof.md#validation)

- [Flagship app, input and board integration](architecture/pager-integration.md#implemented-host-contract)
- [Integrated validation and remaining gates](reports/pager-integration-proof.md#validation)

- [Energy Saver architecture and screen-off behavior](architecture/energy-saver.md#implemented-host-contract)
- [Energy Saver regression evidence](reports/energy-saver-proof.md#validation)

- [Pager I/O integration](architecture/pager-io-integration.md#implemented-host-contract)
- [Pager I/O proof](reports/pager-io-integration-proof.md#validation)

- [SD-first state and preferences](architecture/sd-first-state.md#product-directive)
- [SD-first validation](reports/sd-first-state-proof.md#validation)

- [SD workspace and initialization](architecture/sd-workspace.md#implemented-host-contract)
- [Workspace validation](reports/sd-workspace-proof.md#validation)

- [Workspace UI and media lease](architecture/workspace-ui-media-lease.md#implemented-host-contract)
- [Workspace UI validation](reports/workspace-ui-media-lease-proof.md#validation)

- [journal-transaction](architecture/journal-transaction.md#implemented-contract)

- [journal-transaction-proof](reports/journal-transaction-proof.md#validation)

- [Eight-report intake, evidence review and recursive handoff](research/eight-report-intake.md#inventory-and-intake-status)

- [Research-enabled handoff validation](reports/research-handoff-proof.md#validation)

- [Original research inventory](research/originals-manifest.md#exact-byte-inventory)
- [Integrated specification](research/integrated-engineering.md#claim-and-disposition-matrix)
- [Research integration evidence](reports/research-integration-proof.md#validation)

- [Native migration decisions](research/native-migration-decisions.md#decision-dispositions)
- [Native migration validation](reports/native-migration-proof.md#validation)

- [Distributed research coverage](research/distributed-research-map.md#coverage-registry)
- [Native bus/media and distributed-memory evidence](reports/distributed-research-native-bus-proof.md#validation)

- [Owner continuity protocol](research/owner-continuity-protocol.md#1-mandatory-startup-and-authority)
- [Research section coverage ledger](research/section-coverage-ledger.md#section-registry)
- [Section audit and raw SD implementation](reports/section-audit-raw-sd-proof.md#validation)

- [Guarded SDSPI session evidence](reports/sd-session-proof.md#validation)

- [Offline SD ownership and expander observation evidence](reports/offline-sd-owner-proof.md#implemented-contracts)

- [Prepared SD platform and trusted focus proof](reports/prepared-sd-focus-proof.md#implemented-contracts)

- [Cross-network inbox browse and reply proof](reports/inbox-browse-proof.md#implemented-contracts)

- [Sender scope and loaded archive search evidence](reports/sender-scope-archive-proof.md#implemented-contracts)

- [Standalone contact editor proof](reports/contact-editor-proof.md#implemented-contracts)

- [Exact execution log inventory](reports/evidence/README.md#exact-log-inventory)

- [RX saturation and independent notification proof](reports/rx-saturation-proof.md#implemented-contracts)

- [Mute cancellation and alert policy evidence](reports/mute-cancellation-proof.md#implemented-contracts)

- [TX backpressure and queued outbox](reports/tx-backpressure-outbox-proof.md#validation)

- [Website complete-file preflight and private admin](reports/flash-admin-proof.md#validation)

- [Private signed candidate review](reports/signed-candidate-review-proof.md#validation)

- [One-file private candidate workflow](reports/candidate-bundle-proof.md#validation)
- [SD release recovery proof](reports/sd-release-recovery-proof.md#validation)

- [FAT32 read-only candidate evidence](reports/fat32-candidate-proof.md#validation)

- [Mounted VFS recovery evidence](reports/mounted-vfs-recovery-proof.md#validation)

- [Hardware intake exact originals](research/hardware-originals-manifest.md#exact-byte-inventory)
- [Hardware section ledger](research/hardware-section-ledger.md#section-registry)
- [Hardware intake and pin contract proof](reports/hardware-intake-pin-contract-proof.md#validation)

- [Mounted VFS commit verification and fault injection](reports/vfs-commit-verification-proof.md#validation)

- [Native keyboard FIFO candidate](reports/native-keyboard-fifo-proof.md#validation)

- [Distributed hardware memory proof](reports/distributed-hardware-memory-proof.md#implemented-contract).

- [Distributed engineering memory proof](reports/distributed-engineering-memory-proof.md#implemented-contract)

- [Regional radio admission and H10 evidence](reports/regional-admission-proof.md#scope-and-authority)

- [Synthetic airtime window and authorization continuity](reports/airtime-window-proof.md#implemented-contract)

- [Two-slot SD journal continuity proof](reports/two-slot-continuity-proof.md#implemented-contract)

- [Local countdown runtime proof](reports/countdown-runtime-proof.md#implemented-contract)

- [Automated verification proof](reports/automated-verification-proof.md#implemented-contract)

- [Storage lease continuity and parser mutation proof](reports/storage-mutation-proof.md#implemented-contract)

- [Messaging lifecycle proof](reports/messaging-lifecycle-proof.md#implemented-contract)

- [Audio release uncertainty proof](reports/audio-release-proof.md#implemented-contract)

- [Native local clock proof](reports/native-clock-proof.md#implemented-contract)

- [Bounded power sampling and native I2C adapter proof](reports/bounded-power-poll-proof.md#implemented-contract)

- [Power observation completion proof](reports/power-completion-proof.md#implemented-contract)

- [Rotary quadrature candidate](reports/rotary-quadrature-proof.md#implemented-contract)

- [Rotary pushbutton debounce candidate](reports/button-debounce-proof.md#implemented-contract)

- [Rotary continuity candidate](reports/rotary-continuity-proof.md#implemented-contract)
- [Returned independent reports and owner strategies](research/returned-reports-integration.md#focused-owner-routes)

- [Composer byte-budget and SDK acquisition proof](reports/composer-byte-budget-proof.md#implemented-contract)

- [Outbox last-attempt visibility proof](reports/outbox-attempt-proof.md#implemented-contract)


- [Version alignment and continuation guard](reports/version-alignment-proof.md#implemented-contract)

- [Bounded-text normalization proof](reports/fixed-text-tail-proof.md#implemented-contract)

- [Fixed-text view boundary proof](reports/fixed-text-view-proof.md#implemented-contract)

- [Workspace field boundary proof](reports/workspace-field-boundary-proof.md#implemented-contract)

- [Workspace encode parity proof](reports/workspace-encode-parity-proof.md#implemented-contract)

- [Slot-state uncertainty proof](reports/slot-state-uncertainty-proof.md#implemented-contract)

- [Workspace lifecycle milestone](reports/workspace-lifecycle-proof.md#implemented-contract)

- [Network controls milestone](reports/network-controls-proof.md#implemented-contract)

- [Mounted host persistence workflow](reports/mounted-directory-workflow-proof.md#implemented-contract)

- [Offline wire-envelope and synthetic admission foundation](reports/wire-envelope-proof.md#implemented-contract)

- [MeshCore group and local scheduler milestone](reports/mc-group-scheduler-proof.md#implemented-contract)

- [Invention and recursive engineering — methodological source and practical routes](research/invention-and-recursive-engineering.md#source-and-disposition)

- [Typed ingress provenance milestone](reports/typed-ingress-provenance-proof.md#implemented-contract)

- [Native repeat-build checkpoint](reports/native-repeat-build-workflow-proof.md#implemented-contract)

- [Storage worker and schema compatibility milestone](reports/storage-worker-and-schema-proof.md#implemented-contract)

- [Ticketed storage task handoff](reports/storage-task-handoff-proof.md#implemented-contract)

- [Exact baseline revalidation](reports/storage-baseline-revalidation-proof.md#implemented-contract)

- [Offline archive shelf](reports/offline-archive-shelf-proof.md#implemented-contract)

- [Archive browser workflow](reports/archive-browser-workflow-proof.md#implemented-contract)

- [Archive task and streaming capture](reports/archive-task-streaming-proof.md#implemented-contract)

- [Reviewed archive seal and shared task](reports/archive-seal-task-proof.md#implemented-contract)

- [Direct fixture and shared dispatch](reports/direct-fixture-shared-dispatch-proof.md#implemented-contract)

- [Outgoing fixture ID custody](reports/outgoing-fixture-id-custody-proof.md#implemented-contract)

- [Checked local fixture dispatch and bound ingress](reports/checked-fixture-dispatch-and-ingress-proof.md#implemented-contract)

- [Native mounted FAT owner candidate](reports/native-mounted-fat-owner-proof.md#implemented-contract)

- [Native journal write-window and non-truncating replacement](reports/native-journal-write-window-proof.md#implemented-contract)

- [Native SDK preflight, repeat recovery and candidate custody](reports/native-preflight-and-candidate-custody-proof.md#implemented-contract)

- [Inbox triage and reviewed local removal](reports/inbox-triage-review-proof.md#implemented-contract)

- [Public native build route](reports/public-native-build-route-proof.md#implemented-contract)

- [Public source review candidate](reports/public-source-review-proof.md#implemented-contract)

- [Draft continuity and reviewed discard](reports/draft-continuity-proof.md#implemented-contract)

- [Native diagnostic resource budget and shared presentation scratch](reports/native-resource-budget-proof.md#implemented-contract)

- [Receipt-bound native stack reports](reports/native-stack-receipt-proof.md#implemented-contract)

- [Bounded logical display strip presentation](reports/display-strip-proof.md#implemented-contract)

- [Shared-bus display admission](reports/display-bus-admission-proof.md#implemented-contract)

- [Detached native panel transport](reports/native-panel-transport-proof.md#implemented-contract)

- [Website redesign and deployment identity](reports/website-deployment-identity-proof.md#implemented-contract): prominent shared version, exact manifest, recorded simulator tour, linked manual sections, served HTTP version and asset checks.

- [Public project root documentation and onboarding](reports/public-project-onboarding-proof.md#implemented-contract)

- [Guided practice and served-content verification](reports/guided-practice-and-served-content-proof.md#implemented-contract)

- [Offline field guide](reports/offline-field-guide-proof.md#implemented-contract)

- [Deployment identity workstation](reports/deployment-identity-workstation-proof.md#implemented-contract)

- [Reviewed queued-message return to draft](reports/queued-draft-return-proof.md#implemented-contract)

- [Reviewed read-match inbox cleanup](reports/inbox-read-cleanup-proof.md#implemented-contract)

- [Native build integration review and readiness workshop](reports/native-build-integration-review-proof.md#implemented-contract)

- [Owner-supplied branding and compact embedded mark](reports/owner-brand-assets-proof.md#implemented-contract)

- [Transparent brand compositing](reports/transparent-brand-compositing-proof.md#implemented-contract)

- [Public page routing and deployment verification](reports/public-route-alias-proof.md#validation)

- [Reviewed sender capture and local label search](reports/contact-capture-label-search-proof.md#implemented-contract)

- [Linked sender history navigation](reports/sender-history-navigation-proof.md#implemented-contract)

- [Contact search and retained conversation](reports/contact-conversation-proof.md#implemented-contract)

- [Reviewed conversation draft continuity](reports/conversation-draft-continuity-proof.md#implemented-contract)

- [Bounded history and streaming archive search](reports/bounded-history-page-proof.md#implemented-contract)

- [Checked storage publication and terminal media retirement](reports/media-completion-retirement-proof.md#implemented-contract)

- [Bounded record validation and archive verification ownership](reports/bounded-record-validation-proof.md#implemented-contract)

- [December native research originals](research/native-research-intake.md#exact-original-inventory)
- [December native research reconciliation](research/native-research-reconciliation.md#critical-findings)
- [Checked presentation and native keyboard completion](reports/checked-presentation-keyboard-proof.md#implemented-contract)

- [Checked native SPI completion and display concealment](reports/checked-spi-completion-proof.md#implemented-contract)

- [Checked LR1121 read-only identification](reports/lr1121-identification-proof.md#implemented-contract)

- [Source-preview check-in and radio status/error inspection](reports/source-checkin-radio-status-proof.md#implemented-contract)

- [Radio retirement and bounded service handoff](reports/radio-retirement-dispatch-proof.md#implemented-contract)

- [Prepared radio continuity and SPI output custody](reports/prepared-radio-continuity-proof.md#implemented-contract)

- [Prepared display continuity and staged Git quality gate](reports/quality-checkin-proof.md#implemented-contract)

- [Prepared shared I2C observation continuity](reports/prepared-i2c-observations-proof.md#implemented-contract)

- [Bounded local outgoing results and flagship vision](reports/local-tx-results-proof.md#implemented-contract)

- [Outgoing queue hold, reviewed resumption and full product vision](reports/queue-hold-proof.md#implemented-contract)

- [Reception health and alert lifecycle](reports/reception-health-proof.md#implemented-contract)

- [Checked workspace reload](reports/workspace-reload-proof.md#implemented-contract)

- [Reviewed settings reload](reports/settings-reload-review-proof.md#implemented-contract)

- [Selective history management](reports/selective-history-proof.md#implemented-contract)

- [Prepared SD and shared I2C continuity](reports/prepared-sd-i2c-continuity-proof.md#implemented-contract)

- [Shared SPI clock and custody](reports/shared-spi-clock-custody-proof.md#implemented-contract)

- [TX grant continuity](reports/tx-grant-continuity-proof.md#implemented-contract)

- [Storage task return](reports/storage-task-return-proof.md#implemented-contract)

- [Native storage dispatch](reports/native-storage-dispatch-proof.md#implemented-contract)

- [Executor media publication](reports/executor-media-publication-proof.md#implemented-contract)

- [Idle storage custody](reports/idle-storage-custody-proof.md#implemented-contract)

- [Compile-candidate envelope proof](reports/candidate-envelope-proof.md#implemented-contract)

- [Adapter report correlation proof](reports/adapter-report-correlation-proof.md#implemented-contract)

- [Queued public fixture correlation proof](reports/queued-public-fixture-proof.md#implemented-contract)

- [Authenticated workspace candidate proof](reports/authenticated-workspace-proof.md#implemented-contract)

- [Native sealed workspace provider candidate proof](reports/native-sealed-provider-proof.md#implemented-contract)

- [Private native build workshop proof](reports/private-native-workshop-proof.md#implemented-contract)

- [External sealed workspace checkpoint proof](reports/anchored-workspace-proof.md#implemented-contract)

- [Persistent host checkpoint and recovery triage proof](reports/persistent-checkpoint-proof.md#implemented-contract)

- [Native acceptance blocker and real primitive evidence](reports/native-acceptance-blocker-proof.md#implemented-contract)

- [One-time admin diagnostics proof](reports/one-time-admin-diagnostics-proof.md#implemented-contract)

- [Automatic diagnostic access proof](reports/automatic-diagnostics-proof.md#implemented-contract)

- [Private extension and Apache denial proof](reports/private-extension-proof.md#implemented-contract)

- [Site-local diagnostics and HTTP protection proof](reports/site-local-diagnostics-proof.md#implemented-contract)

- [Unified production deployment proof](reports/unified-production-deployment-proof.md#implemented-contract)

- [Hosting registration recovery](reports/hosting-registration-recovery-proof.md#implemented-contract)

- [Diagnostic redemption and deployment identity](reports/diagnostic-redemption-identity-proof.md#implemented-contract)

- [Production quality and deployment acceptance](reports/production-quality-proof.md#implemented-contract)

- [Required deployment layout and interpreter generation](reports/deployment-generation-proof.md#implemented-contract)

- [Source-only application generation](reports/source-generation-execution-proof.md#implemented-contract)

- [Network-scoped message triage](reports/network-triage-proof.md#implemented-contract)

- [Contextual conversation editing](reports/contextual-reply-proof.md#implemented-contract)

- [Same-host build compatibility](reports/same-host-build-probe-proof.md#implemented-contract)

- [Owner onboarding and HTTPS navigation](reports/admin-access-https-proof.md#implemented-contract)

- [Canonical administration redirects](reports/admin-canonical-routing-proof.md#implemented-contract)

- [Private-file owner sessions and active hosting diagnostics](reports/private-owner-session-proof.md#implemented-contract)

- [Deployment repair guidance](reports/deployment-repair-guidance-proof.md#implemented-contract)

- [Automatic owner access](reports/automatic-owner-access-proof.md#implemented-contract)

- [Automatic delegated access](reports/automatic-delegated-access-proof.md#implemented-contract)

- [Hosting panel prerequisites](reports/hosting-panel-prerequisites-proof.md#implemented-contract)
- [Owner-returned v169 hosting evidence](reports/v169-live-hosting-acceptance.md)

- [v172 verification refresh](reports/v172-verification-refresh.md#current-evidence)

- [v172 bring-up version contract](reports/v172-bringup-version-contract.md#current-evidence)

- [v179 hosting correction and owner evidence](reports/v179-host-ninja-membership.md#current-evidence)

- [v189 candidate and linkage review](reports/v189-candidate-linkage-review.md#implemented-contract): exact historical completion continuity, bounded original ELF review; owner result in v190 report.

- [v190 native security assurance](reports/v190-native-security-assurance.md#implemented-contract): owner-returned alias review, qualified record entropy lease, expanded probe and separate current-build continuity.

- [v191 scoped vault custody](reports/v191-vault-custody.md#implemented-contract): derived-record key lease, checked session checkpoint and separate compile slot.

- [Unpublished native custody batch](reports/unpublished-native-custody-batch.md#implemented-contract): shared checkpoint codec, native NVS/RNG/HMAC candidates, connected journal, offline recovery triage, reviewed board commissioning and terminal-free release/preflight; local-only.

- [MeshCore messaging (v0.1.232)](architecture/meshcore.md#files): built-in MeshCore companion on the same LoRa radio, one network at a time; Ed25519 checked against MeshCore's own library; host and target-build evidence only.
