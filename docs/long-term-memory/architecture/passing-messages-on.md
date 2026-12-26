# Passing messages on

When a device sends on what it hears from others, on Meshtastic and on MeshCore, and when it must not. Built in v0.1.248 from the current sources of both projects, showing the way in v0.1.250; tested on the host and in target builds, **not on a device yet**. Back: [architecture](../../../.uai/architecture.uai), [ledger](../../../.uai/long-term-memory.uai).

## Implemented contract

- **Meshtastic: yes, by default.** An ordinary Meshtastic device is a client and passes on what it hears, also what it cannot read. "Help relay messages" was off by default until v0.1.247, so two Meshable devices with a third between them could not reach each other. Now it is on, in new and in existing records (off had only been the default there), and an owner who turns it off keeps that (flag 128; the device then announces itself as `CLIENT_MUTE`).
- **MeshCore: no, except where MeshCore says so.** Repeaters pass messages on. A personal device that did it too would fill the channel and lead routes through someone's pocket. MeshCore keeps three frequencies for groups without a repeater, 433.000, 869.495 and 918.000 MHz (`companion_radio` `repeat_freq_ranges`); only there our device does it (`without_repeaters`), if the owner has not turned it off. Preset "USA/Canada, no repeaters" (918.000 MHz, the rest as the recommended one). 433.000 is just outside the band in our region table, so it is not usable.
- **Never** from one network to the other, never on amateur bands (most of what is heard is encrypted), and never what is addressed to us.
- **Others come second.** At most four packets wait, they give way to the owner's own, and they get half of the hourly time a region allows. On the Pager passing on rests below 15% battery without external power, until 20% (`set_battery`): the open restarts at 8% make current peaks for others a bad idea.
- **It can be seen.** A chain link beside a message: another device was heard passing it on. "Passed on for others: N" on My network. On MeshCore with repeaters the page says that they do it.

### Meshtastic rules (`mesh/node.hpp`, `mesh/history.hpp`)

| Situation | What happens |
| --- | --- |
| First copy, hops left, not to or from us, has a number, names no other next hop | Passed on after the stock wait: 16 slots plus a random part, shorter for a weak signal |
| Others pass it on while ours waits | Ours is dropped after one copy; after two for texts and private messages; after one for everything when the channel is over 10% busy or we sent over 4% of the hour (stock `RepeatScalingModule`) |
| The sender repeats it (hop count untouched) | Passed on again, unless ours still waits. **Until v0.1.247 the repeat was taken for something done already, so a relay lost once stayed lost** |
| It names us as next hop | Passed on without counting on others; as a flood, because we learn no routes |
| A relay named a next hop, hears nothing and asks everyone | Passed on, if neither we nor the named one did |
| A copy with more hops left | Replaces the one waiting |
| The receiver's answer is heard | Ours is dropped |

Own messages (`text_tries`, `repeat_wait_ms`): a text goes out up to three times while nobody is heard passing it on and nobody answers, with stock's pause (6 to 7 s on Long Fast). Before, a channel message was sent once and a private one waited 20 s for the app's next try. Answers get as many hops as the question used plus two, at least what stock gives; until v0.1.247 always three, too few for someone five hops away. A receipt that wants confirming itself, as stock sends for texts, is answered to the neighbourhood; until v0.1.247 it was not, and stock repeated it up to five times. A private message that came before its sender's key is read when it is repeated after the key has come; before, it counted as seen for good.

### MeshCore rules (`mesh/meshcore_node.hpp`)

Floods get our hash (1 to 3 bytes, as the packet uses) at the end of the path, if it fits in 64 bytes. Direct packets are sent on when we are the next hop, without that hop; an ACK out of a series goes on alone. Traces get the signal we heard. Adverts of anybody travel only after their signature was checked. What decrypts as ours stops here; what only shares our address byte travels, also when the key first has to be made. Zero-hop control packets, raw, multipart and unknown floods do not travel. Nothing goes twice (160 packets remembered, as stock).

## Showing the way (v0.1.250)

A contact's page has **Show the way**. It answers the question a field test with three devices raises: who carried this, and which link is the weak one.

**Meshtastic: a trace route** (port 70, `meshtastic.RouteDiscovery`; stock `modules/TraceRouteModule.cpp`). The asker sends an empty list with "want response" and "want ack", under the channel key, never sealed or signed, because everyone on the way has to write in it.

