# Private networks, invitations and proven deliveries

How a private Meshtastic network is started, shared and left, what the marks beside a message may claim, and where a device gets its random numbers. Built in v0.1.247; tested on the host, in target builds and partly in the emulator, **not on a device yet**. Back: [architecture](../../../.uai/architecture.uai), [ledger](../../../.uai/long-term-memory.uai).

## Implemented contract

- **Two kinds of private channel.** AES-CTR, which every Meshtastic device reads, and AES-CCM ("AEAD", `ChannelSettings.use_aead`, Meshtastic 2.8.1 and newer), called **tamper protection** on screen: what was altered or written without the key is refused. Only ever together with a private key. The two have different channel hashes and cannot hear each other, so switching asks for new invitations.
- **An invitation is a message** that holds the network's join link, key included. It leaves the device only over the paired Bluetooth link or over LoRa sealed for that contact (`App::holds_key` with `private_to`, checked when choosing the route and again when handing it to a radio). It waits when neither is possible, and the chat says "Waits until only they can read it.", also when the radio meanwhile went to an amateur band where everything else is sent in the clear.
- **Nothing changes without a yes.** The receiver sees who invites, which network, band and kind, what happens to a private network they are on, and whether LoRa leaves MeshCore. Leaving a private network asks too, because the key is deleted.
- **Amateur bands.** Nothing may be encrypted there: no private network is offered, and a private channel from before is shown as public, because it is sent in the clear.
- **Marks.** One grey check: sent to a channel, nobody confirms those (`Status::sent`). Two green: delivered, and only the contact can have confirmed it (`Entry::proven`): over the paired Bluetooth link, by a MeshCore acknowledgement (its number needs the decrypted text), by a Meshtastic receipt with a valid proof or sealed with the pair key. Two grey, with "Their receipt is not signed." under the newest message: a Meshtastic receipt without proof, as from firmware before 2.8.1. Until v0.1.246 all of these were green.
- **Whose receipt counts.** Only one from the node the message went to. Until v0.1.246 any node's receipt or refusal with the right number was accepted.
- **A lost receipt is given again.** The receiver knows a repeated message and does not show it twice, but must confirm it again, or a delivered message ends as "not sent". Until v0.1.246 it stayed silent. Now it repeats the receipt (`acknowledge_again`, eight remembered; a repeat from the sender itself counts after two seconds, one through others after eight, so that relays passing on the first message are not taken for a question), as Meshtastic's `NextHopRouter` does for direct repeats. The repeat is sealed with the pair key when the message was, because the sender may be on another channel and unable to read the first one.
- **The frequency stays.** A Meshtastic channel without a chosen slot goes where its name hashes to. A private network started on the device names the public channel's slot instead (`public_slot`), also after a change of region or preset, so contacts on the public channel can still be reached (with the pair key), an invitation over LoRa arrives, and public devices can relay. Leaving goes back to "not chosen". Networks from a tag, a link or the website keep the slot they name.
- **On its way means left alone.** `Chat::attempt` keeps a message off the send list until its result is in, at most two minutes. A message that must wait for Bluetooth does not hold up others.

## Receipts across channels (v0.1.252)

Private messages do not depend on the channel: they are sealed with the pair key, and a network keeps the public frequency unless it has a slot of its own. Receipts did. A receipt goes out on the channel of the device that confirms, as in stock, so that devices on the way can learn the route from it. When one of the two has moved to a private network, the other cannot read it. The message had arrived and was called "not delivered"; only a repeat of the message brought a receipt sealed with the pair key (`acknowledge_again`, v247), and a message that others pass on is not repeated by the sender at once, so it took until the next try of the app, up to a quarter of an hour.

Now each device remembers of others whether the last it heard of them was on the channel it is on itself (`Peer::here`; reset when the node starts, so also after a change of channel; cleared when something of theirs comes on another channel). Whoever was not heard here gets the first receipt sealed. Stock firmware reads a sealed receipt like any private packet (`perhapsDecode`, pinned source). The cost of being wrong is only that devices on the way learn nothing from that receipt.

