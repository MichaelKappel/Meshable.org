// MeshCore (v0.1.232): AES decryption, SHA-512 and Ed25519 against published
// vectors (FIPS-197, FIPS 180-4, RFC 8032); keys, signatures and the shared
// secret against MeshCore's own orlp Ed25519 library (lib/ed25519 at
// meshcore-dev/MeshCore 0ec908371c9e, compiled and run separately; values
// pasted here); golden advert, direct text, channel text and path return
// packets built independently from the MeshCore source; the codec's
// rejection rules; and simulated companions exchanging adverts, private
// messages with acknowledgements and learned routes, through a repeater.
#include "check.hpp"
#include "meshable/mesh/meshcore_node.hpp"
#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

using namespace meshable::mesh;
namespace mc = meshable::mesh::meshcore;
namespace cs = meshable::contacts;

namespace {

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
template <std::size_t N>
std::array<std::uint8_t, N> arr(const char* s) {
    const auto v = hex(s);
    std::array<std::uint8_t, N> a{};
    for (std::size_t i = 0; i < N && i < v.size(); ++i)
        a[i] = v[i];
    return a;
}
template <std::size_t N>
bool same(const std::array<std::uint8_t, N>& a, const char* s) {
    return a == arr<N>(s);
}

// orlp ed25519 (MeshCore lib/ed25519) on seeds 01..20 and 65..84.
constexpr const char* a_seed = "0102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f20";
constexpr const char* b_seed = "65666768696a6b6c6d6e6f707172737475767778797a7b7c7d7e7f8081828384";
constexpr const char* a_pub = "79b5562e8fe654f94078b112e8a98ba7901f853ae695bed7e0e3910bad049664";
constexpr const char* a_prv =
    "70788f1a0cea001a2631dae5d05dbd062008d5b30f50b9e29beb2a7822289044"
    "573dfc9b6ffeb1c786a16349e70f9836876a743c31c0a7a2a70727a852eec372";
constexpr const char* b_pub = "da29e95b02e00ffa15645775fb1d2ba222a1943395eea06b94e2c057b7be69d0";
constexpr const char* ab_sig =
    "458341ef4c04f340c83dec25bbe0ddf28c1ada227e7dedec1515ad8e6b130952"
    "c0ddf23758fe13429c4d31441701a2118839bbd42b012ef2bfdc89596dd8040b";
constexpr const char* ab_shared =
    "f4220c7019c0ae5bb8011a5058e871f1166b777d2903d5c3a4793d9a9b084940";

struct Keys {
    ed25519::PublicKey pub{};
    ed25519::PrivateKey prv{};
};
Keys keys_from(const char* seed) {
    Keys k{};
    ed25519::keypair(arr<32>(seed), k.pub, k.prv);
    return k;
}

void aes_decrypt() {
    Aes a;
    std::uint8_t out[16];
    CHECK(a.set_key(hex("000102030405060708090a0b0c0d0e0f").data(), 16));
    a.decrypt_block(hex("69c4e0d86a7b0430d8cdb78070b4c55a").data(), out);
    CHECK(std::memcmp(out, hex("00112233445566778899aabbccddeeff").data(), 16) == 0);
    CHECK(a.set_key(hex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f").data(),
                    32));
    a.decrypt_block(hex("8ea2b7ca516745bfeafc49904b496089").data(), out);
    CHECK(std::memcmp(out, hex("00112233445566778899aabbccddeeff").data(), 16) == 0);
    // Round trip over many blocks.
    std::uint8_t in[16], enc[16], back[16];
    for (int t = 0; t < 64; ++t) {
        for (int i = 0; i < 16; ++i)
            in[i] = static_cast<std::uint8_t>(t * 31 + i * 7);
        a.encrypt_block(in, enc);
        a.decrypt_block(enc, back);
        CHECK(std::memcmp(in, back, 16) == 0);
    }
}

void sha512_vectors() {
    Sha512 h;
    h.update(reinterpret_cast<const std::uint8_t*>("abc"), 3);
    CHECK(same(h.finish(),
               "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a"
               "2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f"));
    Sha512 e;
    CHECK(same(e.finish(),
               "cf83e1357eefb8bdf1542850d66d8007d620e4050b5715dc83f4a921d36ce9ce"
               "47d0d13c5d85f2b0ff8318d2877eec2f63b931bd47417a81a538327af927da3e"));
    const std::string a200(200, 'a');
    Sha512 l;
    l.update(reinterpret_cast<const std::uint8_t*>(a200.data()), 100);
    l.update(reinterpret_cast<const std::uint8_t*>(a200.data()) + 100, 100);
    CHECK(same(l.finish(),
               "4b11459c33f52a22ee8236782714c150a3b2c60994e9acee17fe68947a3e6789"
               "f31e7668394592da7bef827cddca88c4e6f86e4df7ed1ae6cba71f3e98faee9f"));
}

void ed25519_vectors() {
    // RFC 8032 7.1 test 1.
    const auto k = keys_from("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60");
    CHECK(same(k.pub, "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a"));
    const auto sig = ed25519::sign(k.prv, k.pub, nullptr, 0);
    CHECK(same(sig,
               "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590a33bacc61"
               "e39701cf9b46bd25bf5f0595bbe24655141438e7a100b"));
    CHECK(ed25519::verify(k.pub, nullptr, 0, sig.data()));
    auto bad = sig;
    bad[40] ^= 1;
    CHECK(!ed25519::verify(k.pub, nullptr, 0, bad.data()));
    // MeshCore's library: same keys, expanded key, signature and secret.
    const auto a = keys_from(a_seed), b = keys_from(b_seed);
    CHECK(same(a.pub, a_pub));
    CHECK(same(a.prv, a_prv));
    CHECK(same(b.pub, b_pub));
    const std::string msg = "MeshCore advert test";
    const auto s =
        ed25519::sign(a.prv, a.pub, reinterpret_cast<const std::uint8_t*>(msg.data()), msg.size());
    CHECK(same(s, ab_sig));
    CHECK(ed25519::verify(a.pub, reinterpret_cast<const std::uint8_t*>(msg.data()), msg.size(),
                          s.data()));
    CHECK(!ed25519::verify(b.pub, reinterpret_cast<const std::uint8_t*>(msg.data()), msg.size(),
                           s.data()));
    x25519::Key ab{}, ba{};
    CHECK(ed25519::key_exchange(a.prv, b.pub, ab));
    CHECK(ed25519::key_exchange(b.prv, a.pub, ba));
    CHECK(same(ab, ab_shared));
    CHECK(ab == ba);
    // An all-zero key (MeshCore's empty slot) gives an all-zero secret: refused.
    x25519::Key z{};
    CHECK(!ed25519::key_exchange(a.prv, ed25519::PublicKey{}, z));
    // S at or above 2^253 is refused before any arithmetic.
    auto high = s;
    high[63] |= 0x20;
    CHECK(!ed25519::verify(a.pub, reinterpret_cast<const std::uint8_t*>(msg.data()), msg.size(),
                           high.data()));
}

// Built independently from the MeshCore source (Python, keys from orlp).
constexpr std::uint32_t golden_ts = 1766000000;
constexpr const char* golden_advert =
    "110079b5562e8fe654f94078b112e8a98ba7901f853ae695bed7e0e3910bad04966480054369981768bee9ed93257e"
    "27c3438ac56c25"
    "4ca2e693d3bd1885e007fa09764cd1dd83af7358a355646985c9869eb94d6af45971df097f5e1a236742d905befd95"
    "0e81416c696365";
constexpr const char* golden_txt = "0900da79afbbff0b8393cd54a98b89607d1b31465f68";
constexpr std::uint32_t golden_ack = 3037948152u;
constexpr const char* golden_grp =
    "1500110a964096dfe66ef0c9728b79a8bf7d8243f8dfece48f44745e4c654974f8c1edabc1";
constexpr const char* golden_path = "210079da8d3efa8ffcb9d80ff05339aa20ba2f89cba6";

std::vector<std::uint8_t> frame(const mc::Packet& p) {
    std::uint8_t out[mc::max_frame];
    const auto n = mc::serialize(p, out, sizeof out);
    return {out, out + n};
}

void golden_packets() {
    const auto a = keys_from(a_seed), b = keys_from(b_seed);
    mc::Secret secret{};
    x25519::Key k{};
    CHECK(ed25519::key_exchange(a.prv, b.pub, k));
    std::memcpy(secret.data(), k.data(), 32);

    // Advert: built byte for byte, then read back.
    mc::Packet p{};
    CHECK(mc::make_advert(p, a.pub, a.prv, golden_ts, mc::advert_chat, "Alice"));
    CHECK(frame(p) == hex(golden_advert));
    mc::Packet q{};
    const auto adv = hex(golden_advert);
    REQUIRE(mc::parse(adv.data(), adv.size(), q));
    mc::Advert ad{};
    CHECK(mc::read_advert(q, ad));
    CHECK(ad.key == a.pub && ad.timestamp == golden_ts && ad.type == mc::advert_chat);
    CHECK(std::string(ad.name.chars.data()) == "Alice");
    q.payload[102] ^= 1;  // the name: signature no longer matches
    CHECK(!mc::read_advert(q, ad));
    // Names drop the characters MeshCore companions refuse.
    CHECK(mc::make_advert(p, a.pub, a.prv, golden_ts, mc::advert_chat, "A:b,c[d]"));
    CHECK(mc::read_advert(p, ad));
    CHECK(std::string(ad.name.chars.data()) == "Abcd");

    // Direct text A -> B, and the acknowledgement B will send.
    std::uint8_t body[5 + mc::max_text + 2];
    std::uint32_t expected = 0;
    const auto n = mc::text_body(body, golden_ts, 0, "hello mesh", a.pub, expected);
    CHECK(n == 15);
    CHECK(expected == golden_ack);
    CHECK(mc::make_datagram(p, mc::type_txt, b.pub[0], a.pub[0], secret, body, n));
    CHECK(frame(p) == hex(golden_txt));
    const auto txt = hex(golden_txt);
    REQUIRE(mc::parse(txt.data(), txt.size(), q));
    CHECK(q.type() == mc::type_txt && q.flood() && q.payload[0] == b.pub[0] &&
          q.payload[1] == a.pub[0]);
    std::uint8_t plain[mc::max_payload];
    const auto len =
        mc::mac_then_decrypt(secret, plain, sizeof plain, q.payload.data() + 2, q.payload_len - 2);
    CHECK(len == 16);
    CHECK(mc::text_length(plain + 5, len - 5) == 10);
    CHECK(mc::ack_for(plain, 10, a.pub) == golden_ack);
    q.payload[3] ^= 1;  // MAC
    CHECK(mc::mac_then_decrypt(secret, plain, sizeof plain, q.payload.data() + 2,
                               q.payload_len - 2) == 0);
    // Attempts above 3 hide the attempt after a NUL; still valid text.
    const auto n5 = mc::text_body(body, golden_ts, 5, "hi", a.pub, expected);
    CHECK(n5 == 9 && body[7] == 0 && body[8] == 5 && body[4] == 1);
    CHECK(mc::text_length(body + 5, 4) == 2);

    // Public channel.
    const auto ch = mc::public_channel();
    CHECK(ch.hash == 0x11);
    const auto gn = mc::channel_body(body, golden_ts, "Alice", "hi all");
    CHECK(mc::make_group(p, ch, body, gn));
    CHECK(frame(p) == hex(golden_grp));

    // Path return B -> A with route 42 17 and the ACK (extra type 3).
    const auto path = hex(golden_path);
    REQUIRE(mc::parse(path.data(), path.size(), q));
    CHECK(q.type() == mc::type_path && q.payload[0] == a.pub[0] && q.payload[1] == b.pub[0]);
    const auto pl =
        mc::mac_then_decrypt(secret, plain, sizeof plain, q.payload.data() + 2, q.payload_len - 2);
    REQUIRE(pl == 16);
    CHECK(plain[0] == 2 && plain[1] == 0x42 && plain[2] == 0x17 && (plain[3] & 15) == mc::type_ack);
    CHECK(meshtastic::get32(plain + 4) == golden_ack);
    std::uint8_t extra[6];
    meshtastic::put32(extra, golden_ack);
    extra[4] = 0;
    extra[5] = 0x5a;
    const std::uint8_t route[2] = {0x42, 0x17};
    const std::uint8_t rnd[4] = {};
    const auto bn = mc::path_body(body, sizeof body, 2, route, mc::type_ack, extra, 6, rnd);
    CHECK(mc::make_datagram(p, mc::type_path, a.pub[0], b.pub[0], secret, body, bn));
    CHECK(frame(p) == path);
}

void codec_rules() {
    mc::Packet p{};
    // Transport codes on transport routes, little-endian.
    const auto t =
        hex("0812345678000501020304");  // transport flood TXT? header 0x08 = type 2, route 0
    REQUIRE(mc::parse(t.data(), t.size(), p));
    CHECK(p.route() == mc::route_transport_flood && p.transport[0] == 0x3412 &&
          p.transport[1] == 0x7856);
    CHECK(p.path_len == 0 && p.payload_len == 5);
    CHECK(frame(p) == t);
    // Path with 2-byte hashes: count 2, four path bytes.
    const auto two = hex("0a42aabbccdd99");
    REQUIRE(mc::parse(two.data(), two.size(), p));
    CHECK(p.direct() && p.path_count() == 2 && mc::path_bytes(p.path_len) == 4 &&
          p.payload_len == 1);
    // Hash size 4 is reserved; a path longer than 64 bytes is refused.
    const auto reserved = hex("09c1aabbccdd99");
    CHECK(!mc::parse(reserved.data(), reserved.size(), p));
    CHECK(!mc::valid_path_len(0x80 | 22));  // 3 x 22 = 66
    CHECK(mc::valid_path_len(0x40 | 32));   // 2 x 32 = 64
    // No payload after the path.
    const auto empty = hex("0901aa");
    CHECK(!mc::parse(empty.data(), empty.size(), p));
    // Payload over 184 bytes.
    std::vector<std::uint8_t> big(2 + 185, 0x41);
    big[0] = 0x09;
    big[1] = 0;
    CHECK(!mc::parse(big.data(), big.size(), p));
    // Duplicate key: type and payload only (path changes as it is repeated).
    const auto x = hex("0902aabb0102030405"), y = hex("0900 0102030405");
    mc::Packet px{}, py{};
    REQUIRE(mc::parse(x.data(), x.size(), px));
    REQUIRE(mc::parse(y.data(), y.size(), py));
    CHECK(mc::packet_hash(px) == mc::packet_hash(py));
    // Text and padding.
    const std::uint8_t ok[] = {'h', 'i', 0, 0, 0};
    CHECK(mc::text_length(ok, sizeof ok) == 2);
    const std::uint8_t junk[] = {'h', 'i', 0, 0, 7};
    CHECK(mc::text_length(junk, sizeof junk) == -1);
    const std::uint8_t ctrl[] = {'h', 1, 'i'};
    CHECK(mc::text_length(ctrl, sizeof ctrl) == -1);
    const std::uint8_t utf[] = {0xe2, 0x9c, 0x93, 0};
    CHECK(mc::text_length(utf, sizeof utf) == 3);
    const std::uint8_t cut[] = {0xe2, 0x9c};
    CHECK(mc::text_length(cut, sizeof cut) == -1);
}

void radio_parameters() {
    const auto us = core_params(cs::meshcore::presets[0].settings);
    REQUIRE(us.has_value());
    CHECK(us->frequency_hz == 910525000u && us->bandwidth_hz == 62500 &&
          us->spreading_factor == 7 && us->coding_rate == 5);
    CHECK(us->preamble == 32 && us->sync_word == 0x12 && !us->low_data_rate &&
          us->duty_permille == 1000);
    CHECK(us->power_dbm == 30);  // US band ceiling; the radio caps it (22 dBm)
    const auto eu = core_params({869618, 62500, 8, 8});
    REQUIRE(eu.has_value());
    CHECK(eu->duty_permille == 100 && eu->power_dbm == 27 && eu->preamble == 32);
    const auto sf10 = core_params({915000, 250000, 10, 5});
    REQUIRE(sf10.has_value());
    CHECK(sf10->preamble == 16);
    const auto sf12 = core_params({915000, 125000, 12, 5});
    REQUIRE(sf12.has_value());
    CHECK(sf12->low_data_rate);
    CHECK(!core_params({927900, 500000, 9, 5}));  // channel runs past 928 MHz
    CHECK(!core_params({145000, 62500, 7, 5}));   // amateur band: not without a licence
    CHECK(!core_params({}));
}

// ---- simulated air -------------------------------------------------------------------
struct Air;
struct SimRadio final : LoRaRadio {
    Air* air{};
    meshtastic::LoRaParams p{};
    bool configured{}, busy{};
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
    std::vector<std::pair<const SimRadio*, const SimRadio*>> apart;
    bool hears(const SimRadio* a, const SimRadio* b) const {
        for (const auto& [x, y] : apart)
            if ((x == a && y == b) || (x == b && y == a)) return false;
        return true;
    }
};
bool SimRadio::transmit(const std::uint8_t* d, std::size_t n) noexcept {
    if (!configured) return false;
    sent.emplace_back(d, d + n);
    ++done;
    if (!air->drop_all)
        for (auto* r : air->radios)
            if (r != this && r->configured && r->p.frequency_hz == p.frequency_hz &&
                r->p.sync_word == p.sync_word && air->hears(this, r)) {
                Frame f{};
                std::memcpy(f.data.data(), d, n);
                f.size = n;
                f.rssi_dbm = -90;
                f.snr_db = 5;
                r->inbox.push_back(f);
            }
    return true;
}

// A minimal MeshCore repeater for the tests only: floods go out once more
// with its hash appended; direct packets whose next hop is this repeater go
// out with it removed (Mesh::onRecvPacket / routeRecvPacket).
struct Repeater {
    SimRadio radio;
    std::uint8_t hash{0x42};
    std::vector<mc::Hash> seen;
    std::vector<std::vector<std::uint8_t>> pending;
    unsigned forwarded{};
    void service() {
        LoRaRadio::Frame f{};
        while (true) {
            const auto e = radio.poll(f);
            if (e == LoRaRadio::Event::none) break;
            if (e != LoRaRadio::Event::received) continue;
            mc::Packet p{};
            if (!mc::parse(f.data.data(), f.size, p)) continue;
            if (p.direct()) {
                if (!p.path_count() || p.path[0] != hash) continue;
                const auto h = mc::packet_hash(p);
                if (std::find(seen.begin(), seen.end(), h) != seen.end()) continue;
                seen.push_back(h);
                for (std::size_t i = 1; i < p.path_count(); ++i)
                    p.path[i - 1] = p.path[i];
                p.path_len = static_cast<std::uint8_t>(p.path_len - 1);
            } else {
                const auto h = mc::packet_hash(p);
                if (std::find(seen.begin(), seen.end(), h) != seen.end()) continue;
                seen.push_back(h);
                if (p.path_count() >= 63) continue;
                p.path[p.path_count()] = hash;
                p.path_len = static_cast<std::uint8_t>(p.path_len + 1);
            }
            pending.push_back(frame(p));
        }
        for (const auto& out : pending) {
            radio.transmit(out.data(), out.size());
            ++forwarded;
        }
        pending.clear();
    }
};

CoreConfig core_config(const Keys& k, const char* name, std::uint32_t clock = 0) {
    CoreConfig c{};
    c.settings = cs::meshcore::presets[0].settings;
    c.public_key = k.pub;
    c.private_key = k.prv;
    c.name.assign(name);
    c.clock = clock;
    return c;
}

struct Sim {
    Air air;
    SimRadio ra, rb;
    Repeater rep;
    CoreNode a{ra}, b{rb};
    std::uint64_t now = 1000;
    std::vector<CoreNode::Event> ea, eb;
    explicit Sim(bool through_repeater) {
        ra.air = rb.air = rep.radio.air = &air;
        air.radios = {&ra, &rb};
        if (through_repeater) {
            air.radios.push_back(&rep.radio);
            air.apart.push_back({&ra, &rb});
            rep.radio.configure(*core_params(cs::meshcore::presets[0].settings));
        }
    }
    void run(std::uint64_t ms) {
        for (std::uint64_t t = 0; t < ms; t += 50) {
            now += 50;
            a.service(now);
            b.service(now);
            rep.service();
            CoreNode::Event e{};
            while (a.poll(e))
                ea.push_back(e);
            while (b.poll(e))
                eb.push_back(e);
        }
    }
    static const CoreNode::Event* find(const std::vector<CoreNode::Event>& v, CoreNode::EventKind k,
                                       std::uint32_t token = 0) {
        for (const auto& e : v)
            if (e.kind == k && (!token || e.token == token)) return &e;
        return nullptr;
    }
};

void companions_meet_and_message(bool through_repeater) {
    const auto ka = keys_from(a_seed), kb = keys_from(b_seed);
    Sim s(through_repeater);
    REQUIRE(s.a.start(core_config(ka, "Alice", golden_ts), s.now));
    REQUIRE(s.b.start(core_config(kb, "Bob"), s.now));
    CHECK(s.ra.p.sync_word == 0x12 && s.ra.p.power_dbm == 22 && s.ra.p.preamble == 32);
    // Unknown person: no key, nothing sent.
    CHECK(!s.a.send_text(kb.pub, "hi", 1));
    // Both advertise within 30 s of starting.
    s.run(32000);
    REQUIRE(s.a.find(kb.pub) != nullptr);
    REQUIRE(s.b.find(ka.pub) != nullptr);
    CHECK(std::string(s.a.find(kb.pub)->name.chars.data()) == "Bob");
    CHECK(std::string(s.b.find(ka.pub)->name.chars.data()) == "Alice");
    const auto* pe = Sim::find(s.eb, CoreNode::EventKind::peer);
    CHECK(pe && pe->is_new && pe->from == ka.pub);
    // Bob's clock moved forward to Alice's real-looking time; never back.
    CHECK(s.b.clock_now() >= golden_ts);
    CHECK(s.a.find_prefix(kb.pub.data(), 14) == s.a.find(kb.pub));

    // First message floods; Bob answers with a path return holding the ACK.
    REQUIRE(s.a.send_text(kb.pub, "hello Bob", 7));
    s.run(8000);
    const auto* got = Sim::find(s.eb, CoreNode::EventKind::text);
    REQUIRE(got != nullptr);
    CHECK(std::string(got->text.chars.data()) == "hello Bob" && got->from == ka.pub &&
          !got->direct);
    CHECK(Sim::find(s.ea, CoreNode::EventKind::delivered, 7) != nullptr);
    CHECK(!Sim::find(s.ea, CoreNode::EventKind::failed, 7));
    // Alice learned the route to Bob; Bob learned Alice's from the reciprocal path.
    REQUIRE(s.a.find(kb.pub)->route_known());
    REQUIRE(s.b.find(ka.pub)->route_known());
    const std::uint8_t hops = through_repeater ? 1 : 0;
    CHECK((s.a.find(kb.pub)->out_len & 63) == hops);
    CHECK((s.b.find(ka.pub)->out_len & 63) == hops);
    if (through_repeater)
        CHECK(s.a.find(kb.pub)->out[0] == 0x42 && s.b.find(ka.pub)->out[0] == 0x42);

    // Now both go direct, and acknowledgements come back direct.
    s.ea.clear();
    s.eb.clear();
    const auto sent_a = s.ra.sent.size();
    REQUIRE(s.b.send_text(ka.pub, "hi Alice", 9));
    s.run(6000);
    const auto* back = Sim::find(s.ea, CoreNode::EventKind::text);
    REQUIRE(back != nullptr);
    CHECK(std::string(back->text.chars.data()) == "hi Alice" && back->direct);
    CHECK(Sim::find(s.eb, CoreNode::EventKind::delivered, 9) != nullptr);
    // Alice's only transmission was the direct ACK.
    REQUIRE(s.ra.sent.size() == sent_a + 1);
    mc::Packet ackp{};
    REQUIRE(mc::parse(s.ra.sent.back().data(), s.ra.sent.back().size(), ackp));
    CHECK(ackp.type() == mc::type_ack && ackp.direct());

    // Channel: Bob hears Alice on Public, with her name in front.
    s.eb.clear();
    REQUIRE(s.a.send_channel("hi all", 11));
    s.run(3000);
    CHECK(Sim::find(s.ea, CoreNode::EventKind::delivered, 11) != nullptr);
    const auto* chan = Sim::find(s.eb, CoreNode::EventKind::channel);
    REQUIRE(chan != nullptr);
    CHECK(std::string(chan->text.chars.data()) == "Alice: hi all");
    if (through_repeater) CHECK(s.rep.forwarded > 0);
    // Companions never repeat: neither node retransmitted the other's packets.
    for (const auto& f : s.rb.sent) {
        mc::Packet p{};
        REQUIRE(mc::parse(f.data(), f.size(), p));
        if (p.type() == mc::type_advert)
            CHECK(std::memcmp(p.payload.data(), kb.pub.data(), 32) == 0);
    }
}

void retries_then_failure() {
    const auto ka = keys_from(a_seed), kb = keys_from(b_seed);
    Sim s(false);
    REQUIRE(s.a.start(core_config(ka, "Alice"), s.now));
    REQUIRE(s.b.start(core_config(kb, "Bob"), s.now));
    s.run(32000);
    REQUIRE(s.a.send_text(kb.pub, "one", 3));
    s.run(8000);
    REQUIRE(s.a.find(kb.pub)->route_known());
    s.air.drop_all = true;
    s.ea.clear();
    const auto before = s.ra.sent.size();
    REQUIRE(s.a.send_text(kb.pub, "lost", 4));
    s.run(30000);
    CHECK(s.ra.sent.size() == before + 3);
    const auto* f = Sim::find(s.ea, CoreNode::EventKind::failed, 4);
    REQUIRE(f != nullptr);
    CHECK(f->failure == CoreNode::Failure::no_ack);
    // Attempts 1 and 2 direct, the last one flooded with the route forgotten.
    mc::Packet p1{}, p3{};
    REQUIRE(mc::parse(s.ra.sent[before].data(), s.ra.sent[before].size(), p1));
    REQUIRE(mc::parse(s.ra.sent[before + 2].data(), s.ra.sent[before + 2].size(), p3));
    CHECK(p1.direct() && p3.flood());
    CHECK(!s.a.find(kb.pub)->route_known());
    // A retry Bob already showed is acknowledged but not shown twice.
    s.air.drop_all = false;
    s.eb.clear();
    s.ea.clear();
    REQUIRE(s.a.send_text(kb.pub, "again", 5));
    s.run(8000);
    CHECK(Sim::find(s.ea, CoreNode::EventKind::delivered, 5) != nullptr);
    unsigned texts = 0;
    for (const auto& e : s.eb)
        texts += e.kind == CoreNode::EventKind::text;
    CHECK(texts == 1);
}

void adverts_filtered() {
    const auto ka = keys_from(a_seed), kb = keys_from(b_seed);
    SimRadio r;
    Air air;
    r.air = &air;
    CoreNode n(r);
    REQUIRE(n.start(core_config(kb, "Bob"), 0));
    auto deliver = [&](const mc::Packet& p, std::uint64_t t) {
        LoRaRadio::Frame f{};
        const auto v = frame(p);
        std::memcpy(f.data.data(), v.data(), v.size());
        f.size = v.size();
        r.inbox.push_back(f);
        n.service(t);
    };
    mc::Packet p{};
    mc::make_advert(p, ka.pub, ka.prv, golden_ts, mc::advert_repeater, "Hilltop");
    deliver(p, 10);
    CHECK(!n.find(ka.pub) && n.stats().adverts_skipped == 1);
    mc::make_advert(p, ka.pub, ka.prv, golden_ts, mc::advert_chat, "Alice");
    auto forged = p;
    forged.payload[40] ^= 1;  // signature
    deliver(forged, 20);
    CHECK(!n.find(ka.pub) && n.stats().adverts_bad == 1);
    deliver(p, 30);
    REQUIRE(n.find(ka.pub) != nullptr);
    CHECK(n.stats().adverts == 1);
    // The same advert again is a duplicate; an older one a replay.
    deliver(p, 40);
    CHECK(n.stats().duplicates == 1);
    mc::make_advert(p, ka.pub, ka.prv, golden_ts - 5, mc::advert_chat, "Mallory");
    deliver(p, 50);
    CHECK(std::string(n.find(ka.pub)->name.chars.data()) == "Alice" && n.stats().adverts == 1);
    // A newer one renames.
    mc::make_advert(p, ka.pub, ka.prv, golden_ts + 5, mc::advert_chat, "Alice B");
    deliver(p, 60);
    CHECK(std::string(n.find(ka.pub)->name.chars.data()) == "Alice B");
    // Our own advert echoed back is ignored.
    mc::make_advert(p, kb.pub, kb.prv, golden_ts + 9, mc::advert_chat, "Bob");
    deliver(p, 70);
    CHECK(!n.find(kb.pub));
}

void saved_peers_and_clock() {
    const auto ka = keys_from(a_seed), kb = keys_from(b_seed);
    Sim s(true);
    REQUIRE(s.a.start(core_config(ka, "Alice", golden_ts), s.now));
    REQUIRE(s.b.start(core_config(kb, "Bob"), s.now));
    s.run(32000);
    REQUIRE(s.a.send_text(kb.pub, "x", 1));
    s.run(8000);
    REQUIRE(s.a.find(kb.pub) && s.a.find(kb.pub)->route_known());
    std::vector<std::uint8_t> buf(CoreNode::saved_max);
    const auto n = s.a.save(buf.data(), buf.size());
    REQUIRE(n > 9);
    const auto clock = s.a.clock_now();
    SimRadio r2;
    Air air2;
    r2.air = &air2;
    CoreNode again(r2);
    CHECK(again.restore(buf.data(), n));
    REQUIRE(again.find(kb.pub) != nullptr);
    CHECK(again.find(kb.pub)->route_known() && again.find(kb.pub)->out[0] == 0x42);
    CHECK(std::string(again.find(kb.pub)->name.chars.data()) == "Bob");
    REQUIRE(again.start(core_config(ka, "Alice"), 0));
    CHECK(again.clock_now() > clock);  // continues after the saved time
    // Malformed input changes nothing.
    CoreNode other(r2);
    CHECK(!other.restore(buf.data(), n - 1));
    buf[8] = 200;
    CHECK(!other.restore(buf.data(), n));
    CHECK(!other.find(kb.pub));
    // Only the 16 most recently heard are saved (NVS room); RAM keeps 32.
    CoreNode many(r2);
    REQUIRE(many.start(core_config(ka, "Alice"), 0));
    for (std::uint8_t i = 0; i < 20; ++i) {
        many.service(1000u * (i + 1u));
        ed25519::PublicKey k{};
        k[0] = static_cast<std::uint8_t>(0x10 + i);
        k[1] = 0x99;
        CHECK(many.add_peer(k, "P"));
    }
    std::vector<std::uint8_t> small(CoreNode::saved_max);
    const auto sn = many.save(small.data(), small.size());
    REQUIRE(sn > 9);
    CHECK(small[8] == CoreNode::saved_peers);
    CoreNode back(r2);
    REQUIRE(back.restore(small.data(), sn));
    ed25519::PublicKey oldest{}, newest{};
    oldest[0] = 0x10;
    oldest[1] = newest[1] = 0x99;
    newest[0] = 0x10 + 19;
    CHECK(!back.find(oldest) && back.find(newest));
}

void refuses_bad_config() {
    SimRadio r;
    Air air;
    r.air = &air;
    CoreNode n(r);
    const auto ka = keys_from(a_seed);
    auto c = core_config(ka, "Alice");
    c.settings = {};
    CHECK(!n.start(c, 0));
    CHECK(!r.configured);
    c = core_config(ka, "Alice");
    c.public_key = {};
    CHECK(!n.start(c, 0));
    c = core_config(ka, "Alice");
    CHECK(n.start(c, 0));
    CHECK(!n.send_channel("", 1));
    std::string long_text(161, 'x');
    CHECK(!n.send_text(ka.pub, long_text.c_str(), 1));
}

// v0.1.234: hashtag channels (key from the name, documented #test vector)
// and multipart ACKs.
void hashtag_channels() {
    const auto test = mc::hashtag_channel("#test");
    REQUIRE(test.set);
    CHECK(std::memcmp(test.secret.data(), hex("9cd8fcf22a47333b591d96a2b848b73f").data(), 16) == 0);
    for (std::size_t i = 16; i < 32; ++i)
        CHECK(test.secret[i] == 0);
    CHECK(test.hash == Sha256::of(test.secret.data(), 16)[0]);
    CHECK(!mc::hashtag_channel("test").set && !mc::hashtag_channel("#").set);
    CHECK(mc::hashtag_channel("#Test").hash != test.hash ||
          mc::hashtag_channel("#Test").secret != test.secret);

    const auto ka = keys_from(a_seed), kb = keys_from(b_seed);
    Sim s(true);
    REQUIRE(s.a.start(core_config(ka, "Alice"), s.now));
    REQUIRE(s.b.start(core_config(kb, "Bob"), s.now));
    CHECK(!s.a.send_channel(1, "nobody", 1));  // not joined
    REQUIRE(s.a.set_channel(1, "#test"));
    REQUIRE(s.b.set_channel(3, "#test"));  // slots are local
    CHECK(!s.a.set_channel(0, "#x") && !s.a.set_channel(5, "#x") && !s.a.set_channel(2, "nohash"));
    REQUIRE(s.a.send_channel(1, "on topic", 21));
    s.run(4000);
    CHECK(Sim::find(s.ea, CoreNode::EventKind::delivered, 21) != nullptr);
    const auto* got = Sim::find(s.eb, CoreNode::EventKind::channel);
    REQUIRE(got != nullptr);
    CHECK(got->channel == 3 && std::string(got->text.chars.data()) == "Alice: on topic");
    // Bob leaves: the same message is no longer shown; Public still is.
    s.eb.clear();
    REQUIRE(s.b.set_channel(3, ""));
    CHECK(!s.b.channel_set(3));
    REQUIRE(s.a.send_channel(1, "again", 22));
    REQUIRE(s.a.send_channel("public", 23));
    s.run(4000);
    unsigned topic = 0, pub = 0;
    for (const auto& e : s.eb)
        if (e.kind == CoreNode::EventKind::channel) (e.channel == 0 ? pub : topic) += 1;
    CHECK(topic == 0 && pub == 1);
}

void multipart_ack() {
    const auto ka = keys_from(a_seed), kb = keys_from(b_seed);
    Sim s(false);
    REQUIRE(s.a.start(core_config(ka, "Alice"), s.now));
    REQUIRE(s.b.start(core_config(kb, "Bob"), s.now));
    s.run(32000);
    REQUIRE(s.a.find(kb.pub));
    s.air.drop_all = true;  // Bob never answers by himself
    REQUIRE(s.a.send_text(kb.pub, "multi", 31));
    s.run(300);
    REQUIRE(!s.ra.sent.empty());
    mc::Packet out{};
    REQUIRE(mc::parse(s.ra.sent.back().data(), s.ra.sent.back().size(), out));
    REQUIRE(out.type() == mc::type_txt);
    mc::Secret secret{};
    x25519::Key k{};
    REQUIRE(ed25519::key_exchange(kb.prv, ka.pub, k));
    std::memcpy(secret.data(), k.data(), 32);
    std::uint8_t plain[mc::max_payload];
    const auto len = mc::mac_then_decrypt(secret, plain, sizeof plain, out.payload.data() + 2,
                                          out.payload_len - 2);
    REQUIRE(len >= 10);
    const auto ack = mc::ack_for(plain, 5, ka.pub);  // "multi"
    // What a companion with multi ACKs sends first: MULTIPART, (1 << 4) | ACK, the ACK.
    mc::Packet mp{};
    mp.set(mc::type_multipart, mc::route_direct);
    mp.payload[0] = (1 << 4) | mc::type_ack;
    meshtastic::put32(mp.payload.data() + 1, ack);
    mp.payload[5] = 0;
    mp.payload[6] = 0x33;
    mp.payload_len = 7;
    LoRaRadio::Frame f{};
    const auto v = frame(mp);
    std::memcpy(f.data.data(), v.data(), v.size());
    f.size = v.size();
    s.ra.inbox.push_back(f);
    s.run(200);
    CHECK(Sim::find(s.ea, CoreNode::EventKind::delivered, 31) != nullptr);
    CHECK(!Sim::find(s.ea, CoreNode::EventKind::failed, 31));
}

// v0.1.235: crypto on a worker that finishes jobs only when told, as the
// device's task does a few hundred milliseconds later. Nothing heavy may run
// inside service(): adverts wait for signatures, messages for secrets, and a
// private packet that arrives before its secret is kept and read later.
struct DeferredWorker final : Worker {
    std::vector<Job*> queue;
    unsigned ran = 0;
    bool submit(Job& job) noexcept override {
        if (!job.claim()) return false;
        queue.push_back(&job);
        return true;
    }
    void drain() {
        for (auto* j : queue) {
            j->run();
            j->finish();
            ++ran;
        }
        queue.clear();
    }
};
void slow_worker(std::uint64_t drain_every_ms) {
    const auto ka = keys_from(a_seed), kb = keys_from(b_seed);
    Sim s(true);
    DeferredWorker w;
    s.a.attach_worker(w);
    s.b.attach_worker(w);
    REQUIRE(s.a.start(core_config(ka, "Alice", golden_ts), s.now));
    REQUIRE(s.b.start(core_config(kb, "Bob"), s.now));
    std::uint64_t since = 0;
    bool saw_pending_advert = false;
    auto run = [&](std::uint64_t ms) {
        for (std::uint64_t t = 0; t < ms; t += 50) {
            s.now += 50;
            since += 50;
            s.a.service(s.now);
            s.b.service(s.now);
            s.rep.service();
            if (s.a.working() || s.b.working()) saw_pending_advert = true;
            if (since >= drain_every_ms) {
                w.drain();
                since = 0;
            }
            CoreNode::Event e{};
            while (s.a.poll(e))
                s.ea.push_back(e);
            while (s.b.poll(e))
                s.eb.push_back(e);
        }
    };
    run(36000);
    CHECK(saw_pending_advert && w.ran >= 4);  // two signatures and two checks, at least
    REQUIRE(s.a.find(kb.pub) && s.b.find(ka.pub));
    REQUIRE(s.a.send_text(kb.pub, "slow hello", 41));
    run(20000);
    const auto* got = Sim::find(s.eb, CoreNode::EventKind::text);
    REQUIRE(got != nullptr);
    CHECK(std::string(got->text.chars.data()) == "slow hello");
    CHECK(Sim::find(s.ea, CoreNode::EventKind::delivered, 41) != nullptr);
    REQUIRE(s.b.send_text(ka.pub, "slow reply", 42));
    run(20000);
    CHECK(Sim::find(s.eb, CoreNode::EventKind::delivered, 42) != nullptr);
    CHECK(s.a.find(kb.pub)->route_known() && s.b.find(ka.pub)->route_known());
}
// A packet from someone whose secret is not made yet is kept, then read.
void kept_until_secret() {
    const auto ka = keys_from(a_seed), kb = keys_from(b_seed);
    Sim s(false);
    REQUIRE(s.a.start(core_config(ka, "Alice"), s.now));
    REQUIRE(s.b.start(core_config(kb, "Bob"), s.now));
    s.run(32000);
    REQUIRE(s.b.find(ka.pub));
    // Bob forgets every secret (a restore), and his worker is now slow.
    std::vector<std::uint8_t> buf(CoreNode::saved_max);
    const auto n = s.b.save(buf.data(), buf.size());
    REQUIRE(s.b.restore(buf.data(), n));
    DeferredWorker w;
    s.b.attach_worker(w);
    REQUIRE(s.a.send_text(kb.pub, "wait for it", 43));
    s.run(1500);
    CHECK(!Sim::find(s.eb, CoreNode::EventKind::text));
    CHECK(s.b.stats().kept >= 1 && s.b.working());
    w.drain();
    s.run(3000);
    const auto* got = Sim::find(s.eb, CoreNode::EventKind::text);
    REQUIRE(got != nullptr);
    CHECK(std::string(got->text.chars.data()) == "wait for it");
    w.drain();
    s.run(6000);
    w.drain();
    s.run(6000);
    CHECK(Sim::find(s.ea, CoreNode::EventKind::delivered, 43) != nullptr);
}

}  // namespace

// v0.1.238: the ring both nodes use to drop what they already handled.
void recent_ring() {
    Recent<std::uint32_t, 3> r;
    CHECK(!r.seen_or_remember(7) && r.seen_or_remember(7) && r.contains(7));
    CHECK(!r.seen_or_remember(8) && !r.seen_or_remember(9));
    CHECK(!r.seen_or_remember(10));  // drops 7, the oldest
    CHECK(!r.contains(7) && r.contains(8) && r.contains(9) && r.contains(10));
    r.clear();
    CHECK(!r.contains(8) && r.contains(0));  // starts filled with T{}, as before
}

int main() {
    aes_decrypt();
    sha512_vectors();
    ed25519_vectors();
    golden_packets();
    codec_rules();
    radio_parameters();
    companions_meet_and_message(false);
    companions_meet_and_message(true);
    retries_then_failure();
    adverts_filtered();
    saved_peers_and_clock();
    refuses_bad_config();
    hashtag_channels();
    multipart_ack();
    slow_worker(400);
    slow_worker(3000);
    slow_worker(50);
    kept_until_secret();
    recent_ring();
    return meshable_test::summary("meshcore_core");
}
