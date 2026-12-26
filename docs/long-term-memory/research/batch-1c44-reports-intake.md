# Research batch MRR-1c44de4c: report intake (A01-A10)

Ten reports returned on 2026-12-20 for batch `MRR-1c44de4c-c5d2-4ccc-814e-93a9b7f6907a` (requested 2026-12-20, baseline Meshable OS v0.1.222), ingested 2026-12-21 under UAIX Ingest Report Result(s), action integrate-accepted. UAIX guidance was retrieved live: `ingest-report-results.txt` SHA-256 `af60c92a1df20be99c98d7dc43a87339fec942176470b282d9c3273d951922eb` (matches the pin), server-rendered selection valid, contract 1.4.0; fallback not used. Report claims are evidence, not authority. Recording is not adoption; only the rows marked verified or implemented below changed anything.

## Inventory

Originals are preserved byte for byte in [raw-batch-1c44](raw-batch-1c44/) (UTF-8, LF, no BOM; checked by `tools/batch_research.py`). Each carries the batch ID and its `Axx-S01` to `Axx-S13` sections. Inline PNG figures were not reviewed. Rights: commissioned by the owner for this public project; kept with the public memory like earlier report batches.

| ID | Original | Bytes | Inline figures | SHA-256 |
|---|---|---|---|---|
| A01 | Meshtastic_AEAD_Channel_Encryption_Specification.md | 703375 | 3 | `4e2fe84a7f43d8591f1e43cdf9d0e72603087b7d6b961edcff25752e6fbac5a7` |
| A02 | Meshtastic_PKI__ACKs__and_Signatures.md | 1000781 | 4 | `26c51a03686c8e4fea93d9b380c26860fa4fb9fa179350a2ad89f5cff3296d9c` |
| A03 | MeshCore_Wire_Protocol_Specification.md | 906636 | 4 | `765d8f5087aeafc22bb46f841dc379b7fc237545ce268ccce252868724ca6dc0` |
| A04 | MeshCore_Network_Operations_and_Interoperability.md | 455800 | 3 | `731c4ab94b4c7fb908e8eb02a7f89a47e57ffb3edfe3984505b5b57187e159e2` |
| A05 | Meshtastic_Flooding_and_Routing_Rules.md | 621548 | 3 | `367f1c621315a285d630e3f86254c12ee37f3ea1600f231b1d380fea13829906` |
| A06 | Meshable_Owner_Field-Test_Protocol.md | 664620 | 3 | `a03aed429dbd10a8e48dfecc59c30dbc1ffe7952ccbefcac1dbecfee740b6bf6` |
| A07 | LILYGO_Keyboard_Chords_and_Ergonomics.md | 740806 | 4 | `ec692fa5ccbf0d24803eeb71aa36a800366d8b2a5e5d5e1023f9fa67a14fe66a` |
| A08 | ESP32-S3_Cryptography_and_Key_Storage.md | 816193 | 4 | `7410456feee28ace2b39c8d695ec5eaac346e17fe815a31ab3fd7708e15a3872` |
| A09 | Web_Installer_Keep-Data_Safety.md | 650072 | 4 | `90119a8df96a287003082a63720feb479aeea9db927afba249124106afe93f74` |
| A10 | LoRa_Regional_Regulatory_Compliance.md | 589951 | 3 | `3f5299a5df5eefa7898334d92945d8e9c097748fd0d8910eb41f83c6199abf4e` |

## Reading coverage

Text without figures is 99 to 163 KB per report (about 1.3 MB in all), more than one session can read. Read in full: every `Axx-S01` executive assessment and every row of every `Axx-S13` integration map (124 findings: A01 11, A02 11, A03 13, A04 13, A05 14, A06 10, A07 12, A08 14, A09 12, A10 14). Read in part through targeted extraction: none beyond the maps. Not read: sections S02 to S12 in full, inline figures. Review copies used for reading were text derivatives with figures replaced by a marker (not stored). Any later decision that depends on a section not read must read it first.

## Primary-source checks

The receiving agent fetched primary sources on 2026-12-21: meshtastic/firmware develop 0144c00a4dd8 (`git ls-remote`) and meshtastic/protobufs master 5aea52024471: `src/mesh/RadioInterface.cpp`, `RadioInterface.h`, `Router.cpp`, `CryptoEngine.cpp`, `CryptoEngine.h`, `Channels.cpp`, `FloodingRouter.cpp`, `NextHopRouter.cpp`, `NodeDB.h`, and `meshtastic/mesh.proto`. Results:

- Legacy DMs: `Router.cpp` 1181-1183 refuses a channel-encrypted `TEXT_MESSAGE_APP` addressed to us unless `owner.is_licensed` ("Rejecting legacy DM"); 1508-1511 refuses to send a DM without the destination key (`PKI_SEND_FAIL_PUBLIC_KEY`). Confirms A02-F003.
- Relay timing: `RadioInterface.h` 117-120 `CWmin = 3`, `CWmax = 8`; `getCWsize` = `map(snr, -20, 10, CWmin, CWmax)`; non-router `delay = (2 * CWmax * slotTimeMsec) + random(0, pow_of_2(CWsize)) * slotTimeMsec`; `computeSlotTimeMsec` = `max(2.25, cad + 0.5) * (2^sf / bw) + 7.6` (sub-GHz), `(cad + (2*sf + 3)/32) * symbol + 7.6` (2.4 GHz). Confirms A05-F001/F002.
- Relay byte and next hop: `NodeDB.h` 479 `getLastByteOfNodeNum` maps 0x00 to 0xFF; `NextHopRouter.cpp` 72-75 relays set `relay_node` to ours and `next_hop` to `NO_NEXT_HOP_PREFERENCE`. Confirms A05-F007/F008.
- AEAD channels: `CryptoEngine.cpp` 580-619 and 680-700, `CryptoEngine.h` 152-155, `Channels.cpp` 54-58: AES-CCM with the channel PSK, 13-byte nonce `LE32(id) | 0 | LE32(from) | 0`, AAD `LE32(from) | LE32(to)`, 12-byte tag after the ciphertext, channel hash XOR 0xAE. Confirms A01-F001/F002/F003/F005 and resolves A01-F004 (blocked in the report).
- ACK proof: `mesh.proto` 1255-1282 and `CryptoEngine.cpp` 356-382: `ack_proof = HMAC-SHA256(shared_key, "ack" | LE32(ack.from) | LE32(ack.to) | LE32(request_id) | routing)[0..8)`, field 4, advisory. Confirms A02-F001/F002.
- Licensed operation: `Channels.cpp` 135-160 `ensureLicensedOperation` zeroes channel PSKs. Confirms A10-F010.

