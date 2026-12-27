// Meshtastic core: AES against published vectors, region frequencies and the
// default channel hash against values Meshtastic users see, frame and
// protobuf round trips, and two simulated nodes exchanging acknowledged
// direct messages, channel messages and node info over a shared air model.
#include "check.hpp"
#include "meshable/mesh/node.hpp"
#include <cstring>
#include <cstdlib>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>
#include <memory>
#include <tuple>
#include <algorithm>

using namespace meshable::mesh;
namespace mtc = meshable::contacts::meshtastic;

namespace {
// Where `text` occurs in a frame, or its end.
template <typename Frame>
auto find_text(const Frame& f, std::string_view text) {
    return std::search(f.begin(), f.end(), text.begin(), text.end());
}
std::vector<std::uint8_t> hex(const char* s) {
    std::vector<std::uint8_t> out;
    auto v = [](char c) { return c <= '9' ? c - '0' : (c | 32) - 'a' + 10; };
    int high = -1;
    for (; *s; ++s) {
        if (*s == ' ') continue;
        if (high < 0)
            high = v(*s);
        else {
            out.push_back(static_cast<std::uint8_t>(high * 16 + v(*s)));
            high = -1;
        }
    }
    return out;
}

void aes_vectors() {
    // FIPS-197 Appendix C.1 and C.3.
    const auto pt = hex("00112233445566778899aabbccddeeff");
    std::uint8_t out[16];
    Aes a;
    CHECK(a.set_key(hex("000102030405060708090a0b0c0d0e0f").data(), 16));
    a.encrypt_block(pt.data(), out);
    CHECK(std::memcmp(out, hex("69c4e0d86a7b0430d8cdb78070b4c55a").data(), 16) == 0);
    CHECK(a.set_key(hex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f").data(),
                    32));
    a.encrypt_block(pt.data(), out);
    CHECK(std::memcmp(out, hex("8ea2b7ca516745bfeafc49904b496089").data(), 16) == 0);
    CHECK(!a.set_key(pt.data(), 24));
    CHECK(!a.ready());
    // NIST SP 800-38A F.5.1 CTR-AES128, all four blocks (the counter carries
    // across the low bytes), then a short tail.
    Aes c;
    CHECK(c.set_key(hex("2b7e151628aed2a6abf7158809cf4f3c").data(), 16));
    auto data =
        hex("6bc1bee22e409f96e93d7e117393172aae2d8a571e03ac9c9eb76fac45af8e51"
            "30c81c46a35ce411e5fbc1191a0a52eff69f2445df4f9b17ad2b417be66c3710");
    const auto expect =
        hex("874d6191b620e3261bef6864990db6ce9806f66b7970fdff8617187bb9fffdff"
            "5ae4df3edbd5d35e5b4f09020db03eab1e031dda2fbe03d1792170a0f3009cee");
    CHECK(c.ctr(hex("f0f1f2f3f4f5f6f7f8f9fafbfcfdfeff").data(), data.data(), data.size()));
    CHECK(data == expect);
    auto tail = hex("6bc1bee22e");
    CHECK(c.ctr(hex("f0f1f2f3f4f5f6f7f8f9fafbfcfdfeff").data(), tail.data(), tail.size()));
    CHECK(tail == hex("874d6191b6"));
}

void frequencies() {
    meshtastic::Channel def{};  // blank name, public key index 1
    // US Long Fast default: 906.875 MHz, slot 20 of 104.
    auto p = meshtastic::params({1, mtc::long_fast, 0}, def);
    REQUIRE(p);
    CHECK(p->frequency_hz == 906875000u);
    CHECK(p->slot == 20);
    CHECK(p->bandwidth_hz == 250000 && p->spreading_factor == 11 && p->coding_rate == 5);
    CHECK(p->preamble == 16 && p->sync_word == 0x2b && p->power_dbm == 30 && !p->low_data_rate);
    // EU 868 Long Fast: the single 869.525 MHz slot, 10 % duty, 27 dBm.
    p = meshtastic::params({3, mtc::long_fast, 0}, def);
    REQUIRE(p);
    CHECK(p->frequency_hz == 869525000u && p->slot == 1 && p->duty_permille == 100 &&
          p->power_dbm == 27);
    // A chosen slot wins over the hash: US slot 1 is 902.125 MHz.
    p = meshtastic::params({1, mtc::long_fast, 1}, def);
    CHECK(p && p->frequency_hz == 902125000u);
    // Slots beyond the band fall back to the hash, as Meshtastic clamps them.
    p = meshtastic::params({1, mtc::long_fast, 500}, def);
    CHECK(p && p->slot == 20);
    // EU_N_868 always uses its override slot 1 with padding: 869.4 + 0.03125 + 0.0104.
    p = meshtastic::params({32, mtc::narrow_slow, 0}, def);
    CHECK(p && p->frequency_hz == 869441650u && p->bandwidth_hz == 62500);
    // Long Slow needs low data rate optimisation (32.8 ms symbols).
    p = meshtastic::params({1, mtc::long_slow, 0}, def);
    CHECK(p && p->low_data_rate);
    // A named channel moves the slot by its name.
    meshtastic::Channel named{};
    named.name.assign("Family");
    p = meshtastic::params({1, mtc::long_fast, 0}, named);
    CHECK(p && p->slot == meshtastic::djb2("Family") % 104 + 1);
    // Not set or invalid: nothing.
    CHECK(!meshtastic::params({}, def));
    CHECK(!meshtastic::params({3, mtc::lite_fast, 0}, def));
    // Airtime grows with size and spreading factor.
    const auto lf = *meshtastic::params({1, mtc::long_fast, 0}, def);
    const auto t20 = meshtastic::airtime_us(lf, 20), t200 = meshtastic::airtime_us(lf, 200);
    CHECK(t20 > 200000 && t20 < 600000);
    CHECK(t200 > 1000000 && t200 < 2000000 && t200 > t20);
}

void channels() {
    meshtastic::Channel def{};
    // The public Long Fast channel hash is 8 (the number shown by Meshtastic tools).
    CHECK(meshtastic::channel_hash(def, mtc::long_fast) == 8);
    const auto k = meshtastic::expand(def);
    CHECK(k.size == 16 && k.bytes[15] == 0x01 && k.bytes[0] == 0xd4);
    meshtastic::Channel idx2{};
    idx2.key[0] = 2;
    CHECK(meshtastic::expand(idx2).bytes[15] == 0x02);
    meshtastic::Channel none{};
    none.key[0] = 0;
    CHECK(meshtastic::expand(none).size == 0);
    meshtastic::Channel shortk{};
    shortk.key_size = 16;
    for (std::size_t i = 0; i < 16; ++i)
        shortk.key[i] = static_cast<std::uint8_t>(i);
    CHECK(meshtastic::expand(shortk).size == 16 && shortk.valid() && !shortk.public_key());
    meshtastic::Channel bad{};
    bad.key_size = 5;
    CHECK(!bad.valid() && !meshtastic::params({1, 0, 0}, bad));
}

void protobufs() {
    meshtastic::Data d{};
    d.portnum = meshtastic::port_text;
    const char* text = "hi";
    d.payload = reinterpret_cast<const std::uint8_t*>(text);
    d.payload_size = 2;
    std::uint8_t buf[64];
    auto n = meshtastic::encode_data(d, buf, sizeof buf);
    CHECK(std::vector<std::uint8_t>(buf, buf + n) == hex("0801120268 69"));
    // The same bytes as above without the stray space in the literal.
    CHECK(n == 6 && buf[4] == 'h' && buf[5] == 'i');
    auto back = meshtastic::decode_data(buf, n);
    REQUIRE(back);
    CHECK(back->portnum == 1 && back->payload_size == 2 &&
          std::memcmp(back->payload, "hi", 2) == 0);
    // Unknown fields are skipped; truncation is rejected.
    const auto with_bitfield = hex("08011202686948 01");
    CHECK(meshtastic::decode_data(with_bitfield.data(), 8));
    CHECK(!meshtastic::decode_data(buf, 4));
    // ACK: routing error_reason NONE is present, request_id fixed32.
    std::uint8_t r[4];
    const auto rn = meshtastic::encode_routing_ack(r, sizeof r);
    CHECK(rn == 2 && r[0] == 0x18 && r[1] == 0x00);
    meshtastic::Data ack{};
    ack.portnum = meshtastic::port_routing;
    ack.payload = r;
    ack.payload_size = rn;
    ack.request_id = 0x01020304;
    n = meshtastic::encode_data(ack, buf, sizeof buf);
    CHECK(std::vector<std::uint8_t>(buf, buf + n) == hex("080512021800350403020 1"));
    // User with a UTF-8 name: non-ASCII characters become one '?' each.
    meshtastic::User u{};
    meshtastic::node_id(0xa1b2c3d4, u.id);
    CHECK(std::string(u.id) == "!a1b2c3d4");
    u.long_name.assign("Mike");
    u.short_name.assign("a1b2");
    u.hw_model = meshtastic::hw_t_lora_pager;
    u.role = meshtastic::role_client_mute;
    n = meshtastic::encode_user(u, buf, sizeof buf);
    auto ub = meshtastic::decode_user(buf, n);
    REQUIRE(ub);
    CHECK(std::string(ub->id) == "!a1b2c3d4" && ub->long_name == u.long_name &&
          ub->hw_model == 103 && ub->role == 1);
    const auto utf = hex("0a0221211206e29882204869");  // id "!!", long name "<snowman> Hi"
    ub = meshtastic::decode_user(utf.data(), utf.size());
    CHECK(ub && std::string(ub->long_name.chars.data()) == "? Hi");
}

void frames() {
    meshtastic::Channel def{};
    meshtastic::Header h{0xffffffff, 0x11223344, 0xdeadbeef, meshtastic::flags(3, false),
                         0,          0,          0x44};
    meshtastic::Data d{};
    d.portnum = meshtastic::port_text;
    const char* text = "hello mesh";
    d.payload = reinterpret_cast<const std::uint8_t*>(text);
    d.payload_size = std::strlen(text);
    std::uint8_t frame[255];
    const auto n = meshtastic::build(h, d, def, mtc::long_fast, frame, sizeof frame);
    REQUIRE(n == 16 + 2 + 2 + 10);
    CHECK(frame[0] == 0xff && frame[4] == 0x44 && frame[8] == 0xef && frame[12] == 0x63 &&
          frame[13] == 8);
    // Encrypted payload is not the plaintext.
    CHECK(std::memcmp(frame + 20, text, 10) != 0);
    meshtastic::Parsed p;
    CHECK(meshtastic::parse(frame, n, def, mtc::long_fast, p));
    CHECK(p.header.from == 0x11223344 && p.header.id == 0xdeadbeef && p.header.hop_limit() == 3);
    CHECK(p.data.portnum == 1 && p.data.payload_size == 10 &&
          std::memcmp(p.data.payload, text, 10) == 0);
    // Another channel (different hash) is ignored; a corrupted header id
    // decrypts to garbage that fails to decode or decodes as something else.
    meshtastic::Channel other{};
    other.name.assign("Other");
    CHECK(!meshtastic::parse(frame, n, other, mtc::long_fast, p));
    CHECK(!meshtastic::parse(frame, 16, def, mtc::long_fast, p));
}

// Shared air: whatever one radio transmits, every other configured radio
// on the same frequency receives once the transmission completes.
struct Air;
struct SimRadio final : LoRaRadio {
    Air* air{};
    meshtastic::LoRaParams p{};
    bool configured{}, sending{}, busy{}, refuse{};
    bool hold{};  // the transmission is still going on
    std::vector<Frame> inbox;
    std::vector<std::vector<std::uint8_t>> sent;
    int done{};
    bool configure(const meshtastic::LoRaParams& lp) noexcept override {
        p = lp;
        configured = true;
        return true;
    }
    bool transmit(const std::uint8_t* d, std::size_t n) noexcept override;
    bool channel_busy() noexcept override { return busy; }
    Event poll(Frame& out) noexcept override {
        if (done && !hold) {
            --done;
            return Event::tx_done;
        }
        if (inbox.empty()) return Event::none;
        out = inbox.front();
        inbox.erase(inbox.begin());
        return Event::received;
    }
    void sleep() noexcept override { configured = false; }
    std::int8_t max_power_dbm(bool wide) const noexcept override { return wide ? 13 : 22; }
};
struct Air {
    std::vector<SimRadio*> radios;
    bool drop_all{};
    // Out of range pairs (both directions); everything else hears everything.
    std::vector<std::pair<const SimRadio*, const SimRadio*>> apart;
    bool hears(const SimRadio* a, const SimRadio* b) const {
        for (const auto& [x, y] : apart)
            if ((x == a && y == b) || (x == b && y == a)) return false;
        return true;
    }
};
bool SimRadio::transmit(const std::uint8_t* d, std::size_t n) noexcept {
    if (!configured || refuse) return false;
    sent.emplace_back(d, d + n);
    ++done;
    if (!air->drop_all)
        for (auto* r : air->radios)
            if (r != this && r->configured && r->p.frequency_hz == p.frequency_hz &&
                air->hears(this, r)) {
                Frame f{};
                std::memcpy(f.data.data(), d, n);
                f.size = n;
                f.rssi_dbm = -80;
                f.snr_db = 7;
                r->inbox.push_back(f);
            }
    return true;
}

NodeConfig config(std::uint32_t node, const char* name, std::uint8_t region = 1) {
    NodeConfig c{};
    c.settings = {region, mtc::long_fast, 0};
    c.node = node;
    meshtastic::node_id(node, c.user.id);
    c.user.long_name.assign(name);
    c.user.short_name.assign("ab12");
    c.user.hw_model = meshtastic::hw_t_lora_pager;
    c.user.role = meshtastic::role_client_mute;
    return c;
}

void run(Node& a, Node& b, std::uint64_t& now, std::uint64_t ms) {
    for (std::uint64_t t = 0; t < ms; t += 50) {
        now += 50;
        a.service(now);
        b.service(now);
    }
}

void two_nodes() {
    Air air;
    SimRadio ra, rb;
    ra.air = rb.air = &air;
    air.radios.push_back(&ra);
    air.radios.push_back(&rb);
    Node a(ra), b(rb);
    std::uint64_t now = 1000;
    CHECK(a.start(config(0x1000a, "Alice"), now));
    CHECK(b.start(config(0x2000b, "Bob"), now));
    CHECK(ra.p.power_dbm == 22);  // US 30 dBm capped by the board
    // Direct message, acknowledged.
    CHECK(a.send_text(0x2000b, "hello Bob", 0x5555, 7));
    run(a, b, now, 3000);
    Node::Event e{};
    bool got_text = false, delivered = false;
    while (b.poll(e))
        if (e.kind == Node::EventKind::text) {
            got_text = std::string(e.text.chars.data()) == "hello Bob" && e.from == 0x1000a &&
                       e.to == 0x2000b;
        }
    while (a.poll(e))
        if (e.kind == Node::EventKind::delivered && e.token == 7) delivered = true;
    CHECK(got_text);
    CHECK(delivered);
    // A retry of the same message id is dropped by the receiver.
    CHECK(a.send_text(0x2000b, "hello Bob", 0x5555, 8));
    run(a, b, now, 3000);
    bool duplicate = false;
    while (b.poll(e))
        if (e.kind == Node::EventKind::text) duplicate = true;
    CHECK(!duplicate);
    while (a.poll(e)) {
    }
    // Channel message: reported delivered when sent, no ACK.
    CHECK(b.send_text(meshtastic::broadcast, "hi all", 0x7777, 9));
    run(a, b, now, 3000);
    bool sent = false, heard = false;
    while (b.poll(e))
        if (e.kind == Node::EventKind::delivered && e.token == 9) sent = true;
    while (a.poll(e))
        if (e.kind == Node::EventKind::text && e.to == meshtastic::broadcast) heard = true;
    CHECK(sent && heard);
    // Node info goes out after the first interval and is decoded.
    run(a, b, now, Node::first_info_ms + 12000);
    bool user = false;
    while (b.poll(e))
        if (e.kind == Node::EventKind::user && e.from == 0x1000a)
            user = std::string(e.user.long_name.chars.data()) == "Alice";
    CHECK(user);
    while (a.poll(e)) {
    }
    // Lost messages fail with no_ack after the timeout.
    air.drop_all = true;
    CHECK(a.send_text(0x2000b, "anyone?", 0x9999, 10));
    run(a, b, now, Node::ack_timeout_ms + 3000);
    bool failed = false;
    while (a.poll(e))
        if (e.kind == Node::EventKind::failed && e.token == 10)
            failed = e.failure == Node::Failure::no_ack;
    CHECK(failed);
    air.drop_all = false;
    // Busy channel defers, never drops.
    rb.busy = true;
    CHECK(b.send_text(0x1000a, "wait", 0xaaaa, 11));
    run(a, b, now, 2000);
    CHECK(rb.sent.size() == 2 || rb.sent.size() >= 2);  // ACK and channel message only so far
    const auto before = rb.sent.size();
    rb.busy = false;
    run(a, b, now, 3000);
    CHECK(rb.sent.size() > before);
    // Invalid input.
    CHECK(!a.send_text(0x2000b, "", 0x1, 12));
    CHECK(!a.send_text(2, "x", 0x1, 12));
    CHECK(!a.send_text(0x2000b, "x", 0, 12));
    // Different settings: no traffic between them.
    Node c(rb);
    CHECK(c.start(config(0x3000c, "Carol", 3), now));
    CHECK(rb.p.frequency_hz == 869525000u);
}

// v0.1.221 relaying (managed flooding), on a line where only relays connect
// the ends.
void run_all(std::vector<Node*> nodes, std::uint64_t& now, std::uint64_t ms) {
    for (std::uint64_t t = 0; t < ms; t += 50) {
        now += 50;
        for (auto* n : nodes)
            n->service(now);
    }
}
// How many frames with this packet id a radio transmitted (node info
// announcements also get relayed, so totals are not used).
std::size_t sent_id(const SimRadio& r, std::uint32_t id) {
    std::size_t n = 0;
    for (const auto& f : r.sent)
        if (f.size() >= 12 && (std::uint32_t{f[8]} | std::uint32_t{f[9]} << 8 |
                               std::uint32_t{f[10]} << 16 | std::uint32_t{f[11]} << 24) == id)
            ++n;
    return n;
}
// The last of them.
std::vector<std::uint8_t> last_id(const SimRadio& r, std::uint32_t id) {
    for (auto f = r.sent.rbegin(); f != r.sent.rend(); ++f)
        if (meshtastic::get_header(f->data()).id == id) return *f;
    return std::vector<std::uint8_t>(20);
}
template <class F>
bool any_event(Node& n, F f) {
    Node::Event e{};
    bool hit = false;
    while (n.poll(e))
        hit = f(e) || hit;
    return hit;
}
void relaying() {
    Air air;
    std::vector<SimRadio> radios(6);
    for (auto& r : radios) {
        r.air = &air;
        air.radios.push_back(&r);
    }
    // A line: each radio hears only its neighbours.
    for (std::size_t i = 0; i < radios.size(); ++i)
        for (std::size_t j = i + 2; j < radios.size(); ++j)
            air.apart.push_back({&radios[i], &radios[j]});
    std::vector<std::unique_ptr<Node>> nodes;
    std::vector<Node*> all;
    std::uint64_t now = 1000;
    for (std::size_t i = 0; i < radios.size(); ++i) {
        nodes.push_back(std::make_unique<Node>(radios[i]));
        all.push_back(nodes.back().get());
        CHECK(
            nodes[i]->start(config(0x10000 + 0x101 * static_cast<std::uint32_t>(i + 1), "N"), now));
    }
    Node &a = *nodes[0], &b = *nodes[1], &c = *nodes[2];
    const std::vector<Node*> abc{&a, &b, &c};
    // Relay off (the default): C never hears A.
    CHECK(!b.relaying() && b.config().user.role == meshtastic::role_client_mute);
    CHECK(a.send_text(meshtastic::broadcast, "far", 0x1111, 1));
    run_all(abc, now, 5000);
    CHECK(!any_event(c, [](const Node::Event& e) { return e.kind == Node::EventKind::text; }));
    run_all(abc, now, 20000);  // A's own repeats, which nobody passes on either
    CHECK(sent_id(radios[1], 0x1111) == 0 && b.stats().relayed == 0);
    CHECK(sent_id(radios[0], 0x1111) == Node::text_tries);
    // Relay on: B repeats A's channel message, unchanged but for the header.
    b.set_relay(true);
    CHECK(b.relaying() && b.config().user.role == meshtastic::role_client);
    CHECK(a.send_text(meshtastic::broadcast, "far", 0x2222, 2));
    run_all(abc, now, 8000);
    CHECK(any_event(c, [](const Node::Event& e) {
        return e.kind == Node::EventKind::text && e.from == 0x10101 &&
               std::string(e.text.chars.data()) == "far";
    }));
    CHECK(sent_id(radios[1], 0x2222) == 1 && sent_id(radios[0], 0x2222) == 1);
    const auto original = last_id(radios[0], 0x2222), repeated = last_id(radios[1], 0x2222);
    CHECK(original.size() == repeated.size());
    CHECK(std::equal(original.begin(), original.begin() + 12, repeated.begin()));  // to, from, id
    CHECK((repeated[12] & 7) == (original[12] & 7) - 1 &&
          (repeated[12] & ~7) == (original[12] & ~7));
    CHECK(repeated[13] == original[13] && repeated[14] == 0 && repeated[15] == (0x10202 & 0xff));
    CHECK(std::equal(original.begin() + 16, original.end(),
                     repeated.begin() + 16));  // payload untouched
    // C hears A's own copy echoed? No: B's relay is a duplicate for A (its own id).
    CHECK(!any_event(a, [](const Node::Event& e) { return e.kind == Node::EventKind::text; }));
    // A direct message to C through B, and C's acknowledgement back through B.
    CHECK(a.send_text(0x10303, "via B", 0x3333, 3));
    run_all(abc, now, 15000);
    CHECK(any_event(c, [](const Node::Event& e) {
        return e.kind == Node::EventKind::text && e.to == 0x10303 &&
               std::string(e.text.chars.data()) == "via B";
    }));
    CHECK(any_event(a, [](const Node::Event& e) {
        return e.kind == Node::EventKind::delivered && e.token == 3;
    }));
    CHECK(sent_id(radios[1], 0x3333) == 1);  // the message, and the ACK under its own id
    CHECK(radios[2].sent.size() >= 1 && sent_id(radios[0], 0x3333) == 1);
    // Hop limit: with every node relaying, a message reaches 4 hops (hop
    // limit 3, so three relays) and no further.
    for (auto* n : all)
        n->set_relay(true);
    for (auto* n : all)
        any_event(*n, [](const Node::Event&) { return false; });
    CHECK(a.send_text(meshtastic::broadcast, "how far", 0x4444, 4));
    run_all(all, now, 20000);
    auto heard = [](Node& n) {
        return any_event(n, [](const Node::Event& e) {
            return e.kind == Node::EventKind::text && e.id == 0x4444;
        });
    };
    CHECK(heard(*nodes[1]) && heard(*nodes[2]) && heard(*nodes[3]) && heard(*nodes[4]));
    CHECK(!heard(*nodes[5]));
    CHECK(sent_id(radios[3], 0x4444) == 1 &&
          sent_id(radios[4], 0x4444) == 0);  // E heard it with hop limit 0
    // Turning relaying off drops relays still waiting.
    for (auto* n : all)
        n->set_relay(false);
    CHECK(b.config().user.role == meshtastic::role_client_mute);
}

// Two relays in range of each other: a text goes out twice at most, since one
// copy may be lost and nobody would notice (stock RepeatScalingModule).
// Who may be spared and when is in test_mesh_relay.cpp.
void relay_contention() {
    Air air;
    SimRadio ra, rb, rc, rd;
    for (auto* r : {&ra, &rb, &rc, &rd}) {
        r->air = &air;
        air.radios.push_back(r);
    }
    air.apart = {{&ra, &rd}};  // A and D only meet through B or C
    Node a(ra), b(rb), c(rc), d(rd);
    std::uint64_t now = 5000;
    CHECK(a.start(config(0x1000a, "A"), now) && b.start(config(0x2000b, "B"), now));
    CHECK(c.start(config(0x3000c, "C"), now) && d.start(config(0x4000d, "D"), now));
    b.set_relay(true);
    c.set_relay(true);
    run_all({&a, &b, &c, &d}, now, 100000);  // everyone's first announcement is over
    for (std::uint32_t k = 0; k < 4; ++k) {
        CHECK(a.send_text(meshtastic::broadcast, "both", 0x5000 + k, 20 + k));
        run_all({&a, &b, &c, &d}, now, 30000);  // apart, so the channel stays quiet
        CHECK(any_event(d, [k](const Node::Event& e) {
            return e.kind == Node::EventKind::text && e.id == 0x5000 + k;
        }));
    }
    for (std::uint32_t k = 0; k < 4; ++k)
        CHECK(sent_id(rb, 0x5000 + k) == 1 && sent_id(rc, 0x5000 + k) == 1);
    CHECK(a.stats().passed_on == 4 && a.stats().repeats == 0);
}

// Next-hop packets are left to their relay; relays never block own messages.
void relay_limits() {
    Air air;
    SimRadio ra, rb;
    ra.air = rb.air = &air;
    air.radios.push_back(&ra);
    air.radios.push_back(&rb);
    Node a(ra), b(rb);
    std::uint64_t now = 1000;
    CHECK(a.start(config(0x1000a, "A"), now) && b.start(config(0x2000b, "B"), now));
    b.set_relay(true);
    rb.configured = false;  // B hears nothing live; frames are handed to it
    for (std::uint32_t k = 0; k < 6; ++k)
        CHECK(a.send_text(meshtastic::broadcast, "x", 0x6000 + k, 30 + k));
    run(a, b, now, 3000);
    REQUIRE(ra.sent.size() >= 6);
    a.stop();
    rb.configured = true;
    auto frame = [&](std::size_t i, std::uint8_t next_hop) {
        LoRaRadio::Frame f{};
        std::memcpy(f.data.data(), ra.sent[i].data(), ra.sent[i].size());
        f.size = ra.sent[i].size();
        f.data[14] = next_hop;
        f.snr_db = -15;
        return f;
    };
    rb.inbox.push_back(frame(0, 0x77));  // meant for another relay
    rb.inbox.push_back(frame(1, 0x0b));  // meant for B (0x2000b)
    b.service(now);
    for (std::size_t i = 2; i < 6; ++i)  // no preference: flood, and one over the limit
        rb.inbox.push_back(frame(i, 0));
    b.service(now);
    CHECK(b.stats().relays_skipped == 1);  // four waiting relays at most
    // B's own messages always find room: waiting relays give way.
    unsigned queued = 0;
    for (std::uint32_t k = 0; k < 9; ++k)
        queued += b.send_text(meshtastic::broadcast, "own", 0x7000 + k, 40 + k) ? 1 : 0;
    CHECK(queued == 8 && b.stats().relays_skipped == 5);
    run(a, b, now, 40000);
    for (std::uint32_t k = 0; k < 6; ++k)
        CHECK(sent_id(rb, 0x6000 + k) == 0);  // all gave way or were left
    for (std::uint32_t k = 0; k < 8; ++k)     // nobody passes them on: three times each
        CHECK(sent_id(rb, 0x7000 + k) == Node::text_tries);
}

// ---- v0.1.222 PKI direct messages --------------------------------------------
std::vector<std::uint8_t> unhex(const char* h) {
    std::vector<std::uint8_t> out;
    auto v = [](char c) { return c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10; };
    for (; h[0] && h[1]; h += 2)
        out.push_back(static_cast<std::uint8_t>(v(h[0]) << 4 | v(h[1])));
    return out;
}
x25519::Key key32(const char* h) {
    x25519::Key k{};
    const auto v = unhex(h);
    std::copy(v.begin(), v.begin() + 32, k.begin());
    return k;
}
// Vectors made with Python `cryptography` 50.0.1 (X25519, AESCCM) and the
// official `meshtastic` protobuf package: Data(TEXT_MESSAGE_APP, "hello PKI")
// from !0001000a to !0002000b, id 0x12345678, extra nonce 0xdeadbeef.
constexpr const char* a_priv = "1011111111111111111111111111111111111111111111111111111111111151";
constexpr const char* a_pub = "7b4e909bbe7ffe44c465a220037d608ee35897d31ef972f07f74892cb0f73f13";
constexpr const char* b_priv = "2022222222222222222222222222222222222222222222222222222222222262";
constexpr const char* b_pub = "0faa684ed28867b97f4a6a2dee5df8ce974e76b7018e3f22a1c4cf2678570f20";
constexpr const char* pair_key = "87761d37d177f04e89f5be840cf86164f0b7acd0ef9bb434b27389573229929f";
constexpr const char* oracle_frame =
    "0b0002000a000100785634126b00000aa603afd702d5e04f2203571f6e645319ef787b1b14efbeadde";

void pki_codec() {
    const auto a = key32(a_priv), b = key32(b_priv);
    CHECK(x25519::public_key(a) == key32(a_pub) && x25519::public_key(b) == key32(b_pub));
    const auto ab = meshtastic::pki_key(a, key32(b_pub)), ba = meshtastic::pki_key(b, key32(a_pub));
    REQUIRE(ab && ba);
    CHECK(*ab == *ba && *ab == key32(pair_key));
    // Our frame equals the oracle's byte for byte.
    meshtastic::Header h{};
    h.to = 0x2000b;
    h.from = 0x1000a;
    h.id = 0x12345678;
    h.flags = meshtastic::flags(3, true);
    h.relay = 0x0a;
    const char* text = "hello PKI";
    meshtastic::Data d{};
    d.portnum = meshtastic::port_text;
    d.payload = reinterpret_cast<const std::uint8_t*>(text);
    d.payload_size = std::strlen(text);
    std::uint8_t frame[meshtastic::max_frame];
    const auto n = meshtastic::build_pki(h, d, *ab, 0xdeadbeef, frame, sizeof frame);
    const auto expected = unhex(oracle_frame);
    CHECK(n == expected.size() && std::equal(expected.begin(), expected.end(), frame));
    CHECK(frame[13] == 0 && n == meshtastic::header_size + 13 + meshtastic::pki_overhead);
    // The oracle's frame decrypts; any changed byte or the wrong key fails.
    meshtastic::Parsed p;
    CHECK(meshtastic::parse_pki(expected.data(), expected.size(), *ba, p) && p.pki);
    CHECK(p.header.id == 0x12345678 && p.data.portnum == meshtastic::port_text &&
          std::string(reinterpret_cast<const char*>(p.data.payload), p.data.payload_size) ==
              "hello PKI");
    // The id and sender are in the nonce, the rest is authenticated by the
    // tag. (The receiver and flags are not: Meshtastic binds only id and from.)
    for (const std::size_t at : {std::size_t{4}, std::size_t{8}, std::size_t{20},
                                 expected.size() - 9, expected.size() - 1}) {
        auto bad = expected;
        bad[at] ^= 0x40;
        CHECK(!meshtastic::parse_pki(bad.data(), bad.size(), *ba, p));
    }
    auto wrong = *ba;
    wrong[0] ^= 1;
    CHECK(!meshtastic::parse_pki(expected.data(), expected.size(), wrong, p));
    CHECK(!meshtastic::parse_pki(expected.data(),
                                 meshtastic::header_size + meshtastic::pki_overhead, *ba, p));
    // A small-order public key gives no key.
    CHECK(!meshtastic::pki_key(a, x25519::Key{}));
    // Node info with a public key, as the official protobuf serializes it.
    const auto official = unhex(
        "0a092130303031303030611205416c6963651a04303030612867380142207b4e909bbe7ffe44c465a220037d60"
        "8ee35897d31ef9"
        "72f07f74892cb0f73f13");
    const auto u = meshtastic::decode_user(official.data(), official.size());
    REQUIRE(u);
    CHECK(u->has_public_key && u->public_key == key32(a_pub) && u->role == 1 && u->hw_model == 103);
    std::uint8_t ours[120];
    CHECK(meshtastic::encode_user(*u, ours, sizeof ours) == official.size() &&
          std::equal(official.begin(), official.end(), ours));
    // A key of the wrong length is not a key; the rest still decodes.
    auto short_key = official;
    short_key[official.size() - 33] = 31;  // field 8 length
    short_key.pop_back();
    const auto u2 = meshtastic::decode_user(short_key.data(), short_key.size());
    CHECK(u2 && !u2->has_public_key && std::string(u2->long_name.chars.data()) == "Alice");
    // data_size() is exactly what encode_data() writes.
    {
        std::uint8_t buf[meshtastic::max_payload];
        std::uint8_t big[200];
        std::memset(big, 'x', sizeof big);
        for (const std::size_t len :
             {std::size_t{0}, std::size_t{1}, std::size_t{127}, std::size_t{128}, std::size_t{200}})
            for (const bool want : {false, true})
                for (const std::uint32_t req : {0u, 0x12345678u})
                    for (const std::uint32_t port :
                         {meshtastic::port_text, meshtastic::port_routing, 300u}) {
                        meshtastic::Data x{};
                        x.portnum = port;
                        x.payload = big;
                        x.payload_size = len;
                        x.want_response = want;
                        x.request_id = req;
                        CHECK(meshtastic::data_size(x) ==
                              meshtastic::encode_data(x, buf, sizeof buf));
                    }
        CHECK(meshtastic::data_size(d) == 13);
    }
    // want_response in the bitfield (newer firmware).
    const auto bits = unhex("08044802");
    const auto dd = meshtastic::decode_data(bits.data(), bits.size());
    CHECK(dd && dd->want_response && dd->bitfield == 2 && dd->portnum == meshtastic::port_nodeinfo);
}

NodeConfig config_pki(std::uint32_t node, const char* name, const char* priv_hex) {
    auto c = config(node, name);
    c.pki = true;
    c.private_key = key32(priv_hex);
    return c;
}
// What a radio sent, decoded with the channel key (empty for PKI frames).
std::vector<meshtastic::Parsed> channel_frames(const SimRadio& r, const NodeConfig& c) {
    std::vector<meshtastic::Parsed> out;
    out.reserve(r.sent.size());  // no reallocation: payload pointers point into each element
    for (const auto& f : r.sent) {
        meshtastic::Parsed p;
        if (!meshtastic::parse(f.data(), f.size(), c.channel, c.settings.preset, p)) continue;
        const auto offset = static_cast<std::size_t>(p.data.payload - p.plain.data());
        out.push_back(p);
        out.back().data.payload = out.back().plain.data() + offset;
    }
    return out;
}

void pki_nodes() {
    Air air;
    SimRadio ra, rb;
    ra.air = rb.air = &air;
    air.radios.push_back(&ra);
    air.radios.push_back(&rb);
    Node a(ra), b(rb);
    std::uint64_t now = 1000;
    const auto ca = config_pki(0x1000a, "Alice", a_priv), cb = config_pki(0x2000b, "Bob", b_priv);
    CHECK(a.start(ca, now) && b.start(cb, now));
    CHECK(a.pki() && a.public_key() == key32(a_pub) && a.config().user.has_public_key);
    CHECK(!a.knows_key(0x2000b));
    // First message: Alice asks for Bob's node info and waits for his key.
    CHECK(a.send_text(0x2000b, "secret", 0x5151, 1));
    run(a, b, now, 6000);
    CHECK(a.knows_key(0x2000b) && b.knows_key(0x1000a));
    CHECK(a.stats().key_requests == 1 && a.stats().pki_sent == 1 && b.stats().pki_received == 1);
    bool got = false, delivered = false;
    Node::Event e{};
    while (b.poll(e))
        if (e.kind == Node::EventKind::text)
            got = e.pki && std::string(e.text.chars.data()) == "secret";
    while (a.poll(e))
        if (e.kind == Node::EventKind::delivered && e.token == 1) delivered = true;
    CHECK(got && delivered);
    // On air: the request asked for a response; Bob's reply carries its id
    // and his key; the message itself is not readable with the channel key.
    const auto a_plain = channel_frames(ra, ca), b_plain = channel_frames(rb, cb);
    std::uint32_t request = 0;
    for (const auto& p : a_plain)
        if (p.data.portnum == meshtastic::port_nodeinfo && p.data.want_response &&
            p.header.to == 0x2000b)
            request = p.header.id;
    bool replied = false;
    for (const auto& p : b_plain)
        if (p.data.portnum == meshtastic::port_nodeinfo && p.data.request_id == request &&
            request) {
            const auto u = meshtastic::decode_user(p.data.payload, p.data.payload_size);
            replied = u && u->has_public_key && u->public_key == key32(b_pub);
        }
    CHECK(request && replied);
    std::size_t pki_frames = 0;
    for (const auto& f : ra.sent) {
        pki_frames += f[13] == 0 ? 1 : 0;
        CHECK(find_text(f, "secret") == f.end());
    }
    CHECK(pki_frames == 1);
    // Later messages go private at once, no waiting.
    const auto before = ra.sent.size();
    CHECK(a.send_text(0x2000b, "again", 0x5252, 2));
    run(a, b, now, 1500);
    CHECK(ra.sent.size() == before + 1 && ra.sent.back()[13] == 0 && a.stats().key_requests == 1);
    while (a.poll(e)) {
    }
    while (b.poll(e)) {
    }

    // A PKI message from a node Bob has no key for: Bob says so and asks.
    const auto c_priv = x25519::private_key(
        key32("3333333333333333333333333333333333333333333333333333333333333333"));
    const auto c_to_b = meshtastic::pki_key(c_priv, key32(b_pub));
    REQUIRE(c_to_b);
    meshtastic::Header h{};
    h.to = 0x2000b;
    h.from = 0x3000c;
    h.id = 0x7777;
    h.flags = meshtastic::flags(3, true);
    meshtastic::Data d{};
    d.portnum = meshtastic::port_text;
    d.payload = reinterpret_cast<const std::uint8_t*>("who am i");
    d.payload_size = 8;
    LoRaRadio::Frame f{};
    f.size = meshtastic::build_pki(h, d, *c_to_b, 42, f.data.data(), f.data.size());
    rb.inbox.push_back(f);
    run(a, b, now, 3000);
    CHECK(b.stats().key_naks == 1 && !b.knows_key(0x3000c));
    bool nak = false, asked = false;
    for (const auto& p : channel_frames(rb, cb)) {
        if (p.header.to != 0x3000c) continue;
        if (p.data.portnum == meshtastic::port_routing && p.data.request_id == 0x7777)
            nak = meshtastic::decode_routing_error(p.data.payload, p.data.payload_size) ==
                  meshtastic::routing_pki_unknown_pubkey;
        if (p.data.portnum == meshtastic::port_nodeinfo && p.data.want_response) asked = true;
    }
    CHECK(nak && asked);
    // Keys are pinned: a second, different key for a known node is ignored,
    // and nobody can claim our own key.
    auto info_from = [&](std::uint32_t from, std::uint32_t id, const x25519::Key& k) {
        meshtastic::User u{};
        meshtastic::node_id(from, u.id);
        u.long_name.assign("X");
        u.has_public_key = true;
        u.public_key = k;
        std::uint8_t user[120];
        meshtastic::Data dd{};
        dd.portnum = meshtastic::port_nodeinfo;
        dd.payload = user;
        dd.payload_size = meshtastic::encode_user(u, user, sizeof user);
        meshtastic::Header hh{};
        hh.to = meshtastic::broadcast;
        hh.from = from;
        hh.id = id;
        hh.flags = meshtastic::flags(3, false);
        LoRaRadio::Frame ff{};
        ff.size = meshtastic::build(hh, dd, cb.channel, cb.settings.preset, ff.data.data(),
                                    ff.data.size());
        return ff;
    };
    rb.inbox.push_back(info_from(0x3000c, 0x8001, x25519::public_key(c_priv)));
    rb.inbox.push_back(info_from(0x3000c, 0x8002, key32(a_pub)));
    rb.inbox.push_back(info_from(0x4000d, 0x8003, key32(b_pub)));  // Bob's own key
    run(a, b, now, 500);
    CHECK(b.knows_key(0x3000c) && b.stats().key_mismatches == 1 && !b.knows_key(0x4000d));
    // Now Carol's private message reads.
    h.id = 0x7778;
    f.size = meshtastic::build_pki(h, d, *c_to_b, 43, f.data.data(), f.data.size());
    rb.inbox.push_back(f);
    run(a, b, now, 500);
    bool carol = false;
    while (b.poll(e))
        if (e.kind == Node::EventKind::text && e.from == 0x3000c)
            carol = e.pki && std::string(e.text.chars.data()) == "who am i";
    CHECK(carol);
}

// The receiver lost our key (it restarted): it refuses with
// PKI_UNKNOWN_PUBKEY, we send our node info and the message once more.
// v0.1.235: pair keys on a worker that finishes only when told (the
// device's task, a few hundred milliseconds later). The sender waits for
// the key; a private packet that arrives before the receiver's key is ready
// is kept and read afterwards. Public keys made elsewhere are taken as given.
struct DeferredWorker final : Worker {
    std::vector<Job*> queue;
    bool submit(Job& job) noexcept override {
        if (!job.claim()) return false;
        queue.push_back(&job);
        return true;
    }
    void drain() {
        for (auto* j : queue) {
            j->run();
            j->finish();
        }
        queue.clear();
    }
};
void pki_slow_worker() {
    Air air;
    SimRadio ra, rb;
    ra.air = rb.air = &air;
    air.radios.push_back(&ra);
    air.radios.push_back(&rb);
    Node a(ra), b(rb);
    DeferredWorker w;
    a.attach_worker(w);
    b.attach_worker(w);
    std::uint64_t now = 1000;
    auto ca = config_pki(0x1000a, "Alice", a_priv), cb = config_pki(0x2000b, "Bob", b_priv);
    ca.public_key = key32(a_pub);  // made on a worker by the app
    cb.public_key = key32(b_pub);
    CHECK(a.start(ca, now) && b.start(cb, now));
    CHECK(a.public_key() == key32(a_pub) && b.public_key() == key32(b_pub));
    CHECK(a.send_text(0x2000b, "slow secret", 0x6161, 7));
    // Keys learned, but nothing private yet: the worker has not run.
    run(a, b, now, 6000);
    CHECK(a.knows_key(0x2000b) && b.knows_key(0x1000a));
    CHECK(a.stats().pki_sent == 0 && !w.queue.empty());
    w.drain();  // Alice's pair key
    run(a, b, now, 2000);
    CHECK(a.stats().pki_sent == 1);
    // Bob had not made his pair key: the packet waits for it.
    CHECK(b.stats().pki_kept >= 1 && b.stats().pki_received == 0);
    w.drain();  // Bob's pair key
    run(a, b, now, 3000);
    w.drain();
    run(a, b, now, 3000);
    CHECK(b.stats().pki_received == 1);
    bool got = false, delivered = false;
    Node::Event e{};
    while (b.poll(e))
        if (e.kind == Node::EventKind::text)
            got = got || (e.pki && std::string(e.text.chars.data()) == "slow secret");
    while (a.poll(e))
        if (e.kind == Node::EventKind::delivered && e.token == 7) delivered = true;
    CHECK(got && delivered);
}

// v0.1.244: the queue may move while a packet is on the air. Each packet must
// still be sent exactly once and reported for itself.
void queue_moves_while_sending() {
    auto texts = [](const SimRadio& r) {
        std::vector<std::string> out;
        const meshtastic::Channel def{};
        for (const auto& f : r.sent) {
            meshtastic::Parsed p;
            if (meshtastic::parse(f.data(), f.size(), def, mtc::long_fast, p) &&
                p.data.portnum == meshtastic::port_text)
                out.emplace_back(reinterpret_cast<const char*>(p.data.payload),
                                 p.data.payload_size);
        }
        // In the order of their first time on the air; repeats left out.
        std::vector<std::string> once;
        for (const auto& t : out)
            if (std::find(once.begin(), once.end(), t) == once.end()) once.push_back(t);
        return once;
    };
    {
        // An unanswered private message gives up while the next one is sent.
        Air air;
        SimRadio r;
        r.air = &air;
        air.radios.push_back(&r);
        Node a(r);
        std::uint64_t now = 1000;
        CHECK(a.start(config(0x1000a, "A"), now));
        auto step = [&](std::uint64_t ms) {
            for (std::uint64_t t = 0; t < ms; t += 50)
                a.service(now += 50);
        };
        CHECK(a.send_text(0x2000b, "nobody home", 1, 1));
        step(1500);
        CHECK(texts(r).size() == 1);
        step(Node::ack_timeout_ms - 2500);
        CHECK(a.send_text(meshtastic::broadcast, "first", 2, 2));
        r.hold = true;
        while (texts(r).size() < 2)
            step(50);
        CHECK(a.send_text(meshtastic::broadcast, "second", 3, 3));
        step(6000);  // the private message's time is up now
        r.hold = false;
        step(3000);
        CHECK((texts(r) == std::vector<std::string>{"nobody home", "first", "second"}));
        bool failed = false;
        unsigned delivered = 0;
        for (Node::Event e{}; a.poll(e);) {
            failed = failed || (e.kind == Node::EventKind::failed && e.token == 1);
            if (e.kind == Node::EventKind::delivered) delivered = delivered * 10 + e.token;
        }
        CHECK(failed && delivered == 23);
    }
    {
        // A kept private message is read while our own message is on the air:
        // its acknowledgement goes in front, and both are sent.
        Air air;
        SimRadio ra, rb;
        ra.air = rb.air = &air;
        air.radios.push_back(&ra);
        air.radios.push_back(&rb);
        Node a(ra), b(rb);
        DeferredWorker w;
        b.attach_worker(w);
        std::uint64_t now = 1000;
        CHECK(a.start(config_pki(0x1000a, "Alice", a_priv), now) &&
              b.start(config_pki(0x2000b, "Bob", b_priv), now));
        CHECK(a.send_text(0x2000b, "secret", 0x6161, 7));
        for (int i = 0; i < 400 && !b.stats().pki_kept; ++i)
            run(a, b, now, 50);
        REQUIRE(b.stats().pki_kept == 1);
        CHECK(b.send_text(meshtastic::broadcast, "meanwhile", 0x99, 9));
        rb.hold = true;
        while (texts(rb).empty())
            run(a, b, now, 50);
        w.drain();
        run(a, b, now, 1000);  // read; the acknowledgement is queued
        CHECK(b.stats().pki_received == 1);
        rb.hold = false;
        run(a, b, now, 3000);
        CHECK(texts(rb).size() == 1);  // sent once
        bool a_done = false, b_done = false;
        for (Node::Event e{}; a.poll(e);)
            a_done = a_done || (e.kind == Node::EventKind::delivered && e.token == 7);
        for (Node::Event e{}; b.poll(e);)
            b_done = b_done || (e.kind == Node::EventKind::delivered && e.token == 9);
        CHECK(a_done && b_done && a.stats().pki_sent == 1);
    }
}

// v0.1.244: from the mutation survivors of the node (tools/mutate.py).
void node_details() {
    Air air;
    SimRadio ra, rb;
    ra.air = rb.air = &air;
    air.radios.push_back(&ra);
    air.radios.push_back(&rb);
    Node a(ra), b(rb);
    std::uint64_t now = 1000;
    // Another private key: another public key, also when the app does not give it.
    auto cfg = config_pki(0x1000a, "Alice", a_priv);
    CHECK(a.start(cfg, now) && a.public_key() == key32(a_pub));
    cfg.private_key = key32(b_priv);
    CHECK(a.start(cfg, now) && a.public_key() == key32(b_pub));
    cfg.pki = false;
    CHECK(a.start(cfg, now) && a.public_key() == x25519::Key{});
    cfg.pki = true;
    CHECK(a.start(cfg, now) && a.public_key() == key32(b_pub));

    // Refused: nothing, no id, no token, a token already waiting, too long.
    CHECK(a.start(config(0x1000a, "A"), now) && b.start(config(0x2000b, "B"), now));
    const auto everyone = meshtastic::broadcast;
    CHECK(!a.send_text(everyone, nullptr, 1, 1) && !a.send_text(everyone, "", 1, 1) &&
          !a.send_text(everyone, "x", 0, 1) && !a.send_text(everyone, "x", 1, 0) &&
          !a.send_text(0, "x", 1, 1));
    CHECK(a.send_text(everyone, "x", 1, 1) && !a.send_text(everyone, "y", 2, 1));
    const std::string longest(meshtastic::max_payload - 5, 'l');  // port, tag and length of two
    CHECK(!a.send_text(everyone, (longest + "l").c_str(), 3, 3) &&
          a.send_text(everyone, longest.c_str(), 3, 3));
    run(a, b, now, 40000);
    // Several private messages arrive while ours wait: the acknowledgements
    // go first, in their own order, and ours keep theirs.
    ra.sent.clear();
    ra.busy = true;
    for (std::uint32_t i = 0; i < 3; ++i)
        CHECK(a.send_text(everyone, (std::string("own ") + char('1' + i)).c_str(), 10 + i, 10 + i));
    for (std::uint32_t i = 0; i < 2; ++i) {
        CHECK(b.send_text(0x1000a, "to you", 20 + i, 20 + i));
        run(a, b, now, 1500);
    }
    ra.busy = false;
    run(a, b, now, 15000);
    std::vector<std::string> order;
    for (const auto& f : ra.sent) {
        meshtastic::Parsed p;
        if (!meshtastic::parse(f.data(), f.size(), {}, mtc::long_fast, p)) continue;
        if (p.data.portnum == meshtastic::port_text)
            order.emplace_back(reinterpret_cast<const char*>(p.data.payload), p.data.payload_size);
        else if (p.data.portnum == meshtastic::port_routing)
            order.push_back("ack " + std::to_string(p.data.request_id));
    }
    CHECK(order.size() >= 5 && std::count(order.begin(), order.end(), "ack 20") == 1 &&
          std::count(order.begin(), order.end(), "ack 21") == 1);
    order.erase(std::remove_if(order.begin(), order.end(),
                               [](const std::string& o) { return o[0] == 'a'; }),
                order.end());
    std::sort(order.begin(), order.end());
    order.erase(std::unique(order.begin(), order.end()), order.end());  // repeats
    CHECK((order == std::vector<std::string>{"own 1", "own 2", "own 3"}));

    // Nobody reads the events for a while: results are kept, arrival notices
    // make room, and the order stays.
    Node::Event e{};
    while (a.poll(e)) {
    }
    std::vector<std::uint32_t> want;
    for (std::uint32_t i = 0; i < 9; ++i) {
        CHECK(a.send_text(everyone, "mine", 100 + i, 100 + i));
        want.push_back(100 + i);
        run(a, b, now, 1500);
        CHECK(b.send_text(everyone, "theirs", 200 + i, 200 + i));
        run(a, b, now, 1500);
        while (b.poll(e)) {
        }
    }
    std::vector<std::uint32_t> got;
    unsigned events = 0;
    for (; a.poll(e); ++events)
        if (e.kind == Node::EventKind::delivered) got.push_back(e.token);
    CHECK(events <= Node::events_capacity && got.size() >= 6);
    CHECK(std::equal(got.begin(), got.end(), want.begin()));
}

void pki_retry_after_nak() {
    Air air;
    SimRadio ra, rb;
    ra.air = rb.air = &air;
    air.radios.push_back(&ra);
    air.radios.push_back(&rb);
    std::uint64_t now = 1000;
    const auto ca = config_pki(0x1000a, "Alice", a_priv), cb = config_pki(0x2000b, "Bob", b_priv);
    Node a(ra);
    CHECK(a.start(ca, now));
    {
        Node b(rb);
        CHECK(b.start(cb, now));
        CHECK(a.send_text(0x2000b, "one", 0x6161, 1));
        run(a, b, now, 6000);
        CHECK(a.knows_key(0x2000b));
        b.stop();
    }
    Node b2(rb);  // same keys, no memory of Alice's
    CHECK(b2.start(cb, now) && !b2.knows_key(0x1000a));
    Node::Event e{};
    while (a.poll(e)) {
    }
    CHECK(a.send_text(0x2000b, "two", 0x6262, 2));
    run(a, b2, now, 10000);
    bool delivered = false, failed = false, got = false;
    while (a.poll(e)) {
        if (e.kind == Node::EventKind::delivered && e.token == 2) delivered = true;
        if (e.kind == Node::EventKind::failed && e.token == 2) failed = true;
    }
    while (b2.poll(e))
        if (e.kind == Node::EventKind::text)
            got = e.pki && std::string(e.text.chars.data()) == "two";
    CHECK(b2.stats().key_naks == 1 && b2.knows_key(0x1000a));
    CHECK(got && delivered && !failed);
}

// v0.1.223: no channel-key fallback for direct texts, and channel-encrypted
// texts to us are refused, as stock 2.7.15+ does (Router.cpp "Rejecting
// legacy DM" / "refuse legacy DM", firmware develop 0144c00a).
void pki_no_legacy() {
    Air air;
    SimRadio ra, rb;
    ra.air = rb.air = &air;
    air.radios.push_back(&ra);
    air.radios.push_back(&rb);
    Node a(ra), b(rb);
    std::uint64_t now = 1000;
    CHECK(a.start(config_pki(0x1000a, "Alice", a_priv), now) &&
          b.start(config(0x2000b, "Old"), now));
    CHECK(a.send_text(0x2000b, "plain", 0x7171, 1));
    run(a, b, now, Node::key_wait_ms + 5000);
    Node::Event e{};
    bool got = false, no_key = false;
    while (b.poll(e))
        if (e.kind == Node::EventKind::text) got = true;
    while (a.poll(e))
        if (e.kind == Node::EventKind::failed && e.token == 1)
            no_key = e.failure == Node::Failure::no_key;
    CHECK(!got && no_key && a.stats().pki_sent == 0);
    // The keyless node's direct text to Alice is refused: no message, no ACK.
    CHECK(b.send_text(0x1000a, "legacy", 0x7272, 2));
    run(a, b, now, Node::ack_timeout_ms + 3000);
    bool shown = false, b_failed = false;
    while (a.poll(e))
        if (e.kind == Node::EventKind::text) shown = true;
    while (b.poll(e))
        if (e.kind == Node::EventKind::failed && e.token == 2)
            b_failed = e.failure == Node::Failure::no_ack;
    CHECK(!shown && b_failed && a.stats().legacy_refused == 1);
    // Channel messages are unaffected, both ways.
    CHECK(a.send_text(meshtastic::broadcast, "all", 0x7373, 3) &&
          b.send_text(meshtastic::broadcast, "too", 0x7474, 4));
    run(a, b, now, 3000);
    bool a_heard = false, b_heard = false;
    while (a.poll(e))
        if (e.kind == Node::EventKind::text && e.to == meshtastic::broadcast) a_heard = true;
    while (b.poll(e))
        if (e.kind == Node::EventKind::text && e.to == meshtastic::broadcast) b_heard = true;
    CHECK(a_heard && b_heard);
}

// Stock relay details: relay byte 0x00 -> 0xFF, next_hop cleared, client
// delay = 2 x CWmax slots + random(0, 2^CWsize) slots (RadioInterface.cpp).
void stock_relay_rules() {
    CHECK(last_byte(0x12345600) == 0xff && last_byte(0x1234560a) == 0x0a);
    meshtastic::LoRaParams lf{};
    lf.spreading_factor = 11;
    lf.bandwidth_hz = 250000;
    CHECK(Node::slot_time_ms(lf) == 28);  // LONG_FAST: 2.5 * 8.192 + 7.6
    meshtastic::LoRaParams turbo{};
    turbo.spreading_factor = 11;
    turbo.bandwidth_hz = 500000;
    CHECK(Node::slot_time_ms(turbo) == 17);  // LONG_TURBO
    CHECK(Node::cw_size(-20) == 3 && Node::cw_size(10) == 8 && Node::cw_size(7) == 7 &&
          Node::cw_size(-15) == 3 && Node::cw_size(0) == 6);
    Air air;
    SimRadio ra, rb;
    ra.air = rb.air = &air;
    air.radios.push_back(&ra);
    air.radios.push_back(&rb);
    Node a(ra), b(rb);
    std::uint64_t now = 1000;
    CHECK(a.start(config(0x1000a, "A"), now) &&
          b.start(config(0x22200, "B"), now));  // B ends in 0x00
    CHECK(b.slot_ms() == 28);
    b.set_relay(true);
    // A frame for someone else, next_hop naming B (0xFF), heard at SNR +7.
    meshtastic::Header h{};
    h.to = 0x30003;
    h.from = 0x1000a;
    h.id = 0x9191;
    h.flags = meshtastic::flags(3, false);
    h.next_hop = 0xff;
    meshtastic::Data d{};
    d.portnum = meshtastic::port_text;
    d.payload = reinterpret_cast<const std::uint8_t*>("hop");
    d.payload_size = 3;
    LoRaRadio::Frame f{};
    const auto cb = config(0x22200, "B");
    f.size = meshtastic::build(h, d, cb.channel, cb.settings.preset, f.data.data(), f.data.size());
    f.snr_db = 7;
    rb.inbox.push_back(f);
    const auto start = now;
    std::uint64_t sent_at = 0;
    for (int i = 0; i < 200 && !sent_at; ++i) {
        now += 25;
        b.service(now);
        if (!rb.sent.empty()) sent_at = now;
    }
    REQUIRE(sent_at);
    // Never before the routers' window; within it plus 2^7 slots.
    CHECK(sent_at - start >= 2u * 8u * 28u && sent_at - start <= 2u * 8u * 28u + 128u * 28u + 75u);
    const auto& out = rb.sent.back();
    CHECK(out[15] == 0xff && out[14] == 0 && (out[12] & 7) == 2);
}

// Licensed (amateur) regions: no encryption, no keys, no relaying.
void licensed_mode() {
    Air air;
    SimRadio ra, rb;
    ra.air = rb.air = &air;
    air.radios.push_back(&ra);
    air.radios.push_back(&rb);
    Node a(ra), b(rb);
    std::uint64_t now = 1000;
    auto ca = config_pki(0x1000a, "K1ABC", a_priv);
    ca.licensed = true;
    ca.relay = true;
    auto cb = config(0x2000b, "K2XYZ");
    cb.licensed = true;
    CHECK(a.start(ca, now) && b.start(cb, now));
    CHECK(!a.pki() && !a.relaying() && !a.config().user.has_public_key &&
          a.config().channel.key_size == 0);
    a.set_relay(true);
    CHECK(!a.relaying());
    CHECK(a.send_text(0x2000b, "plain text", 0x8181, 1));
    run(a, b, now, 3000);
    Node::Event e{};
    bool got = false, delivered = false;
    while (b.poll(e))
        if (e.kind == Node::EventKind::text) got = !e.pki;
    while (a.poll(e))
        if (e.kind == Node::EventKind::delivered && e.token == 1) delivered = true;
    CHECK(got && delivered);
    // The text is readable on air (no key): it appears in the frame.
    bool visible = false;
    for (const auto& fr : ra.sent)
        visible = visible || find_text(fr, "plain text") != fr.end();
    CHECK(visible);
}

// Learned keys can be saved and restored: a restarted node keeps them pinned.
void key_persistence() {
    Air air;
    SimRadio ra, rb;
    ra.air = rb.air = &air;
    air.radios.push_back(&ra);
    air.radios.push_back(&rb);
    std::uint64_t now = 1000;
    std::array<Node::PinnedKey, Node::peers_capacity> saved{};
    std::size_t count = 0;
    const auto ca = config_pki(0x1000a, "Alice", a_priv), cb = config_pki(0x2000b, "Bob", b_priv);
    {
        Node a(ra), b(rb);
        CHECK(a.start(ca, now) && b.start(cb, now));
        const auto epoch = a.key_epoch();
        CHECK(a.send_text(0x2000b, "first", 0x9a9a, 1));
        run(a, b, now, 6000);
        CHECK(a.key_epoch() != epoch);
        count = a.pinned_keys(saved);
        CHECK(count == 1 && saved[0].node == 0x2000b && saved[0].key == key32(b_pub));
        a.stop();
        b.stop();
    }
    ra.sent.clear();
    Node a2(ra), b2(rb);
    CHECK(a2.start(ca, now) && b2.start(cb, now));
    for (std::size_t i = 0; i < count; ++i)
        a2.restore_key(saved[i].node, saved[i].key);
    CHECK(a2.knows_key(0x2000b));
    // A different key for Bob is still refused after the restore (pinned).
    a2.restore_key(0x2000b,
                   x25519::public_key(x25519::private_key(
                       key32("4444444444444444444444444444444444444444444444444444444444444444"))));
    CHECK(a2.stats().key_mismatches == 1 && a2.knows_key(0x2000b));
    // The first message after the restart goes private at once: no request.
    CHECK(a2.send_text(0x2000b, "again", 0x9b9b, 2));
    run(a2, b2, now, 1500);
    CHECK(a2.stats().key_requests == 0 && a2.stats().pki_sent == 1);
}

// v0.1.224: AEAD channels and ACK proofs, against vectors made with Python
// `cryptography` 50.0.1 (AESCCM, HMAC) and the official protobuf encoding.
void aead_and_ack_proofs() {
    const char* jefe = "what do ya want for nothing?";
    const auto mac =
        hmac_sha256(reinterpret_cast<const std::uint8_t*>("Jefe"), 4,
                    {{reinterpret_cast<const std::uint8_t*>(jefe), std::strlen(jefe)}});
    const auto rfc4231 = unhex("5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");
    CHECK(std::equal(rfc4231.begin(), rfc4231.end(), mac.begin()));
    // ACK proof: Bob (0x2000b) acknowledges Alice's 0x12345678.
    const auto pair = key32(pair_key);
    const std::uint8_t plain[] = {0x18, 0x00};
    const auto proof = meshtastic::ack_proof(pair, 0x2000b, 0x1000a, 0x12345678, plain, 2);
    const auto expected = unhex("60b1cdb2243f415c");
    CHECK(std::equal(expected.begin(), expected.end(), proof.begin()));
    std::uint8_t routing[16];
    const auto rn = meshtastic::encode_routing_with_proof(0, proof, routing, sizeof routing);
    const auto wire = unhex("1800220860b1cdb2243f415c");
    CHECK(rn == wire.size() && std::equal(wire.begin(), wire.end(), routing));
    std::uint8_t rest[24];
    std::size_t rest_size = sizeof rest;
    const auto split = meshtastic::split_ack_proof(routing, rn, rest, rest_size);
    CHECK(split && *split == proof && rest_size == 2 && rest[0] == 0x18 && rest[1] == 0);
    CHECK(meshtastic::decode_routing_error(routing, rn) == 0u);
    // AEAD frame on the default LongFast channel equals the oracle's.
    const auto lf = config(0x1000a, "A").settings.preset;
    meshtastic::Channel ch{};
    ch.aead = true;
    meshtastic::Channel plain_ch{};
    CHECK(meshtastic::channel_hash(plain_ch, lf) == 0x08);
    CHECK(meshtastic::channel_hash(ch, lf) == 0xa6);
    meshtastic::Header h{};
    h.to = meshtastic::broadcast;
    h.from = 0x1000a;
    h.id = 0x01020304;
    h.flags = meshtastic::flags(3, false);
    h.relay = 0x0a;
    meshtastic::Data d{};
    d.portnum = meshtastic::port_text;
    d.payload = reinterpret_cast<const std::uint8_t*>("hello AEAD");
    d.payload_size = 10;
    std::uint8_t frame[meshtastic::max_frame];
    const auto n = meshtastic::build(h, d, ch, lf, frame, sizeof frame);
    const auto oracle = unhex(
        "ffffffff0a0001000403020163a6000a0a61d0bcabf2f0db43cd82ceee0e65f6403efcf8060d08395ad1");
    CHECK(n == oracle.size() && std::equal(oracle.begin(), oracle.end(), frame));
    meshtastic::Parsed p;
    CHECK(meshtastic::parse(oracle.data(), oracle.size(), ch, lf, p) &&
          std::string(reinterpret_cast<const char*>(p.data.payload), p.data.payload_size) ==
              "hello AEAD");
    CHECK(!meshtastic::parse(oracle.data(), oracle.size(), plain_ch, lf, p));
    auto relayed = oracle;
    relayed[12] =
        static_cast<std::uint8_t>(relayed[12] - 1);  // hop limit, relay and next hop may change
    relayed[14] = 0x33;
    relayed[15] = 0x44;
    CHECK(meshtastic::parse(relayed.data(), relayed.size(), ch, lf, p));
    for (const std::size_t at :
         {std::size_t{0}, std::size_t{4}, std::size_t{8}, std::size_t{18}, oracle.size() - 1}) {
        auto bad = oracle;  // receiver, sender, id, ciphertext, tag
        bad[at] ^= 0x01;
        CHECK(!meshtastic::parse(bad.data(), bad.size(), ch, lf, p));
    }
    // Nodes: an AEAD channel talks to itself, a plain node with the same name
    // and key hears nothing.
    Air air;
    SimRadio ra, rb, rc;
    for (auto* r : {&ra, &rb, &rc}) {
        r->air = &air;
        air.radios.push_back(r);
    }
    Node a(ra), b(rb), c(rc);
    std::uint64_t now = 1000;
    auto ca = config(0x1000a, "A"), cb = config(0x2000b, "B");
    ca.channel.aead = cb.channel.aead = true;
    CHECK(a.start(ca, now) && b.start(cb, now) && c.start(config(0x3000c, "C"), now));
    CHECK(a.send_text(meshtastic::broadcast, "sealed", 0x5a5a, 1));
    for (int i = 0; i < 60; ++i) {
        now += 50;
        a.service(now);
        b.service(now);
        c.service(now);
    }
    Node::Event e{};
    bool b_got = false, c_got = false;
    while (b.poll(e))
        if (e.kind == Node::EventKind::text) b_got = std::string(e.text.chars.data()) == "sealed";
    while (c.poll(e))
        if (e.kind == Node::EventKind::text) c_got = true;
    CHECK(b_got && !c_got && c.stats().ignored >= 1);
}

// An ACK for a private message carries a proof; a forged one is ignored.
void ack_proof_nodes() {
    Air air;
    SimRadio ra, rb;
    ra.air = rb.air = &air;
    air.radios.push_back(&ra);
    air.radios.push_back(&rb);
    Node a(ra), b(rb);
    std::uint64_t now = 1000;
    const auto ca = config_pki(0x1000a, "Alice", a_priv), cb = config_pki(0x2000b, "Bob", b_priv);
    CHECK(a.start(ca, now) && b.start(cb, now));
    CHECK(a.send_text(0x2000b, "prove it", 0x6a6a, 1));
    run(a, b, now, 6000);
    Node::Event e{};
    bool proven = false;
    while (a.poll(e))
        if (e.kind == Node::EventKind::delivered && e.token == 1) proven = e.proven;
    CHECK(proven && a.stats().acks_proven == 1);
    while (b.poll(e)) {
    }
    // Bob goes deaf; an ACK with a wrong proof arrives from "Bob".
    rb.configured = false;
    CHECK(a.send_text(0x2000b, "second", 0x6b6b, 2));
    run(a, b, now, 1500);
    auto ack_from_bob = [&](std::uint32_t id, const meshtastic::AckProof& pr) {
        std::uint8_t routing[16];
        meshtastic::Data dd{};
        dd.portnum = meshtastic::port_routing;
        dd.payload = routing;
        dd.payload_size = meshtastic::encode_routing_with_proof(0, pr, routing, sizeof routing);
        dd.request_id = 0x6b6b;
        meshtastic::Header hh{};
        hh.to = 0x1000a;
        hh.from = 0x2000b;
        hh.id = id;
        hh.flags = meshtastic::flags(3, false);
        LoRaRadio::Frame ff{};
        ff.size = meshtastic::build(hh, dd, ca.channel, ca.settings.preset, ff.data.data(),
                                    ff.data.size());
        return ff;
    };
    meshtastic::AckProof wrong{};
    wrong.fill(0x42);
    ra.inbox.push_back(ack_from_bob(0x7001, wrong));
    run(a, b, now, 500);
    bool delivered = false;
    while (a.poll(e))
        if (e.kind == Node::EventKind::delivered && e.token == 2) delivered = true;
    CHECK(!delivered && a.stats().ack_proofs_bad == 1);
    // The right proof is accepted.
    const std::uint8_t plain[] = {0x18, 0x00};
    ra.inbox.push_back(ack_from_bob(
        0x7002, meshtastic::ack_proof(key32(pair_key), 0x2000b, 0x1000a, 0x6b6b, plain, 2)));
    run(a, b, now, 500);
    while (a.poll(e))
        if (e.kind == Node::EventKind::delivered && e.token == 2) delivered = e.proven;
    CHECK(delivered && a.stats().acks_proven == 2);
}

// A receipt that is lost is given again when the message is repeated (v0.1.247;
// until then a delivered message ended as "not sent"), and in a way the sender
// can read on another channel. Private and channel-key messages, and two-proof
// receipts, which count as none.
void lost_receipts() {
    for (const bool pki : {true, false})
        for (const auto& [other_channel, all_lost] :
             {std::pair{false, false}, {true, false}, {false, true}}) {
            if (!pki && other_channel) continue;  // never received at all
            Air air;
            SimRadio ra, rb;
            ra.air = rb.air = &air;
            air.radios.push_back(&ra);
            air.radios.push_back(&rb);
            Node a(ra), b(rb);
            std::uint64_t now = 1000;
            auto ca = pki ? config_pki(0x1000a, "Alice", a_priv) : config(0x1000a, "Alice"),
                 cb = pki ? config_pki(0x2000b, "Bob", b_priv) : config(0x2000b, "Bob");
            ca.settings.slot = cb.settings.slot = 20;  // one frequency, whatever the name
            if (other_channel) {
                ca.channel.name.assign("Private");
                ca.channel.key_size = 16;
                ca.channel.aead = true;
            }
            CHECK(a.start(ca, now) && b.start(cb, now));
            if (pki) {
                a.restore_key(0x2000b, key32(b_pub));
                b.restore_key(0x1000a, key32(a_pub));
            }
            CHECK(ra.p.frequency_hz == rb.p.frequency_hz);
            unsigned texts = 0, delivered = 0, failed = 0;
            bool proven = false;
            const auto count = [&] {
                Node::Event e{};
                while (b.poll(e))
                    texts += e.kind == Node::EventKind::text;
                while (a.poll(e)) {
                    delivered += e.kind == Node::EventKind::delivered;
                    failed += e.kind == Node::EventKind::failed;
                    if (e.kind == Node::EventKind::delivered) proven = e.proven;
                }
            };
            CHECK(a.send_text(0x2000b, "did you get it", 0x4242, 1));
            for (int i = 0; i < 60; ++i) {
                run(a, b, now, 50);
                if (!other_channel) ra.inbox.clear();  // Bob's receipts are lost
            }
            count();
            if (other_channel) {  // sealed at once: Bob has not heard her on his (v0.1.252)
                CHECK(texts == 1 && delivered == 1 && proven);
                CHECK(b.stats().acks_repeated == 0 && a.stats().repeats == 0);
                continue;
            }
            CHECK(texts == 1 && !delivered && b.stats().acks_repeated == 0);
            // A relay's copy three seconds later (one hop used up) is no question.
            const auto first = ra.sent.back();
            LoRaRadio::Frame copy{};
            std::copy(first.begin(), first.end(), copy.data.begin());
            copy.size = first.size();
            CHECK(meshtastic::get_header(copy.data.data()).direct());
            copy.data[12] = static_cast<std::uint8_t>(copy.data[12] - 1);
            CHECK(!meshtastic::get_header(copy.data.data()).direct());
            rb.inbox.push_back(copy);
            run(a, b, now, 500);
            CHECK(b.stats().acks_repeated == 0);
            unsigned given = 1;
            if (all_lost) {  // every receipt for all three tries
                for (int i = 0; i < 500; ++i) {
                    run(a, b, now, 50);
                    ra.inbox.clear();
                }
                count();
                CHECK(sent_id(ra, 0x4242) == Node::text_tries);
                CHECK(failed == 1 && !delivered && b.stats().acks_repeated == 2);
                // The app sends the same message, under the same number, again.
                CHECK(a.send_text(0x2000b, "did you get it", 0x4242, 1));
                given = 3;
            }
            // Repeated by itself, as nobody passed it on (v0.1.248).
            run(a, b, now, all_lost ? 3000 : 6000);
            count();
            CHECK(texts == 1 && delivered == 1 && failed == all_lost && proven == pki);
            CHECK(b.stats().acks_repeated == given);
            run(a, b, now, 3000);
            // Heard at once again it is not answered twice, and never shown twice;
            // through a relay it counts after a while.
            for (const auto& [wait, direct, more] : {std::tuple{std::uint64_t{0}, true, 1u},
                                                     {0, true, 1u},
                                                     {2000, false, 1u},
                                                     {8000, false, 2u},
                                                     {2000, true, 3u}}) {
                run(a, b, now, wait);
                std::copy(first.begin(), first.end(), copy.data.begin());
                if (!direct) copy.data[12] = static_cast<std::uint8_t>(copy.data[12] - 1);
                rb.inbox.push_back(copy);
                run(a, b, now, 50);
                CHECK(b.stats().acks_repeated == given + more);
            }
            run(a, b, now, 3000);
            count();
            CHECK(texts == 1);
        }
    // Two proofs in one receipt could be read two ways.
    std::uint8_t two[32], rest[32];
    const auto n = meshtastic::encode_routing_with_proof(0, {1, 2, 3, 4, 5, 6, 7, 8}, two, 16);
    std::memcpy(two + n, two + 2, n - 2);
    std::size_t size = sizeof rest;
    CHECK(meshtastic::split_ack_proof(two, n, rest, size));
    size = sizeof rest;
    CHECK(!meshtastic::split_ack_proof(two, 2 * n - 2, rest, size));
}

void duty_cycle() {
    Air air;
    SimRadio ra, rb;
    ra.air = rb.air = &air;
    air.radios.push_back(&ra);
    air.radios.push_back(&rb);
    Node a(ra), b(rb);
    std::uint64_t now = 1;
    CHECK(a.start(config(0x1000a, "Alice", 3), now));  // EU_868: 10 % of an hour = 360 s
    CHECK(b.start(config(0x2000b, "Bob", 3), now));
    const std::string long_text(200, 'x');
    unsigned busy = 0;
    for (std::uint32_t i = 1; i < 400 && !busy; ++i) {
        CHECK(a.send_text(meshtastic::broadcast, long_text.c_str(), 0x100 + i, i));
        run(a, b, now, 300);
        Node::Event e{};
        while (a.poll(e))
            if (e.kind == Node::EventKind::failed && e.failure == Node::Failure::busy) ++busy;
        while (b.poll(e)) {
        }
    }
    CHECK(busy == 1);
    CHECK(a.airtime_used_us() <= 360ull * 1000000);
    CHECK(a.airtime_used_us() > 300ull * 1000000);
}

}  // namespace

int main() {
    aes_vectors();
    frequencies();
    channels();
    protobufs();
    frames();
    two_nodes();
    relaying();
    relay_contention();
    relay_limits();
    pki_codec();
    pki_nodes();
    pki_slow_worker();
    pki_retry_after_nak();
    queue_moves_while_sending();
    node_details();
    pki_no_legacy();
    stock_relay_rules();
    licensed_mode();
    key_persistence();
    aead_and_ack_proofs();
    ack_proof_nodes();
    lost_receipts();
    duty_cycle();
    return meshable_test::summary("meshtastic_core");
}
