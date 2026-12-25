"""Public, curated capability evidence; never an installation authorization."""
from dataclasses import dataclass


@dataclass(frozen=True)
class Capability:
    id: str
    title: str
    maturity: str
    evidence: str
    next_step: str
    guide: str
    contribution: str


# Maturity describes the available evidence, not percent completion or priority.
CAPABILITIES = (
    Capability('messaging', 'Messaging and inbox', 'host-tested',
               'Fixed-recipient contextual drafts and checked return to source, independent network-scoped message triage, bounded queues with reviewed application TX hold/resume across both networks with both grant epochs and post-submission authorization revalidation (not radio silence), last 16 terminal session results with metadata-only read-only browsing, per-ID busy deferral counts and opt-in synthetic adapter response/negative/timeout correlation plus an explicit host public Meshtastic queued wire-fixture workflow with authenticated test routing, replay checks and simulated expiry (not RF, production trust or delivery proof), exact reviewed return of queued messages to RAM drafts, local unread state, reviewed sender-to-contact capture, network-qualified label search and exact-sender navigation between inbox and loaded history, reviewed contact-to-conversation navigation, contact search, blank draft creation and reviewed reopening of an exact matching saved conversation draft, reviewed selective inbox-to-history copy and single-history removal, reviewed read-match cleanup and single inbox removal and RAM draft pause/resume in the host simulator; no RF delivery.',
               'Integrate real adapters and validate on target.', '/docs/messaging', 'Exercise manual scenarios and report reproducible host bugs.'),
    Capability('controls', 'Display, input and alerts', 'host-tested',
               'Logical display, four-scanline bounded pixel updates with shared-bus deferral, detached ST7796-family transport SDK-double tested, including per-phase grant/clock checks and queued SPI completion, prepared display continuity and checked light-on/brightness ownership, reusable frame buffer, shared prepared I2C continuity for keyboard, battery observations and SD detect, input, countdown, Saver and screen-off service, per-network decoded RX outcome accounting and alert-queue lifecycle diagnostics; no physical timing or sound proof.',
               'Verify target panel geometry, command/CS/DC and polling latency; bind and measure physical display, keyboard, shared I2C power observations, audio and wake.', '/docs/controls', 'Review accessible workflows and host interaction regressions.'),
    Capability('sound', 'Sounds, vibration and Pager typing', 'host-tested',
               'From v0.1.246: chimes for messages, pairing codes, channels and the countdown on both devices, vibration on the '
               'Pager, volume and vibration kept over a restart, and every symbol and capital on the Pager keyboard. The ES8311 '
               'register sequence equals the one of LilyGO\'s own driver from 2000 simulated starting states; every failed '
               'transfer leaves amplifier and motor off. Not heard, felt or typed on a device yet.',
               'Owner hardware test: hear each chime, feel the vibration, type the printed symbols.', '/docs/device#sounds',
               'Send a device report: which chimes you heard, how loud, and whether a symbol differs from the key.'),
    Capability('private-networks', 'Private networks and proven deliveries', 'host-tested',
               'From v0.1.247: a private Meshtastic network with the usual AES-CTR or with tamper protection (AES-CCM, the '
               'same bytes as Meshtastic 2.8.1 and newer), invitations that carry its key only over the paired Bluetooth link or '
               'sealed for one person, and green marks only for receipts nobody else could have made. Whole simulated devices '
               'pair, invite, join, leave and write over LoRa with Bluetooth off. Not tried on a device yet.',
               'Owner hardware test: LoRa with Bluetooth off on both devices, then an invitation.', '/docs/private-networks',
               'Send a device report: whether messages arrive over LoRa alone, and which mark you see.'),
    Capability('storage', 'Storage and backups', 'host-tested',
               'SD-surrogate journals and archives use synthetic data; isolated authenticated workspace envelope shared with native Mbed TLS candidate (host API double, no target runtime validation) with exact ciphertext baseline, verified save worker, explicit create/open and ciphertext backup domain; opt-in exact ciphertext-pair checkpoint contract with synthetic external witness and private persistent POSIX host fixture, checked advance and offline fingerprint triage; no production keys, migration or durable rollback protection; persistent host executor with exact ticket return and enforced collection before publication; detached FreeRTOS notification dispatch with exact role handles, occupied-slot retry and stale-ticket rejection and executor-owned media verification with a continuous custody epoch are SDK-double tested; unknown custody denies native dispatch; idle custody guard and direct bound-session/FAT checks retire stale storage without coordinator media I/O (SDK doubles); history capacity/loss indicators and bounded streaming shelf page search are host-tested; bounded canonical record validation before restore, reduced archive decoder/worker stack, checked publication, explicit clean-RAM offline workspace reload, reviewed settings reload with stale-context cancellation and terminal media-loss retirement are host-tested; detached native FAT ownership and dual SD/I2C preparation checks at each detect read are SDK-double tested; late owner loss retires storage before publication; shared SPI rejects unknown time, offline SD lifecycle checks clock custody, raw read rechecks authority and failed FAT authorization distinguishes clean refusal from lost custody.',
               'Validate target FatFs ABI, electrical ownership and authenticated persistence.', '/docs/storage', 'Review journal tests and recovery documentation using synthetic data.'),
    Capability('native-build', 'Native build (G0)', 'compile-only',
               'Owner-reported v192 ESP32-S3 repeat compilation and offline inspection produced a private candidate pending review. The workflow includes receipt-bound six-unit stack report checks. No hardware boot or release approval.',
               'Review saved v192 receipts and independent builder evidence.', '/build-readiness', 'Review the compile-only evidence and hardware acceptance plan.'),
    Capability('board', 'Board bootstrap (G1)', 'unvalidated',
               'Experimental builds start and run on the owner\'s Pager LR1121 and on one T-Deck Plus, seen since v0.1.202. Formal bring-up, charging and recovery tests have not been done.',
               'Review power rails, charger, pin/IRQ ownership and recovery before any authorized boot.', '/devices', 'Identify board variants and review hardware documentation; do not flash.'),
    Capability('radio', 'Native mesh interoperability', 'unvalidated',
               'v0.1.215 Pager LR1121, from v0.1.216 the T-Deck Plus SX1262 and from v0.1.217 the Pager SX1262 (sub-GHz, chip found at first start) join one Meshtastic channel: region frequency slots, modem presets, channel '
               'hash and AES-CTR channel encryption match Meshtastic values (906.875 MHz US Long Fast, 869.525 MHz '
               'EU 868, channel hash 8; protobuf bytes checked against the official Meshtastic classes); direct '
               'messages with acknowledgement, channel messages and node info; client-mute role, hourly duty-cycle '
               'limit, listen-before-talk. Host-tested with simulated radios and target builds; the LR1121 and SX1262 '
               'drivers and over-the-air interoperability are untested on hardware. From v0.1.232 the same radios can run MeshCore '
               'instead (one network at a time): signed adverts, private messages with acknowledgements and learned routes, and the '
               'Public channel, host-tested against MeshCore\'s own Ed25519 library and golden packets; untested on air. NFC join tags (ST25R3916, NTAG21x) are experimental.',
               'Owner hardware test: two devices, then a stock Meshtastic node and a MeshCore companion; measure range and airtime.', '/join',
               'Test a Pager or T-Deck Plus with a Meshtastic node on the same channel and file a device report with the boot log.'),
    Capability('security', 'Production identity and private storage', 'unvalidated',
               'Host public-fixture cryptography, synthetic vault tests and isolated authenticated workspace research using OpenSSL 3 and Mbed TLS candidate (API-double tested only) are not production trust; normal simulator storage remains plaintext.',
               'Compile the actual provider, measure resources, vet entropy and production key custody, rollback and recovery.', '/docs/storage', 'Review security design without posting secrets or exploit details.'),
    Capability('portal', 'Website and local verification', 'host-tested',
               'Read-only WSGI preview, recorded simulator tour and lessons, self-contained offline field guide, linked manual topics, exact package fingerprint, local file/plan and deployment checks; deployment and browser validation separate.',
               'Compare served version and fingerprint with the website ZIP; check live accessibility and manual examples.', '/deployment', 'Report version mismatches, broken instructions, keyboard or browser issues.'),
    Capability('release', 'Firmware installation', 'locked',
               'No approved public firmware or compatible release artifact.',
               'Require G0/G1, physical and recovery evidence and explicit release approval.', '/install', 'Review safety and recovery documentation; do not bypass the installer.'),
)

MATURITY_LABELS = {'host-tested': 'Host tested', 'compile-only': 'Compile only · review pending',
                   'unvalidated': 'Not physically / production validated', 'locked': 'Locked'}