Not checked by the receiver: MeshCore (A03, A04), keyboard hardware (A07), ESP32-S3 benchmarks and ESP-IDF statements (A08), esptool-js and NVS (A09), regulations (A10 apart from F010), field procedures (A06). Those findings stay recorded, not adopted.

## Changes made from verified findings (v0.1.223)

- Relays: stock slot time and client delay (A05-F001/F002), relay byte 0x00 to 0xFF (A05-F007), `next_hop` cleared when relaying (A05-F008).
- PKI: no channel-key fallback for direct texts; a channel-encrypted text to us is refused (A02-F003); learned keys persist across restarts in NVS `meshpeers` (A02-F006 partly); keyless peers are evicted before keyed ones.
- Licensed (amateur) regions: no channel key, no PKI, no relaying (A10-F007/F008/F010).

## Finding dispositions

### A01

| Finding | Report summary (truncated, report wording) | Report disposition | Receiver disposition | Owner |
|---|---|---|---|---|
| A01-F001 | An AEAD channel packet keeps the unencrypted 16-byte Meshtastic LoRa header and appends a 12-byte AES-CCM tag immediately after ciphertext with 0 extr | accepted only with proof | verified (meshtastic/firmware develop 0144c00a4dd8 CryptoEngine.cpp 588-603: ciphertext then 12-byte tag, no extra nonce); implementation pending | meshtastic-lora-and-join |
| A01-F002 | AEAD channel AES-CCM reuses Meshtastic's hostap aes-ccm.cpp (L = 2, 13-byte nonce) fed by CryptoEngine::initNonce(fromNode, packetId, 0), yielding 1 | accepted only with proof | verified (CryptoEngine.cpp 680-700 initNonce: id LE, extra 0, from LE, 13 bytes for CCM); implementation pending | meshtastic-lora-and-join |
| A01-F003 | AEAD channels use expanded channel PSKs directly with no KDF (16 B -> true AES-128-CCM, 32 B -> AES-256-CCM); Channels::fixupChannel() clears use | verified fact | verified (CryptoEngine.cpp 588-596 PSK used directly; Channels.cpp 85-89 clears use_aead without PSK) | meshtastic-lora-and-join |
| A01-F004 | AEAD channel CCM binds 8 bytes of Associated Authenticated Data covering sender (from) and destination (to) node numbers while excluding mutable hop/r | blocked | verified by receiver, resolving the report's blocked gap: AAD = LE32(from) | LE32(to) (CryptoEngine.cpp 580-585, CryptoEngine.h 152-155) | meshtastic-lora-and-join |
| A01-F005 | AEAD channels are configured via ChannelSettings.use_aead = 8 (bool, default false, channel.proto), distinguished on air by XORing the 1-byte channe | verified fact | verified (Channels.cpp 54-58: hash ^= 0xAE when use_aead) | meshtastic-lora-and-join |
| A01-F006 | use_aead travels automatically inside ChannelSet.settings in standard Meshtastic https://meshtastic.org/e/#... URLs, QR codes, and NFC tags (but is | recommended | recorded: report claim, not independently verified by the receiver; not adopted | meshtastic-lora-and-join |
| A01-F007 | Unkeyed, legacy, and non-AEAD nodes transparently relay AEAD packets by modifying only clear header fields (hop_limit, relay_node, next_hop) in ALL | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | meshtastic-lora-and-join |
| A01-F008 | Channel AEAD differs from PKI DM AES-256-CCM (12 B tag + 0 B extraNonce + 8 B AAD vs. 8 B tag + 4 B extraNonce + 0 B AAD), coexists with channel-e | accepted only with proof | verified (PKI 8-byte tag + extra nonce + no AAD vs AEAD 12-byte tag + from/to AAD) | meshtastic-lora-and-join |
| A01-F009 | AEAD shipped first in firmware v2.8.1.8e6a88d / protobufs v2.8.1 (2026-10-01) from PR #9749 (d05fbec, 2026-09-14), remains Alpha-only as of Dec 2026 | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | meshtastic-lora-and-join |
| A01-F010 | AEAD channels stop unauthenticated outsider tampering and destination rewriting, but do NOT prevent PSK-insider spoofing, replay attacks, delivery den | recommended | recorded: report claim, not independently verified by the receiver; not adopted | meshtastic-lora-and-join |
| A01-F011 | Clean-room FIPS-197 + hostap RFC 3610 (L = 2, M = 12) execution passed FIPS-197 C.1/C.3, RFC 3610 Vectors #1/#4, and Channels.cpp hash tests, yie | accepted only with proof | recorded: report claim, not independently verified by the receiver; not adopted | meshtastic-lora-and-join |

### A02