Found by [`test_long_run.cpp`](../../../firmware/tests/test_long_run.cpp) with three of its six people on a private network; tests in `test_invitations.cpp` (`across_channels`) and `test_meshtastic.cpp` (`lost_receipts`). Not seen on a device.

## Random numbers without Bluetooth

The ESP32-S3 has guaranteed random numbers only while Wi-Fi or Bluetooth runs, or while it samples its own ADC noise (`bootloader_random_enable`, ESP-IDF "Random Number Generation"; no other ADC or radio use at the same time). Up to v0.1.246 the app asked the running Bluetooth stack, so **with Bluetooth off no LoRa message ever got its number: it stayed on "retrying" for 15 minutes and failed, and no private network could be made**. LoRa alone could not have worked on any device before v0.1.247; the two messages seen on 2026-12-22 (v236) must have gone over Bluetooth, unless Bluetooth was on and out of reach.

Since v0.1.247 `app_main` seeds one HMAC_DRBG (SHA-256, NIST SP 800-90A) from that noise source as its first step, and mixes in more whenever Bluetooth runs. A source that repeats itself is refused; then the old way, Bluetooth on once, still applies. A new device has its identity and keys without any radio, so first setup no longer switches Bluetooth on. A saved record that cannot be read is not written over by the start alone.

## Files

| Part | File | Notes |
| --- | --- | --- |
| Channel, codec, proofs | [`mesh/meshtastic.hpp`](../../../firmware/core/include/meshable/mesh/meshtastic.hpp), [`mesh/node.hpp`](../../../firmware/core/include/meshable/mesh/node.hpp) | Codec since v0.1.224; receipts only from the receiver since v0.1.247 |
| Join link version 2 | [`contacts/join.hpp`](../../../firmware/core/include/meshable/contacts/join.hpp), [`join.js`](../../../backend/app/static/join.js) | Version 1 plus an empty TLV 7, only with a key; older devices refuse it instead of joining a network they cannot hear. One link is checked by both test suites |
| Saved record | [`contacts/book.hpp`](../../../firmware/core/include/meshable/contacts/book.hpp) | Flag 64, only written when on; untouched records stay byte for byte the same |
| Screens, invitations, routes | [`contacts/app.hpp`](../../../firmware/core/include/meshable/contacts/app.hpp) | "invitations (v0.1.247)" |
| Message states | [`contacts/chat.hpp`](../../../firmware/core/include/meshable/contacts/chat.hpp) | `sent`, `proven`, `flight_ms` |
| Random numbers | [`mesh/drbg.hpp`](../../../firmware/core/include/meshable/mesh/drbg.hpp), [`idf_random.hpp`](../../../firmware/native-idf/main/idf_random.hpp) | Main task only |
| Tests | [`test_invitations.cpp`](../../../firmware/tests/test_invitations.cpp), [`phone_sim.hpp`](../../../firmware/tests/phone_sim.hpp) | Whole simulated devices with Bluetooth and LoRa |

## Sources

Meshtastic firmware 566e23b (2.8.4, 2026-12-24): `Channels.cpp` 45-95 (hash, `use_aead` cleared without a key), `CryptoEngine.cpp` 580-620, `Router.cpp` 1140-1185 (no fallback to CTR, "Rejecting legacy DM" on protected channels too), `AckProof.cpp` (two proofs count as none), `Router.cpp` 1383-1392 (a receipt may come sealed with the pair key), `NextHopRouter.cpp` 150-178 (a repeated message is confirmed again), `RadioInterface.cpp` 856-869 (a sender repeats after at least 4.5 s). Generator: RFC 6979 A.2.5 values, which come from the same construction, and an independent implementation on Python's `hmac`.

## Not known until a device says so

Whether LoRa carries a message at all; whether stock Meshtastic 2.8.1 reads a protected channel of ours and the other way round; whether the noise source at the start is as good on this board as Espressif says (it is refused only when it plainly repeats).
