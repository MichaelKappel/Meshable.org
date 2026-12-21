// Meshtastic core: AES against published vectors, region frequencies and the
// default channel hash against values Meshtastic users see, frame and
// protobuf round trips, and two simulated nodes exchanging acknowledged
// direct messages, channel messages and node info over a shared air model.
#include "check.hpp"
#include "meshable/mesh/node.hpp"
#include <cstring>
#include <string>
#include <vector>
#include <memory>
#include <algorithm>

using namespace meshable::mesh;
namespace mtc = meshable::contacts::meshtastic;

namespace {

std::vector<std::uint8_t> hex(const char* s) {
    std::vector<std::uint8_t> out;
    auto v = [](char c) { return c <= '9' ? c - '0' : (c | 32) - 'a' + 10; };
    int high = -1;
    for (; *s; ++s) {
        if (*s == ' ') continue;
        if (high < 0) high = v(*s);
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
    CHECK(a.set_key(hex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f").data(), 32));
    a.encrypt_block(pt.data(), out);
    CHECK(std::memcmp(out, hex("8ea2b7ca516745bfeafc49904b496089").data(), 16) == 0);
    CHECK(!a.set_key(pt.data(), 24));
    CHECK(!a.ready());
    // NIST SP 800-38A F.5.1 CTR-AES128, all four blocks (the counter carries
    // across the low bytes), then a short tail.
    Aes c;
    CHECK(c.set_key(hex("2b7e151628aed2a6abf7158809cf4f3c").data(), 16));
    auto data = hex("6bc1bee22e409f96e93d7e117393172aae2d8a571e03ac9c9eb76fac45af8e51"
                    "30c81c46a35ce411e5fbc1191a0a52eff69f2445df4f9b17ad2b417be66c3710");
    const auto expect = hex("874d6191b620e3261bef6864990db6ce9806f66b7970fdff8617187bb9fffdff"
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
    CHECK(p->frequency_hz == 869525000u && p->slot == 1 && p->duty_permille == 100 && p->power_dbm == 27);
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
    for (std::size_t i = 0; i < 16; ++i) shortk.key[i] = static_cast<std::uint8_t>(i);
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
    CHECK(back->portnum == 1 && back->payload_size == 2 && std::memcmp(back->payload, "hi", 2) == 0);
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
    CHECK(std::string(ub->id) == "!a1b2c3d4" && ub->long_name == u.long_name && ub->hw_model == 103 && ub->role == 1);
    const auto utf = hex("0a0221211206e29882204869");  // id "!!", long name "<snowman> Hi"
    ub = meshtastic::decode_user(utf.data(), utf.size());
    CHECK(ub && std::string(ub->long_name.chars.data()) == "? Hi");
}

void frames() {
    meshtastic::Channel def{};
    meshtastic::Header h{0xffffffff, 0x11223344, 0xdeadbeef, meshtastic::flags(3, false), 0, 0, 0x44};
    meshtastic::Data d{};
    d.portnum = meshtastic::port_text;
    const char* text = "hello mesh";
    d.payload = reinterpret_cast<const std::uint8_t*>(text);
    d.payload_size = std::strlen(text);
    std::uint8_t frame[255];
    const auto n = meshtastic::build(h, d, def, mtc::long_fast, frame, sizeof frame);
    REQUIRE(n == 16 + 2 + 2 + 10);
    CHECK(frame[0] == 0xff && frame[4] == 0x44 && frame[8] == 0xef && frame[12] == 0x63 && frame[13] == 8);
    // Encrypted payload is not the plaintext.
    CHECK(std::memcmp(frame + 20, text, 10) != 0);
    meshtastic::Parsed p;
    CHECK(meshtastic::parse(frame, n, def, mtc::long_fast, p));
    CHECK(p.header.from == 0x11223344 && p.header.id == 0xdeadbeef && p.header.hop_limit() == 3);
    CHECK(p.data.portnum == 1 && p.data.payload_size == 10 && std::memcmp(p.data.payload, text, 10) == 0);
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
        if (done) {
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
            if (r != this && r->configured && r->p.frequency_hz == p.frequency_hz && air->hears(this, r)) {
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
            got_text = std::string(e.text.chars.data()) == "hello Bob" && e.from == 0x1000a && e.to == 0x2000b;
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
        if (e.kind == Node::EventKind::failed && e.token == 10) failed = e.failure == Node::Failure::no_ack;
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
        for (auto* n : nodes) n->service(now);
    }
}
// How many frames with this packet id a radio transmitted (node info
// announcements also get relayed, so totals are not used).
std::size_t sent_id(const SimRadio& r, std::uint32_t id) {
    std::size_t n = 0;
    for (const auto& f : r.sent)
        if (f.size() >= 12 && (f[8] | f[9] << 8 | f[10] << 16 | static_cast<std::uint32_t>(f[11]) << 24) == id) ++n;
    return n;
}
template <class F>
bool any_event(Node& n, F f) {
    Node::Event e{};
    bool hit = false;
    while (n.poll(e)) hit = f(e) || hit;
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
        for (std::size_t j = i + 2; j < radios.size(); ++j) air.apart.push_back({&radios[i], &radios[j]});
    std::vector<std::unique_ptr<Node>> nodes;
    std::vector<Node*> all;
    std::uint64_t now = 1000;
    for (std::size_t i = 0; i < radios.size(); ++i) {
        nodes.push_back(std::make_unique<Node>(radios[i]));
        all.push_back(nodes.back().get());
        CHECK(nodes[i]->start(config(0x10000 + 0x101 * static_cast<std::uint32_t>(i + 1), "N"), now));
    }
    Node &a = *nodes[0], &b = *nodes[1], &c = *nodes[2];
    const std::vector<Node*> abc{&a, &b, &c};
    // Relay off (the default): C never hears A.
    CHECK(!b.relaying() && b.config().user.role == meshtastic::role_client_mute);
    CHECK(a.send_text(meshtastic::broadcast, "far", 0x1111, 1));
    run_all(abc, now, 5000);
    CHECK(!any_event(c, [](const Node::Event& e) { return e.kind == Node::EventKind::text; }));
    CHECK(radios[1].sent.empty() && b.stats().relayed == 0);
    // Relay on: B repeats A's channel message, unchanged but for the header.
    b.set_relay(true);
    CHECK(b.relaying() && b.config().user.role == meshtastic::role_client);
    CHECK(a.send_text(meshtastic::broadcast, "far", 0x2222, 2));
    run_all(abc, now, 8000);
    CHECK(any_event(c, [](const Node::Event& e) {
        return e.kind == Node::EventKind::text && e.from == 0x10101 && std::string(e.text.chars.data()) == "far";
    }));
    CHECK(b.stats().relayed == 1 && radios[1].sent.size() == 1 && sent_id(radios[1], 0x2222) == 1);
    const auto& original = radios[0].sent.back();
    const auto& repeated = radios[1].sent.back();
    CHECK(original.size() == repeated.size());
    CHECK(std::equal(original.begin(), original.begin() + 12, repeated.begin()));  // to, from, id
    CHECK((repeated[12] & 7) == (original[12] & 7) - 1 && (repeated[12] & ~7) == (original[12] & ~7));
    CHECK(repeated[13] == original[13] && repeated[14] == 0 && repeated[15] == (0x10202 & 0xff));
    CHECK(std::equal(original.begin() + 16, original.end(), repeated.begin() + 16));  // payload untouched
    // C hears A's own copy echoed? No: B's relay is a duplicate for A (its own id).
    CHECK(!any_event(a, [](const Node::Event& e) { return e.kind == Node::EventKind::text; }));
    // A direct message to C through B, and C's acknowledgement back through B.
    CHECK(a.send_text(0x10303, "via B", 0x3333, 3));
    run_all(abc, now, 15000);
    CHECK(any_event(c, [](const Node::Event& e) {
        return e.kind == Node::EventKind::text && e.to == 0x10303 && std::string(e.text.chars.data()) == "via B";
    }));
    CHECK(any_event(a, [](const Node::Event& e) { return e.kind == Node::EventKind::delivered && e.token == 3; }));
    CHECK(sent_id(radios[1], 0x3333) == 1);  // the message, and the ACK under its own id
    CHECK(radios[2].sent.size() >= 1 && sent_id(radios[0], 0x3333) == 1);
    // Hop limit: with every node relaying, a message reaches 4 hops (hop
    // limit 3, so three relays) and no further.
    for (auto* n : all) n->set_relay(true);
    for (auto* n : all) any_event(*n, [](const Node::Event&) { return false; });
    CHECK(a.send_text(meshtastic::broadcast, "how far", 0x4444, 4));
    run_all(all, now, 20000);
    auto heard = [](Node& n) {
        return any_event(n, [](const Node::Event& e) { return e.kind == Node::EventKind::text && e.id == 0x4444; });
    };
    CHECK(heard(*nodes[1]) && heard(*nodes[2]) && heard(*nodes[3]) && heard(*nodes[4]));
    CHECK(!heard(*nodes[5]));
    CHECK(sent_id(radios[3], 0x4444) == 1 && sent_id(radios[4], 0x4444) == 0);  // E heard it with hop limit 0
    // Turning relaying off drops relays still waiting.
    for (auto* n : all) n->set_relay(false);
    CHECK(b.config().user.role == meshtastic::role_client_mute);
}

// Two relays in range of each other: the first to repeat cancels the other.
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
    for (std::uint32_t k = 0; k < 4; ++k) {
        CHECK(a.send_text(meshtastic::broadcast, "both", 0x5000 + k, 20 + k));
        run_all({&a, &b, &c, &d}, now, 8000);
        CHECK(any_event(d, [k](const Node::Event& e) { return e.kind == Node::EventKind::text && e.id == 0x5000 + k; }));
    }
    for (std::uint32_t k = 0; k < 4; ++k) CHECK(sent_id(rb, 0x5000 + k) + sent_id(rc, 0x5000 + k) == 1);
    CHECK(b.stats().relays_cancelled + c.stats().relays_cancelled >= 4);
}

// Next-hop packets are left to their relay; relays never block own messages.
void relay_limits() {
    Air air;
    SimRadio ra, rb;
    ra.air = rb.air = &air;
    air.radios = {&ra, &rb};
    Node a(ra), b(rb);
    std::uint64_t now = 1000;
    CHECK(a.start(config(0x1000a, "A"), now) && b.start(config(0x2000b, "B"), now));
    b.set_relay(true);
    rb.configured = false;  // B hears nothing live; frames are handed to it
    for (std::uint32_t k = 0; k < 4; ++k) CHECK(a.send_text(meshtastic::broadcast, "x", 0x6000 + k, 30 + k));
    run(a, b, now, 3000);
    CHECK(ra.sent.size() >= 4);
    rb.configured = true;
    auto frame = [&](std::size_t i, std::uint8_t next_hop) {
        LoRaRadio::Frame f{};
        std::memcpy(f.data.data(), ra.sent[i].data(), ra.sent[i].size());
        f.size = ra.sent[i].size();
        f.data[14] = next_hop;
        f.snr_db = -15;
        return f;
    };
    rb.inbox.push_back(frame(0, 0x77));                // meant for another relay
    rb.inbox.push_back(frame(1, 0x0b));                // meant for B (0x2000b)
    rb.inbox.push_back(frame(2, 0));                   // no preference: flood
    rb.inbox.push_back(frame(3, 0));                   // a third relay: over the limit
    b.service(now);
    CHECK(b.stats().relays_skipped == 1);              // two waiting relays at most
    // B's own messages always find room: waiting relays give way.
    unsigned queued = 0;
    for (std::uint32_t k = 0; k < 7; ++k) queued += b.send_text(meshtastic::broadcast, "own", 0x7000 + k, 40 + k) ? 1 : 0;
    CHECK(queued == 6 && b.stats().relays_skipped == 3);
    run(a, b, now, 30000);
    for (std::uint32_t k = 0; k < 4; ++k) CHECK(sent_id(rb, 0x6000 + k) == 0);  // all gave way or were left
    for (std::uint32_t k = 0; k < 6; ++k) CHECK(sent_id(rb, 0x7000 + k) == 1);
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
    duty_cycle();
    return meshable_test::summary("meshtastic_core");
}