| Finding | Report summary (truncated, report wording) | Report disposition | Receiver disposition | Owner |
|---|---|---|---|---|
| A02-F001 | Firmware 2.8.1+ computes Routing.ack_proof (field 4, 8 bytes, 10 B on wire 0x22 0x08 <8B>) as HMAC-SHA256(shared_key, "ack"  | verified fact | verified (meshtastic/protobufs master 5aea52024471 mesh.proto 1255-1282; meshtastic/firmware develop 0144c00a4dd8 CryptoEngine.cpp 356-382 ackProofCompute uses the ack packet from/to); implementation pending | meshtastic-lora-and-join |
| A02-F002 | Routing.ack_proof is strictly advisory on 2.8.1+ senders: verified against the intended recipient's key into local-only MeshPacket.ack_proof_status | verified fact | verified (mesh.proto AckProofStatus: "Reported, never enforced") | meshtastic-lora-and-join |
| A02-F003 | Stock firmware 2.7.15+ (CVE-2025-53627) unconditionally rejects incoming channel-encrypted TEXT_MESSAGE_APP DMs when !owner.is_licensed (Rejecting | verified fact | verified (Router.cpp 1181-1183 "Rejecting legacy DM" unless owner.is_licensed; 1508-1511 refuse legacy DM, PKI_SEND_FAIL_PUBLIC_KEY); implemented v0.1.223 | meshtastic-lora-and-join |
| A02-F004 | Stock PKI DMs use X25519 -> SHA-256 -> AES-256-CCM (8-byte tag, empty AAD), 13-byte nonce LE32(id)  | verified fact | already represented and oracle-verified in v0.1.222 | meshtastic-lora-and-join |
| A02-F005 | TRACEROUTE_APP, NODEINFO_APP, ROUTING_APP, POSITION_APP, and initial KEY_VERIFICATION_APP stay channel-encrypted on send; 2.8.1+ sends fallback | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | meshtastic-lora-and-join |
| A02-F006 | Stock enforces persistent TOFU pinning across hot + flash warm tiers (keyed entries never displaced by keyless; empty key cannot overwrite since v2.6 | verified fact | partly adopted: learned keys now persist across restarts (v0.1.223, NVS "meshpeers"); stock tiering claims not independently verified | meshtastic-lora-and-join |
| A02-F007 | Stock sets is_unmessagable (User field 9, hidden in DM composers); on NAK 35 sends own NodeInfo (reported ~1 min cooldown) with manual DM retry; rat | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | meshtastic-lora-and-join |
| A02-F008 | Firmware 2.8.1 (replacing revoked 2.8.0) signs non-DM broadcasts (and ham plaintext) with Signal XEdDSA reusing the node's X25519 key pair into 64-byt | accepted only with proof | recorded: report claim, not independently verified by the receiver; not adopted | meshtastic-lora-and-join |
| A02-F009 | Under packet_signature_policy, 2.8.2 (PR #12191) changed default COMPATIBLE mode to stop signing outgoing packets while accepting unsigned traffic; | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | meshtastic-lora-and-join |
| A02-F010 | KEY_VERIFICATION_APP (port 12) runs an optional 4-step interactive security-number exchange (KeyVerification { nonce, hash1, hash2 }; first packet o | recommended | recorded: report claim, not independently verified by the receiver; not adopted | meshtastic-lora-and-join |
| A02-F011 | Before first hardware RF test, Meshable must: (P0) remove 15 s channel DM fallback and fix BLE-dependent RNG entropy (with A08); (P1) move peer keys t | proposed | P0 "remove 15 s channel fallback" implemented v0.1.223; RNG item pending (A08); remaining items proposed | meshtastic-lora-and-join |

### A03

| Finding | Report summary (truncated, report wording) | Report disposition | Receiver disposition | Owner |
|---|---|---|---|---|
| A03-F001 | MeshCore v1 on-air frames use [header (1B: 0bVVPPPPRR)][transport_codes (0 or 4B)][path_length (1B)][path (0..64B)][payload (1..184B)], li | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | architecture (MeshCore) |
| A03-F002 | Since v1.14.0, path_length packs hash_size = (path_len >> 6) + 1 (1/2/3B; mode 3 invalid) and hop_count = path_len & 63 (max 63/32/21 hops) | accepted only with proof | recorded: report claim, not independently verified by the receiver; not adopted | architecture (MeshCore) |
| A03-F003 | MeshCore LoRa PHY requires private sync word 0x12 (0x1424 on SX1262 reg 0x0740; SetLoRaSyncWord(0x12) on LR1121), explicit header, standard IQ, LoRa C | recommended | recorded: report claim, not independently verified by the receiver; not adopted | architecture (MeshCore) |
| A03-F004 | Minimal MeshCore companion profile requires 6 payload types: ADVERT (0x04), TXT_MSG (0x02, TXT_TYPE_PLAIN=0), ACK (0x03), PATH (0x08), GRP_TXT (0x | proposed | recorded: report claim, not independently verified by the receiver; not adopted | architecture (MeshCore) |
| A03-F005 | MeshCore nodes use Ed25519 identities (32B pubkey, 64B orlp expanded prvkey, regenerating if pub[0] is 0x00 or 0xFF), fixed 1-byte dest_hash/src_h | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | architecture (MeshCore) |
| A03-F006 | PAYLOAD_TYPE_ADVERT carries pub_key(32)  | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | architecture (MeshCore) |
| A03-F007 | MeshCore encrypts direct and group payloads with AES-128-ECB (secret[0..15]), zero-padding ONLY non-16B-aligned plaintexts (adding zero bytes on exa | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | architecture (MeshCore) |
| A03-F008 | Built-in Public channel PSK is 8b3387e9c5cdea6ac9e5edbaa115cd72 (izOH6cXN6mrJ5e26oRXNcg==, hash 0x11); hashtag channels use SHA-256("#name")[0..15] | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | architecture (MeshCore) |
| A03-F009 | MeshCore companion clients MUST NOT forward third-party packets (allowPacketForward() == false) and MUST implement the 3-packet flood-then-direct pat | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | architecture (MeshCore) |
| A03-F010 | Packet dedup hashes SHA-256(type  | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | architecture (MeshCore) |
| A03-F011 | Target v1.19.0 (a292187, 2026-12-03) wire parity on PAYLOAD_VER_1: keep 1B default outbound path hashes (v1.14 compat cliff), emit 32/16-sym preambl | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | architecture (MeshCore) |
| A03-F012 | meshcore-dev/MeshCore source and docs/ specifications are under the MIT License (license.txt, Copyright 2025 Scott Powell / rippleradios.com), lib/ed2 | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | architecture (MeshCore) |
| A03-F013 | No official OTA wire test vectors exist in meshcore-dev/MeshCore; four deterministic KAT-verified vectors (signed advert, encrypted DM + 16B padding | accepted only with proof | recorded: report claim, not independently verified by the receiver; not adopted | architecture (MeshCore) |

### A04

| Finding | Report summary (truncated, report wording) | Report disposition | Receiver disposition | Owner |
|---|---|---|---|---|
| A04-F001 | Embed an offline catalog of the 27 regional MeshCore presets from api.meshcore.nz/api/v1/config (20 at 62.5 kHz; 14 specifying 2B or 3B path_hash_si | ? | recorded: report claim, not independently verified by the receiver; not adopted | architecture (MeshCore) |
| A04-F002 | Configure MeshCore LoRa PHY with private sync word 0x12 (0x1424 on SX1262/LR1121), explicit header, hardware CRC enabled (dropping CRC-off RX frames p | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | architecture (MeshCore) |
| A04-F003 | Defer Off-Grid Client Repeat mode until MeshCore standardizes its off-grid preset specification (#3372); if ever implemented, lock relaying exclusive | pending | recorded: report claim, not independently verified by the receiver; not adopted | architecture (MeshCore) |
| A04-F004 | Enforce strict MeshCore endpoint role discipline on handhelds: advertise only as ADV_TYPE_CHAT (0x01), stay silent on boot, transmit adverts only on | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | architecture (MeshCore) |
| A04-F005 | Support mutual contact exchange via passive/manual signed adverts, official meshcore://contact/add?... URIs, and raw signed-advert meshcore://<hex> | recommended | recorded: report claim, not independently verified by the receiver; not adopted | architecture (MeshCore) |
| A04-F006 | Retain and extend https://meshable.org/join#... for NFC tap-to-join MeshCore radio provisioning (no official meshcore:// radio-preset URI exists yet | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | architecture (MeshCore) |
| A04-F007 | Implement MeshCore delivery UX: serialize 1 in-flight DM per contact, flood-discover missing out_path and save paths from PAYLOAD_TYPE_PATH, respon | recommended | recorded: report claim, not independently verified by the receiver; not adopted | architecture (MeshCore) |
| A04-F008 | Enforce third-party wire interoperability invariants: reject Ed25519 keys with pub_key[0] in {0x00, 0xFF} (#1481), enforce UTF-8 name limits (<= | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | architecture (MeshCore) |
| A04-F009 | Target hardware parity notes: LILYGO T-Deck Plus has official Ripple GUI + open-source Community (Companion USB, Repeater) support (GNSS 38400 baud, | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | architecture (MeshCore) |
| A04-F010 | On LR1121 T-LoRa Pager, default to sub-GHz presets (all 27 official presets are sub-GHz; 2.4 GHz is unmerged #2678), switch between LP PA (<= +14 d | accepted only with proof | recorded: report claim, not independently verified by the receiver; not adopted | architecture (MeshCore) |
| A04-F011 | Core MeshCore firmware is MIT-licensed and welcomes third-party interoperable firmware, but "MeshCore" trademarks are actively contested in 2026 (UK00 | recommended | recorded: report claim, not independently verified by the receiver; not adopted | architecture (MeshCore) |
| A04-F012 | Size Meshable's RX packet queue, duplicate filter, and wake budgets for real-world traffic where flood packets (REQ, GRP_TXT, Flood Adverts) consume | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | architecture (MeshCore) |
| A04-F013 | Prioritize ESP32-S3 sleep, display-off-on-background-RX (ui.backlight_on_msgs = 0), BLE duty, and GNSS gating over LoRa TX tuning: a non-repeating | accepted only with proof | recorded: report claim, not independently verified by the receiver; not adopted | architecture (MeshCore) |

### A05

| Finding | Report summary (truncated, report wording) | Report disposition | Receiver disposition | Owner |
|---|---|---|---|---|
| A05-F001 | Stock LoRa slot time is computed dynamically as floor(max(2.25, NUM_SYM_CAD + 0.5) * (2^sf / bw_khz) + 7.6) ms sub-GHz (28 ms on LONG_FAST, 17 | recommended | verified (meshtastic/firmware develop 0144c00a4dd8 RadioInterface.cpp 1595-1609 computeSlotTimeMsec; RadioInterface.h 117-120 CWmin 3 CWmax 8); implemented v0.1.223 (CAD 2 symbols sub-GHz) | meshtastic-lora-and-join |
| A05-F002 | Stock non-router (CLIENT) rebroadcast delay MUST wait a fixed router-clearance offset of 2 * CWmax * slot_time_ms (392 ms at CWmax=7 or 448 ms at | recommended | verified (RadioInterface.cpp 924-939 getTxDelayMsecWeighted: 2*CWmax*slot + random(0, 2^CWsize)*slot for non-routers; getCWsize 884-893 map(snr,-20,10,3,8)); implemented v0.1.223 | meshtastic-lora-and-join |
| A05-F003 | Locally originated packets use channel-utilization-mapped delay getTxDelayMsec() (random(0, 2^CWsize) * slot_time_ms, zero router offset), whereas | verified fact | verified (RadioInterface.cpp 872-880); own-message delay unchanged, pending | meshtastic-lora-and-join |
| A05-F004 | Duplicate cancellation is role- and LoRa-only-dependent (CLIENT cancels, ROUTER/ROUTER_LATE/CLIENT_BASE-favorites do not), keyed by (from, id) with | recommended | recorded: report claim, not independently verified by the receiver; not adopted | meshtastic-lora-and-join |
| A05-F005 | Broadcast packets strip want_ack on air (Router::send()); overhearing any neighbor relay acts as an implicit ACK halting originator retries (NUM_REL | recommended | recorded: report claim, not independently verified by the receiver; not adopted | meshtastic-lora-and-join |
| A05-F006 | Wire flags byte (0x0C) packs hop_limit (bits 0–2, 0x07), want_ack (bit 3, 0x08), via_mqtt (bit 4, 0x10), hop_start (bits 5–7, 0xE0); default 3, ma | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | meshtastic-lora-and-join |
| A05-F007 | Stock getLastByteOfNodeNum(num) maps 0x00 to 0xFF ((num & 0xFF) ? (num & 0xFF) : 0xFF) because 0x00 is reserved for NO_NEXT_HOP_PREFERENCE / NO_RE | recommended | verified (NodeDB.h 479 getLastByteOfNodeNum); implemented v0.1.223 | meshtastic-lora-and-join |
| A05-F008 | In 2.6+ Next-Hop Routing (unicast only), bystanders drop packets with next_hop != 0 && next_hop != last_byte(us); relayers MUST rewrite outgoing | recommended | verified (NextHopRouter.cpp 41, 72-75, 277: relays clear next_hop); implemented v0.1.223 | meshtastic-lora-and-join |
| A05-F009 | Default RebroadcastMode is ALL for CLIENT (and CORE_PORTNUMS_ONLY for ROUTER/ROUTER_LATE in v2.7.20+); BOTH ALL and CORE_PORTNUMS_ONLY relay unde | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | meshtastic-lora-and-join |
| A05-F010 | Stock Router::send() enforces one shared rolling-hour TX duty-cycle gate for all packets (relays can starve own DMs/ACKs), while polite/impolite chann | recommended | recorded: report claim, not independently verified by the receiver; not adopted | meshtastic-lora-and-join |
| A05-F011 | Stock TX queue holds MAX_TX_QUEUE = 16 packets ordered by local MeshPacket.Priority (BACKGROUND=10 < DEFAULT=64 < RELIABLE=70 < RESPONSE=80 < H | proposed | recorded: report claim, not independently verified by the receiver; not adopted | meshtastic-lora-and-join |
| A05-F012 | Stock LBT gates every TX on !busyTx && !isActivelyReceiving() (preamble/header IRQ) followed by hardware LoRa CAD (2 symbols on SX1262; 4 sub-GHz / | accepted only with proof | recorded: report claim, not independently verified by the receiver; not adopted | meshtastic-lora-and-join |
| A05-F013 | Announcing CLIENT_MUTE when relaying is OFF (default) and CLIENT when relaying is ON is the exact stock role match for a battery handheld that relays | recommended | consistent with current behaviour (CLIENT_MUTE, CLIENT when relaying); no change | meshtastic-lora-and-join |
| A05-F014 | Meshtastic 2.8.1–2.8.3 Alpha switches fresh US setups to LONG_TURBO (500 kHz, 17 ms slot) while legacy nodes stay on LONG_FAST (250 kHz, 28 ms slot) | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | meshtastic-lora-and-join |

### A06

| Finding | Report summary (truncated, report wording) | Report disposition | Receiver disposition | Owner |
|---|---|---|---|---|
| A06-F001 | Capture ESP32-S3 USB-Serial/JTAG boot logs (LoRa radio: LR1121 or SX1262) by closing the installer, opening googlechromelabs.github.io/serial-terminal | recommended | recorded: report claim, not independently verified by the receiver; not adopted | operations, test-plan |
| A06-F002 | T-LoRa Pager enters manual download mode via BOOT+RST, shuts down completely only when USB is unplugged, lacks capacitive ST25R3916 card detection (m | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | operations, test-plan |
| A06-F003 | Attach Meshtastic Python CLI (--info, --nodes, --listen --seriallog, --traceroute) to the stock Meshtastic reference node as the wire-level diagn | recommended | recorded: report claim, not independently verified by the receiver; not adopted | operations, test-plan |
| A06-F004 | Run physical hardware validation in three progressive tiers (Tier 0 10-min single device, Tier 1 two devices, Tier 2 three devices/stock node), verify | accepted only with proof | recorded: report claim, not independently verified by the receiver; not adopted | operations, test-plan |
| A06-F005 | Verify LoRa relaying without lab equipment by switching to SHORT_FAST (143 dB budget), reducing stock endpoint TX power to +1 dBm (never 0, which se | recommended | recorded: report claim, not independently verified by the receiver; not adopted | operations, test-plan |
| A06-F006 | Because Meshable v0.1.222 performs header-only relaying without TRACEROUTE_APP payload handling, a stock Traceroute addressed *to* Meshable is expect | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | operations, test-plan |
| A06-F007 | Stock Meshtastic Android (2.7.14–2.8.x) and Apple/iOS (v2.7.25–v2.7.28) display peer PKI readiness via Node Detail Green closed lock + Base64 Public | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | operations, test-plan |
| A06-F008 | Before Tier 2 testing against stock Meshtastic 2.8.x firmware (2.8.1–2.8.3; never revoked 2.8.0), confirm Modem Preset = LONG_FAST (avoiding 2.8 US | pending | recorded: report claim, not independently verified by the receiver; not adopted | operations, test-plan |
| A06-F009 | With Type 2 Tag TLV framing and Well-Known URI prefix 0x04 (https://), NTAG213 (144 B user memory) holds at most 144 total URL characters (118 chars | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | operations, test-plan |
| A06-F010 | Gate every owner field test with five safety/legal/privacy guardrails (attach/unfold band-matched 50-ohm antenna before power/flash/TX—never detach fo | recommended | recorded: report claim, not independently verified by the receiver; not adopted | operations, test-plan |

### A07

| Finding | Report summary (truncated, report wording) | Report disposition | Receiver disposition | Owner |
|---|---|---|---|---|
| A07-F001 | LILYGO documents the T-LoRa Pager bottom-left modifier as "Left orange button" (not "ALT"), uses Space+Key for symbols and CAP+Key for caps, places ` | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | visual-language |
| A07-F002 | T-LoRa Pager TCA8418 sits at I2C 0x34 (SDA=GPIO3, SCL=GPIO2, KB_INT=GPIO6, KB_BACKLIGHT=GPIO46), powered by XL9555 linear index 8 (EXPANDS_KB_EN, | accepted only with proof | recorded: report claim, not independently verified by the receiver; not adopted | visual-language |
| A07-F003 | TCA8418 encodes events as (row*10)+col+1 with Bit 7 press/release (25–40 ms 2-scan detection) and has 0/780 2-key ghosts, but ghosts on 10.93% (1,080 | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | visual-language |
| A07-F004 | LILYGO factory firmware and shipping third-party Pager firmwares (MeshCore, CometMesh, CAIRN, SolarOS) avoid mandatory held ALT+letter commands, relyi | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | visual-language |
| A07-F005 | T-Deck Plus's ESP32-C3 (0x55, polling-only, 1-byte buffer) in default Key Mode sends ASCII on press only with zero key-up events and zero held-ALT vis | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | visual-language |
| A07-F006 | Upstream Keyboard_ESP32C3.ino supports backlight commands 0x01 (duty 0–255) and 0x02 (Alt+B default >30) with a missing-break fallthrough bug at lin | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | visual-language |
| A07-F007 | Meshtastic Base UI solves stock T-Deck Key Mode by using Alt+C (0x0C) as a sequential sticky prefix followed by single letters (m, q, t, g), whereas M | recommended | recorded: report claim, not independently verified by the receiver; not adopted | visual-language |
| A07-F008 | T-LoRa Pager's 106 × 89 mm landscape body yields an estimated 9.0–10.0 mm key pitch and an 81–90 mm span from bottom-left to Enter, making one-handed | recommended | recorded: report claim, not independently verified by the receiver; not adopted | visual-language |
| A07-F009 | Published HCI studies (Lane 2005, Grossman CHI 2007, Lyons CHI 2004) and platform guidelines (BlackBerry 10 p. 58, Nokia Series 40 p. 7, Garmin inRea | recommended | recorded: report claim, not independently verified by the receiver; not adopted | visual-language |
| A07-F010 | ETSI EN 301 549 Clause 5.9 mandates a sequential alternative to any simultaneous multi-key action, Clause 5.6 requires visual plus tactile/audio toggl | recommended | recorded: report claim, not independently verified by the receiver; not adopted | visual-language |
| A07-F011 | Back-on-release is perceptibly slower than Back-on-press: adding human key-hold dwell (76.9 ms keypad mean, 116.2 ms population mean, 150+ ms cautious | recommended | recorded: report claim, not independently verified by the receiver; not adopted | visual-language |
| A07-F012 | To keep key hints understandable to non-technical users, match physical keycap legends verbatim (never show "ALT" for an unlabelled orange key), avoid | recommended | recorded: report claim, not independently verified by the receiver; not adopted | visual-language |

### A08

| Finding | Report summary (truncated, report wording) | Report disposition | Receiver disposition | Owner |
|---|---|---|---|---|
| A08-F001 | ESP32-S3 hardware accelerates AES-128/256 (Typical + DMA, no AES-192, no CCM), SHA-1/SHA-2, RSA/MPI, HMAC, RSA-DS, and XTS-AES, but has no hardware E | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | stack, risk-register |
| A08-F002 | On ESP32-S3 at 240 MHz, vendor CycloneCRYPTO 2.5.0 C X25519 runs in 14–15 ms while wolfSSL 5.8.4 takes 506 ms for 2 mults due to its CVE-2025-12888 Xt | accepted only with proof | recorded: report claim, not independently verified by the receiver; not adopted | stack, risk-register |
| A08-F003 | Hardware SHA-256 on ESP32-S3 at 240 MHz reaches 26.315 vs 2.341 MB/s in bulk (11.2x, CycloneCRYPTO vendor benchmark), but direct mbedtls_sha256 was m | recommended | recorded: report claim, not independently verified by the receiver; not adopted | stack, risk-register |
| A08-F004 | Replace DROM table-based software AES with a hybrid AES backend: ESP-IDF hardware AES (esp_aes / mbedtls_aes, 7.462 vs 1.68 MB/s CTR in vendor bench | recommended | recorded: report claim, not independently verified by the receiver; not adopted | stack, risk-register |
| A08-F005 | Portable TweetNaCl X25519 allocates 0 B heap and 1,304 B of local arrays (fitting alongside the ~3.8 KB host deepest path inside the 8,192 B main tas | accepted only with proof | recorded: report claim, not independently verified by the receiver; not adopted | stack, risk-register |
| A08-F006 | ESP32-S3's 32/64 KB 4-way DCache caches external SPI Flash (DROM) and PSRAM—not internal SRAM (direct 1-cycle CPU bus); default const AES lookup table | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | stack, risk-register |
| A08-F007 | Remote timing over LoRa (559.1 ms airtime + LBT/relay jitter) is implausible; local physical CPA affects ESP32-S3 software AES (IEEE NAECON 2025) an | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | stack, risk-register |
| A08-F008 | Constant-time X25519 on Xtensa requires verifying compiled disassembly for zero compiler-inserted branches (preventing CVE-2025-12888), masking bit 25 | recommended | recorded: report claim, not independently verified by the receiver; not adopted | stack, risk-register |
| A08-F009 | ESP32-S3 esp_random() / esp_fill_random() is guaranteed true-random ONLY while RF (Wi-Fi/BT active, not sleeping) or SAR ADC (bootloader_random_e | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | stack, risk-register |
| A08-F010 | Replace Meshable's Bluetooth-toggling keygen workaround with an early-boot bootloader_random_enable() -> seed software DRBG (mbedtls_ctr_drbg / | recommended | recorded: report claim, not independently verified by the receiver; not adopted | stack, risk-register |
| A08-F011 | Without irreversible eFuse burning or a user-entered secret, neither plain NVS, a separate unencrypted partition, nor derivation from factory chip IDs | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | stack, risk-register |
| A08-F012 | Both ESP-IDF NVS Encryption schemes burn irreversible eFuses: HMAC-based NVS burns 1 HMAC_UP key block (preserves partition table and Keep-Data Web S | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | stack, risk-register |
| A08-F013 | Implement a tiered key-storage model compatible with Keep-Data updates and zero default eFuses: Tier 0 default plain NVS; Tier 1 opt-in zero-eFuse PIN | proposed | recorded: report claim, not independently verified by the receiver; not adopted | stack, risk-register |
| A08-F014 | Mbed TLS 3.6.x (Apache-2.0 OR GPL-2.0-or-later) is already linked by default via NimBLE (CONFIG_BT_NIMBLE_CRYPTO_STACK_MBEDTLS=y), but Mbed TLS 3 | recommended | recorded: report claim, not independently verified by the receiver; not adopted | stack, risk-register |

### A09

| Finding | Report summary (truncated, report wording) | Report disposition | Receiver disposition | Owner |
|---|---|---|---|---|
| A09-F001 | Pin and self-host esptool-js >= 0.7.1, pass exclusively Uint8Array payloads to writeFlash (preventing #266 UTF-8 corruption), and independently veri | recommended | adopted in v0.1.244: esptool-js 0.7.1 is served by the site, pinned by SHA-256; images are passed as Uint8Array and read back by MD5 | operations, risk-register |
| A09-F002 | Call detectFlashSize() explicitly (handling undefined), enforce 4 KiB alignment and strict non-overlap with nvs, pass flashSize/Mode/Freq: "keep" with | recommended | adopted in v0.1.249: `detectFlashSize()` with no answer and under 16 MB refused, images checked against the saved-data partition; "keep" was already passed ([design](../architecture/web-installer.md)) | operations, risk-register |
| A09-F003 | Both T-LoRa Pager and T-Deck Plus use ESP32-S3 native USB-Serial/JTAG (303a:1001); auto-reset fails during sleep/bootloop, post-flash USB disconnect i | verified fact | in use since v0.1.244 (own restart, port that returns); download mode per board on /recovery since v0.1.249 | operations, risk-register |
| A09-F004 | Query GET_SECURITY_INFO (0x14) before any erase/write and hard-block flashing if Flash Encryption (popcount(SPI_BOOT_CRYPT_CNT) % 2 === 1), Secu | recommended | adopted in v0.1.249, for updates and full installs ([design](../architecture/web-installer.md)) | operations, risk-register |
| A09-F005 | Read exact 0xC00 bytes at 0x8000 (avoiding 0x1000 length mismatch), verify 0xEBEB MD5, validate esp_image_header_t (chip_id == 0x0009, revision, | recommended | adopted in v0.1.249 with a change: the chip's own MD5 of the table instead of a read; program name and board from `esp_app_desc_t`; the board also from the chip's built-in memory, which the report did not consider | operations, risk-register |
| A09-F006 | ESP32-S3 bootloader sits at 0x0 (max 0x8000) and ESP-IDF does not support a newer bootloader booting an older IDF app; flash matching bootloader.bin a | recommended | already so: the matching bootloader is always written; there is no second slot | operations, risk-register |
| A09-F007 | NVS page version decrements from 0xFF (v1) to 0xFE (v2, ESP-IDF v3.1–v5.5.6+); remove automatic nvs_flash_erase() on ESP_ERR_NVS_NEW_VERSION_FO | recommended | adopted in v0.1.249: no erase on the way, the user is asked; more room for NVS not adopted (needs a new partition table) | operations, risk-register |
| A09-F008 | Account for ESP-IDF #19212 (reset during nvs_set_blob() can lose both old and new blob values) by never rewriting the X25519 key unnecessarily and | accepted only with proof | partly so: the key is written once when it is made; the browser cannot see a save in progress | operations, risk-register |
| A09-F009 | Mid-write USB unplug leaves single-slot ESP32-S3 unbootable (always recoverable via ROM download mode) while keeping NVS intact if write ranges are di | recommended | adopted in v0.1.249: tested by pulling the cable; the layout sector is no longer rewritten in an update; two slots not adopted | operations, risk-register |
| A09-F010 | As of Dec 2026, Web Serial works in Desktop Chrome 89+, Edge 89+, Opera 75+, ChromeOS 89+, Desktop Firefox 151+ (May 2026; add-on prompt; Enterprise o | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | operations, risk-register |
| A09-F011 | Adopt Meshtastic's explicit button-label shift (Update vs. Erase Flash and Install) and key-backup warning, ESP Web Tools' firmware-identity gating (v | recommended | adopted in v0.1.249: the buttons say Update and keep my data, or Erase everything and install; offered by what is installed | operations, risk-register |
| A09-F012 | Update meshable.org/support (currently saying "Installing new firmware erases contacts, so pair again afterwards") once keep-data is hardware-verified | pending | done in v0.1.249: support, recovery and manual say what stays; whether updates keep data on a device is still to be seen after v228 | operations, risk-register |

### A10

| Finding | Report summary (truncated, report wording) | Report disposition | Receiver disposition | Owner |
|---|---|---|---|---|
| A10-F001 | Meshtastic 2.8.x expands its region table to 34 active regions plus UNSET (removing UA_868, adding EU_866, EU_N_868, ANZ_433, BR_902, KZ_*, PH | recommended | recorded: report claim, not independently verified by the receiver; not adopted | constraints, risk-register |
| A10-F002 | Non-hopping LoRa presets with 6 dB bandwidth below 500 kHz (LONG_FAST 250 kHz, LONG_MODERATE/LONG_SLOW 125 kHz) fail 1 W DTS rules under FCC 47 CFR | recommended | recorded: report claim, not independently verified by the receiver; not adopted | constraints, risk-register |
| A10-F003 | Regions differ between conducted (US, JP), e.r.p. (EU_*, IN, SG_923, CN), and e.i.r.p. (ANZ, NZ_865, RU, TH, MY_919, LORA_24) power limits; Mesh | recommended | recorded: report claim, not independently verified by the receiver; not adopted | constraints, risk-register |
| A10-F004 | Under ETSI EN 300 220-2 V3.3.1 and ERC/REC 70-03 (Oct 2026), fixed-channel LBT without AFA does NOT lift European duty-cycle limits (10% rolling 1 h o | recommended | recorded: report claim, not independently verified by the receiver; not adopted | constraints, risk-register |
| A10-F005 | Meshtastic's IN (30 dBm/100%), JP (100% without 5 ms/-80 dBm LBT/pause/TX cap), CN (no < 1 s TX cap), RU (20 dBm/100%), MY_919 (923–924 100%), SG_9 | accepted only with proof | recorded: report claim, not independently verified by the receiver; not adopted | constraints, risk-register |
| A10-F006 | Unlicensed ISM/SRD rules impose no general ban on handheld packet relaying, but count originated and relayed RF airtime identically against one per-tr | verified fact | recorded: report claim, not independently verified by the receiver; not adopted | constraints, risk-register |
| A10-F007 | In amateur-licensed operation, default handheld relaying is legally barred or restricted across major regimes (FCC § 97.113(c)–(d) & § 97.219(d), Aust | recommended | adopted conservatively: no relaying in licensed regions (v0.1.223) | constraints, risk-register |
| A10-F008 | Payload confidentiality encryption (AES-CTR, PKI AES-CCM, AEAD) is prohibited on terrestrial amateur bands across the US (§ 97.113(a)(4), unchanged in | recommended | adopted conservatively: no channel key and no PKI in licensed regions (v0.1.223) | constraints, risk-register |
| A10-F009 | Amateur station identification mandates transmitting the assigned call sign in plaintext at least every 10 minutes and at end (and start in DE/AU/CA) | recommended | recorded: report claim, not independently verified by the receiver; not adopted | constraints, risk-register |
| A10-F010 | In Meshtastic 2.8.x (develop), owner.is_licensed = true zeroes all channel PSKs and disables "admin" (Channels::ensureLicensedOperation), clears use | verified fact | verified (meshtastic/firmware develop 0144c00a4dd8 Channels.cpp 135-160 ensureLicensedOperation zeroes PSKs); mirrored v0.1.223 | constraints, risk-register |
| A10-F011 | For 2.4 GHz LoRa (LORA_24 on LR1121), ETSI EN 300 328 V2.2.2 exempts equipment from adaptivity/MU only at <= 10.0 dBm EIRP (and 10 dBm/MHz PSD caps | recommended | recorded: report claim, not independently verified by the receiver; not adopted | constraints, risk-register |
| A10-F012 | Domestic end-user E2EE on unlicensed ISM/SRD devices is lawful across US, EU, UK, CA, AU, JP, and IN (India's "40-bit limit" applies only to DoT–ISP c | recommended | recorded: report claim, not independently verified by the receiver; not adopted | constraints, risk-register |
| A10-F013 | Software region limits cannot guarantee RF compliance on un-matched hardware front-ends (transmitting 144/222/433/470 MHz on an 868/915 MHz LILYGO Pag | recommended | recorded: report claim, not independently verified by the receiver; not adopted | constraints, risk-register |
| A10-F014 | Implementable regional enforcement table covering all 34 active Meshtastic 2.8.x regions (plus UNSET and deprecated UA_868) with conducted/ERP/EIRP p | proposed | recorded: report claim, not independently verified by the receiver; not adopted | constraints, risk-register |

## Owner routing

- [meshtastic-lora-and-join](../architecture/meshtastic-lora-and-join.md#implemented-contract): v0.1.223 changes, verified AEAD and ACK-proof formats, next steps.
- [visual-language](../architecture/visual-language.md#v01223-research-findings): A07 proposals (key legend, Back latency, sequential alternative).
- `.uai/constraints.uai`, `.uai/risk-register.uai`, `.uai/next-actions.uai`, `.uai/operations.uai`, `.uai/test-plan.uai`, `.uai/stack.uai`, `.uai/architecture.uai`: one entry each under their research sections, linking here.

Ledger entry: [Durable ledger](../../../.uai/long-term-memory.uai) (`dualmesh.batch-1c44-reports-intake`).
