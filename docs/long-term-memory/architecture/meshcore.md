# MeshCore messaging (v0.1.232)

Authority: owner request 2026-12-22 ("Let's finish implementing the meshcore network functionality"); implementation and host evidence in this repository. Truth boundary: host-tested, oracle-checked and target-compiled only; nothing has been observed on air or with a real MeshCore node. Reciprocal links: [durable ledger](../../../.uai/long-term-memory.uai), [progress](../../../.uai/progress.uai#current-root-milestone), [next actions](../../../.uai/next-actions.uai#current-maintenance-priority), [Meshtastic LoRa and join](meshtastic-lora-and-join.md#next-steps).

The LoRa radio on the Pager (LR1121 or SX1262) and the T-Deck Plus (SX1262)
can run MeshCore instead of Meshtastic. It works as a built-in MeshCore
companion: the same role as the MeshCore companion radio firmware that the
phone app talks to. It passes others' packets on only on MeshCore's
frequencies for groups without a repeater ([rules](passing-messages-on.md#implemented-contract)).

Source of facts: meshcore-dev/MeshCore at commit 0ec908371c9e (2026-12-10,
MIT), cloned and read directly. Nothing was copied (see
THIRD_PARTY_NOTICES.md).

## Files

| File | What it holds |
|---|---|
| `firmware/core/include/meshable/mesh/ed25519.hpp` | SHA-512, Ed25519 keypair from seed (orlp layout: 64-byte expanded key), sign, verify, and MeshCore's key exchange (Edwards y to Montgomery u = (1+y)/(1-y), then X25519 with the clamped scalar; an all-zero result is refused). Field arithmetic is shared with `x25519.hpp`. Constants d, 2d and sqrt(-1) are computed from their definitions at first use. |
| `firmware/core/include/meshable/mesh/aes.hpp` | `decrypt_block` added (inverse cipher) for MeshCore's AES-128-ECB. |
| `firmware/core/include/meshable/mesh/meshcore.hpp` | Wire format: packet parse/serialize (header, transport codes, path length with 1-3 byte hashes, payload 1-184 bytes, frame at most 255), packet hash, encrypt-then-MAC, Public channel (hash 0x11), text validation (UTF-8 plus padding plus extended-attempt byte), datagrams, direct and channel text bodies, expected ACK, path-return body, ACK, adverts (build and signature-checked read). |
| `firmware/core/include/meshable/mesh/meshcore_node.hpp` | `CoreNode` on the shared `LoRaRadio` interface, and `core_params()`. |
| `firmware/core/include/meshable/contacts/app.hpp` | `attach_meshcore`, `use_meshcore()`, the "LoRa uses" setting, `service_core`, the identity, saving people heard, contacts from adverts and messages. |
| `firmware/tests/test_meshcore.cpp` | Vectors, golden packets, codec rules, radio parameters, simulated companions through a test repeater, retries, advert filtering, saved peers (293 checks). |
| `firmware/tests/test_contacts_join.cpp` `meshcore_end_to_end` | Two full apps switch to MeshCore, find each other, message privately, use Public, save, and switch back. |

## Radio

- The frequency, bandwidth, spreading factor and coding rate come from the
  MeshCore settings. Sync word 0x12 (RadioLib private; SX126x registers
  0x14 0x24; LR11xx SetLoRaSyncWord 0x12). Preamble 32 symbols at SF 8 or
  below, else 16. CRC on, explicit header. Low data rate optimisation is on
  when one symbol lasts 16 ms or more.
- Power and duty cycle come from the Meshtastic region table, using the
  first unlicensed region whose range holds the whole channel. These values
  were already reviewed. A channel outside every unlicensed band is refused,
  so MeshCore never transmits where Meshtastic could not. The US preset
  gives the US band: 30 dBm ceiling, capped to 22 dBm by the radio, 100 %
  duty.
- The hourly duty limit is counted by `mesh/airtime.hpp` (`AirtimeHour`, per
  minute, shared with Meshtastic since v0.1.244). Before that MeshCore
  remembered only its last 64 packets, which together stayed below 360
  seconds, so the 10 % limit never took effect. Each network still counts
  its own transmissions; switching networks within an hour starts a second
  count.
- Text is limited to 160 bytes; a channel message shares them with
  "name: " (`CoreNode::channel_room`). The composer stops there and nothing
  is cut (v0.1.244).
- Only the official USA/Canada (Recommended) preset is offered (910.525 MHz,
  62.5 kHz, SF7, CR5). Other settings can be copied from a paired contact.
  EU/UK Narrow (869.618 MHz, 62.5 kHz, SF8) was left out: sources disagree
  on its coding rate (CR8 or CR5), and new regional presets wait for the A10
  regulatory review. Research notes that the 62.5 kHz US preset is not a
  §15.247 DTS-width channel; the same open question applies to Meshtastic
  LongFast and belongs to A10.

## Behaviour (as BaseChatMesh and Mesh)

- **Identity.** Derived from the stored key secret:
  SHA-256("meshable meshcore identity v1" || X25519 private key || counter).
  The first key whose public key does not start with 00 or FF is used. No
  new storage is needed, and the key stays the same across updates. The
  public key goes in the contact card (tag 4, 32 bytes). Older firmware
  skips the tag.
- **Adverts.** A flood advert about 20 to 30 s after start, then every 12 h.
  Type chat, the device name with `[ ] \ : , ? *` removed. A received advert
  is skipped before its signature is checked if it is from a repeater, room
  or sensor (this node cannot message them, and a check costs two scalar
  multiplications), if it is our own, or if it replays an older timestamp.
- **Private messages.** A message goes direct along the learned route, else
  by flood. Each attempt's expected ACK is
  SHA-256(timestamp, flags, text, sender key)[0..3]. Timeouts are 500 ms +
  16 x airtime (flood) or 500 + (6 x airtime + 250) x (hops + 1) ms
  (direct), counted from tx done. There are three attempts, and the last one
  floods and forgets the route.
- **Receiving.** A flooded message gets a path return holding the 6-byte
  ACK (flood, 200 ms). A routed message gets a direct ACK. A path return
  stores the route, and if it came by flood, a reciprocal path return goes
  back directly (500 ms). A flooded ACK while we have a route means the
  other side lacks ours, so the path return is re-sent directly after 3 s.
  Retries are acknowledged again but shown once.
- **Public channel.** The key izOH6cXN6mrJ5e26oRXNcg==, body
  "name: text". There is no ACK in MeshCore, so "delivered" means sent.
- **Clock.** MeshCore receivers drop an advert that is not newer than the
  last one from the same key. The node continues from the last timestamp it
  used (saved), and moves forward, never back, to the time in a person's
  advert when that time looks real (2025 to 2040; phone apps set it). Once
  the device itself knows the time (v0.1.253), only that counts
  ([rules](clock-and-message-times.md#times-of-messages)).
- **People.** 32 are kept in RAM. The 16 most recently heard are saved in
  NVS blob "corepeers" (about 2 KB at most), with the clock. The default
  partition table gives NVS 24 KB, shared with the contact record and
  Bluetooth bonds. Saved at most every 30 s when something changed, and when
  MeshCore stops.

## App

- One network at a time. `use_meshcore()` is true when MeshCore is chosen
  (record flag 32) or is the only one set up. Setting up a network in My
  radio settings switches LoRa to it, and clearing one hands the radio to
  the other. The fourth settings row, "LoRa uses", switches directly.
  `service_lora` stops one node before starting the other.
- Contacts. A person heard in an advert becomes a contact automatically
  while at least six of the 16 places stay free. Anyone who messages this
  device is always kept. ID "MC" plus the first 14 key bytes, with the full
  key in the card. Paired Meshable contacts with a key are added to the node
  at start, so they can be messaged before their advert is heard. Renames
  from adverts update unpaired contacts.
- While MeshCore runs, Everyone is the Public channel. Contact screens show
  "MeshCore ID XXXXXXXX" and "Private: only they can read messages". The
  network screen hides the Meshtastic channel and relay rows.

## People nearby and Announce me now (v0.1.233)

- My network and tags gains **People nearby** (with a count) while LoRa
  runs. It works for both networks. On MeshCore it lists chat-type people
  from the node's table (adverts). On Meshtastic it lists names from node
  info, which now keep when they were heard. Newest first, with an avatar,
  how long ago, and a check by people who are already contacts.
- Choosing someone creates the contact if needed: "MC" plus key bytes for
  MeshCore, with no six-place reserve, because the user asked; "MT" plus
  node number for Meshtastic, the same helper as incoming direct messages.
  It then opens the contact screen with Message focused. A full book shows
  "Contacts are full. Remove one first."
- The first row, **Announce me now**, floods the MeshCore advert
  (`CoreNode::advertise`) or sends Meshtastic node info
  (`Node::announce_now`) at the next service. At most once a minute
  ("Announced a moment ago").
- Placed at the end of My network, so the rows people already know keep
  their places and the published screenshots are unchanged. On the T-Deck
  the network info lines still fit 13 rows.
- Tests: `nearby_and_announce` (Meshtastic: listed after node info,
  choosing creates an MT contact, announce reaches the other node, the
  one-minute limit) and the MeshCore end-to-end test (listed with a check,
  opens the contact, announce delivers one advert). Gallery 50 screens
  (`19-meshcore-nearby` for both devices).

## Hashtag channels, multipart ACKs and routes (v0.1.234)

- **Hashtag channels.** The key is the first 16 bytes of SHA-256 of the
  name with its "#" (MeshCore `docs/companion_protocol.md`; `#test` gives
  9cd8fcf22a47333b591d96a2b848b73f, a test vector). The channel hash is
  SHA-256 of the key, as for Public. Names are case-sensitive and used
  exactly as typed: letters, digits, `-`, `_` and `.`, up to 19
  characters. Anyone who knows a name can read the channel, which the
  screens say.
- **Node.** `CoreNode` holds Public in slot 0 plus slots 1-4
  (`set_channel`, `channel_set`, `send_channel(slot, ...)`). A received
  channel text tries every channel whose hash byte matches, and the MAC
  decides. Events carry `channel`.
- **App.** My network and tags → MeshCore channels (MeshCore only, after
  People nearby). Typing goes into "Join #name", Enter joins, and choosing
  a joined channel leaves it (its messages are erased). Joined channels sit
  in the home list under Public, with a violet # badge and an unread chip.
  Chat IDs are fifteen 0xFF bytes then 0xFE down to 0xFB (`channel_id`,
  `is_channel`, `channel_slot`). The chat header reads "#name - topic
  channel", with the footer "Anyone who knows the name can read". Names
  are saved in NVS blob "corechans" ("MCH" 1, then a length and name per
  slot), and loaded when the app first services LoRa.
- **Multipart ACKs.** Payload type 0x0A with (remaining << 4) | ACK, then
  the 4-byte ACK. Companions with "multi ACKs" on send one 300 ms before
  the plain ACK (`BaseChatMesh::sendAckTo`). The node now accepts it as
  delivery.
- **Route on the contact screen.** "Route: in range, direct", "Route: N
  other devices", or "Route: not learned yet", from the learned out
  path.
- **Checked and left alone, as companions do:** telemetry requests (the
  companion default is deny, so no answer), zero-hop CONTROL discovery
  (companions hand it to the app and do not answer), and flood scopes
  (unscoped unless a scope key is set).
- **Fixed:** a notice composed in a stack buffer would have shown garbage,
  because `note()` keeps the pointer. `note_copy()` copies into the app.
- **Tests:** `hashtag_channels` and `multipart_ack` (node, 340 checks);
  `hashtag_channel_app` (join with an invalid character, already joined,
  talk, saved blob, leave); gallery 54 screens (`20-meshcore-channels`,
  `21-meshcore-home-channels`).

## Private channels (v0.1.250)

A channel with a key of its own, beside Public and the hashtag channels: four at
most, in slots 5 to 8.

- **Made here** with 16 random bytes, under a name the user types. The key is the
  whole secret; the name is only what people call it.
- **Shared** as the MeshCore apps share channels (`docs/qr_codes.md`):
  `meshcore://channel/add?name=...&secret=<32 hex>`, as a QR code or as a private
  message from a contact's page. The key travels to that contact alone: by paired
  Bluetooth, or sealed over LoRa; without their key the message waits
  (`holds_key`). The chat shows "Invitation to my channel", not the link.
- **Joined** from the message or the contact's page. A link with the Public key
  or one already there offers nothing; a link for a topic whose name gives the
  same key joins the topic. Fields we do not know, such as a region's scope, are
  left out.
- **Kept** in the record "corekeys" ("MCK" 1; per slot length, name, key), not in
  "corechans": versions before v0.1.250 rewrite that one without what they do not
  know. Both travel with an SD identity.
- **Left** after a question, with its key and messages.
- **Our own contact** as a QR code (`meshcore://contact/add?...&type=1`) on My
  network, so that a phone can add this device before hearing it.

Code: [`contacts/core_channels.hpp`](../../../firmware/core/include/meshable/contacts/core_channels.hpp).
Tests: [`test_private_channels.cpp`](../../../firmware/tests/test_private_channels.cpp).
Whether the phone app reads our codes from the screen is not known yet.

Found on the way: Backspace in a channel name deleted the whole name, because a
text was assigned a part of itself (since v0.1.234).

## Crypto off the UI loop

v0.1.235. Owner report, 2026-12-22: after installing v0.1.234 on the
LR1121 Pager, the boot log ended four seconds in with `Pager stopped:
keyboard or encoder` and `Returned from app_main()`, on both boots.

- **Cause.** The Pager runtime marks the wheel stream faulty when more than
  100 ms pass between two samples (`key_events.hpp`, `encoder_gap_`). The
  recovery changes the input revision, which fails a keyboard read that is
  in progress (`idf_keyboard.hpp`, `poll_checked`). That ends in
  `Fault::input`, a hard stop. The contacts app ran X25519 and Ed25519 in
  the same loop.
- **Measured.** Instruction counts in ESP-IDF's QEMU for esp32s3 (`-icount`,
  calibrated with a known loop; same compiler and -Og), at 160 MHz assuming
  about one instruction per cycle:
  - one field multiply: about 8,500 instructions;
  - X25519 public key or pair key: 27-32 M (about 0.2 s);
  - Ed25519 key pair: 59 M (0.37 s);
  - signature: 46 M (0.29 s);
  - signature check: 93 M (0.58 s).
  - -O2 saves about 20 %, not enough.
  So even v0.1.228's Meshtastic public key (made at start) was over the
  limit. It survived only when the keyboard read happened not to be in
  progress. MeshCore's identity, adverts and secrets made the stop near
  certain.
- **Fix.** `mesh/worker.hpp`: a `Job` (run, idle, busy, done, reset) and a
  `Worker` (submit). The inline worker runs jobs at once; on the device,
  `native-idf/main/idf_worker.hpp` is a FreeRTOS task pinned to core 1,
  with an 8-job queue and a one-tick rest after each job (task watchdog).
  It starts right after the runtime's identity line, so that line stays
  first, and logs `Crypto worker: running on its own core`.
  - App: the Meshtastic public key (`PubJob`; Meshtastic starts once it is
    back, passed in `NodeConfig::public_key`) and the MeshCore identity
    (`CoreKeyJob`).
  - Meshtastic node: pair keys (`PkiJob`, one at a time; senders already
    wait up to 15 s for keys). A private packet that arrives before its key
    is kept (two slots, 10 s) before the duplicate check, and read when the
    key is ready.
  - MeshCore node: per-person secrets (`KxJob`, made in the background for
    everyone heard, people waiting first), advert signatures (`SignJob`;
    the advert waits in the queue) and advert checks (`VerifyJob`; four
    adverts wait at most, replays dropped before and after). A private
    packet before its secret is kept (three slots, 10 s); a message waits
    up to 20 s for its secret.
- **Safety net.** The Pager runtime logs `Slow app step: N ms` (at most
  once per 10 s) when the app's step takes more than 80 ms, so a boot log
  names any stall left.
- **Checked.** QEMU esp32s3 with the real `IdfWorker`: a signature check, a
  key pair and an X25519 key all finished correct on core 1, while the
  loop's longest gap was one scheduler tick. Host tests with a deferred
  worker that finishes only when drained: MeshCore at three drain speeds,
  packets kept until the secret is ready, Meshtastic private messages with
  late pair keys, and two full apps on MeshCore. Not checked: the device
  itself.

## Cost

On the host, at -O2: verify 1.6 ms, sign 0.8 ms, key exchange 0.55 ms.
Verification costs about 3 x X25519, which the Meshtastic node already does
on the device. These have not been measured on the ESP32-S3. Shared secrets
are cached (8 slots).

Build cost: compiling `main.cpp` for the Pager peaked at 603 MB of compiler
memory (measured locally with Python's resource module), up from 548 MB at
v0.1.228. The live host built at 548 MB. If it reports compiler_killed, the
fixes are the ones measured at v228 (`-fno-var-tracking`, `-g0`), splitting
`main.cpp`, or moving the MeshCore code into its own translation unit.

## Verification

- Ed25519: RFC 8032 test 1, SHA-512 (FIPS 180-4), and byte-identical keys,
  expanded keys, signature and shared secret (from both sides) against
  MeshCore's own `lib/ed25519` (orlp), compiled and run as a separate oracle.
  Also Python `cryptography` 50.0.1 (Ed25519 and X25519 on the converted u).
  AES decryption against FIPS-197 C.1 and C.3.
- Golden packets (advert, direct text, Public channel text, path return with
  ACK) built independently in Python from the MeshCore source lines. The
  C++ produces the same bytes and reads them back.
- Simulated companions: directly, and through a test repeater that floods
  (appends its hash) and routes (removes itself) as `Mesh::onRecvPacket`
  does. Covers adverts, flood then direct messages, ACKs both ways, routes
  learned on both sides, the Public channel, three attempts with the last
  flooded, retries shown once, advert filtering, save and restore (16 most
  recent), and refused settings.
- App: two full devices choose MeshCore from the settings screens and run
  end to end. Pager and T-Deck Plus ESP-IDF builds compile.
- Not verified: anything on air, any real MeshCore node, ESP32-S3 timing.

## Next steps

- Done in v0.1.233: People nearby and Announce me now (above).
- Done in v0.1.250: private channels (above) and the way messages take
  ([passing messages on](passing-messages-on.md#showing-the-way-v01250)).
- Done in v0.1.251: a message sent again stays the same message, signals
  along a route ([both](passing-messages-on.md#trying-again-v01251)), and
  one entry per person ([contacts](bluetooth-contacts.md#one-person-one-entry-v01251)).
- Done in v0.1.253: messages carry the real time, and show when they came
  ([the time](clock-and-message-times.md#implemented-contract)).
- Rooms, repeater login, signed or CLI text, group data, the EU/UK Narrow
  preset (after A10).
- Hardware: nothing has been tested on air. Upstream reports an ACK
  transmit problem on the LR1121 Pager under MeshCore (#1376, research
  NET-06), so watch for it.