- **Passing one on** (`join_trace`): places for devices that did not write themselves down are filled with the unknown node (0xffffffff, signal -128) by the hops the header counts; then come the signal we heard, in quarter dB, and our node number. The packet is encrypted again under its own number, as stock does, since every hop changes it. A list we cannot read, or one that would no longer fit, travels unchanged; so does everything that is not a trace, byte for byte. `bitfield` ("may go to MQTT") is kept.
- **Being asked** (`answer_trace`): the signal is added, the list goes back with the request's number, and the way back is written into it on its way. The answer is the receipt. A question to everyone is answered only when it was heard directly. A repeated question is answered again after the usual pause, with what that copy brought.
- **Asking** (`trace`): one at a time, 30 s apart, as stock. Up to three tries as for a private message. Ends as *known*, *reached* (a receipt or a refusal without a list) or *silent*. It is no message of the app: its token never reaches the chat.
- **On screen** (`way.hpp`, `View::way`): the last answer stays with its age; the question goes out by itself once 30 s have passed. Signal words compare with the weakest signal the spreading factor can read (-7.5 dB at SF7, 2.5 dB lower for each step): 10 dB better is good, 4 dB fair.

**MeshCore: the learned route.** Its messages take the route the last answer brought, so that is what the page lists. Routes hold only the first 1 to 3 bytes of a repeater's ID. Names come from adverts: repeaters' and room servers' adverts are now checked too, when nothing else waits for the worker, and 12 names are kept across restarts (record "corereps"). Two that start alike give no name. **Find a new way** forgets the route; the next message floods, as the apps' "reset path" does. MeshCore's own trace packet, which measures signals along a known route, is not used.

Tests: [`test_trace.cpp`](../../../firmware/tests/test_trace.cpp) (bytes made with the official Python classes 2.7.11; four devices in a row with a different signal in each direction, with and without tamper protection; a device on another channel; lost and missing answers; packets as stock sends them), [`test_show_way.cpp`](../../../firmware/tests/test_show_way.cpp) (whole devices, their screens, touch), `repeater_names` and `forgets_a_route` in [`test_meshcore.cpp`](../../../firmware/tests/test_meshcore.cpp), the decoder fuzzer.

## Files

| Part | File |
| --- | --- |
| Meshtastic rules, packets met | [`mesh/node.hpp`](../../../firmware/core/include/meshable/mesh/node.hpp), [`mesh/history.hpp`](../../../firmware/core/include/meshable/mesh/history.hpp) |
| The list a trace carries, its screen | [`mesh/route.hpp`](../../../firmware/core/include/meshable/mesh/route.hpp), [`contacts/way.hpp`](../../../firmware/core/include/meshable/contacts/way.hpp) |
| MeshCore rules | [`mesh/meshcore_node.hpp`](../../../firmware/core/include/meshable/mesh/meshcore_node.hpp), [`mesh/meshcore.hpp`](../../../firmware/core/include/meshable/mesh/meshcore.hpp) |
| How busy the channel is, hourly limit | [`mesh/airtime.hpp`](../../../firmware/core/include/meshable/mesh/airtime.hpp) |
| Choice, screens, battery | [`contacts/app.hpp`](../../../firmware/core/include/meshable/contacts/app.hpp) (`may_relay`, `draw_relaying`, `set_battery`), [`contacts/book.hpp`](../../../firmware/core/include/meshable/contacts/book.hpp) |
| Tests | [`mesh_air.hpp`](../../../firmware/tests/mesh_air.hpp) (frames take time, collide, get lost), [`mesh_bench.hpp`](../../../firmware/tests/mesh_bench.hpp) (several nodes on it), [`test_mesh_relay.cpp`](../../../firmware/tests/test_mesh_relay.cpp), [`test_core_relay.cpp`](../../../firmware/tests/test_core_relay.cpp), [`test_passing_on.cpp`](../../../firmware/tests/test_passing_on.cpp) |

## Sources

Meshtastic firmware 566e23b (2.8.4, 2026-12-24): `NextHopRouter.cpp`, `FloodingRouter.cpp`, `ReliableRouter.cpp`, `PacketHistory.cpp`, `modules/RepeatScalingModule.cpp`, `RoutingModule.cpp` (`getHopLimitForResponse`), `TraceRouteModule.cpp`, `RadioInterface.cpp` 856-948. MeshCore 0ec9083 (2026-12-10): `Mesh.cpp`, `examples/companion_radio/MyMesh.cpp` 274-286, 474-476, 1016-1036, `SimpleMeshTables.h`. Facts only, no code copied.

## Left out on purpose

- Learning next hops (stock does; it saves airtime, floods still arrive), retrying a packet as its named next hop, and the router roles.
- Learning next hops from trace answers, as stock does with its own.
- `NO_CHANNEL` refusals for packets to us that we cannot read.

## Not known until a device says so

Whether relays by our radios are heard by stock devices, how much battery passing on costs, whether three devices in a row work outdoors as in the tests, and whether a stock device shows the way through ours.
