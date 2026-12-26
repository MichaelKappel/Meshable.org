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
    const SimRadio* unheard{};  // sends, and nobody receives it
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
    if (!air->drop_all && air->unheard != this)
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

// Written again under the same token, an unanswered message stays the same
// message (v0.1.251): its time, the next attempt numbers, no packet twice.
void sent_again_is_the_same_message() {
    const auto ka = keys_from(a_seed), kb = keys_from(b_seed);
    Sim s(false);
    REQUIRE(s.a.start(core_config(ka, "Alice"), s.now));
    REQUIRE(s.b.start(core_config(kb, "Bob"), s.now));
    s.run(32000);
    const auto texts = [&] {
        std::vector<CoreNode::Event> out;
        for (const auto& e : s.eb)
            if (e.kind == CoreNode::EventKind::text) out.push_back(e);
        return out;
    };
    // Bob hears Alice, his receipts are lost.
    s.air.unheard = &s.rb;
    s.eb.clear();
    s.ea.clear();
    const auto before = s.ra.sent.size();
    for (int round = 0; round < 3; ++round) {
        REQUIRE(s.a.send_text(kb.pub, "are you there", 7));
        s.run(45000);
    }
    CHECK(s.ra.sent.size() == before + 9);
    std::vector<mc::Hash> packets;
    for (std::size_t i = before; i < s.ra.sent.size(); ++i) {
        mc::Packet p{};
        REQUIRE(mc::parse(s.ra.sent[i].data(), s.ra.sent[i].size(), p));
        const auto h = mc::packet_hash(p);
        CHECK(std::find(packets.begin(), packets.end(), h) == packets.end());
        packets.push_back(h);
    }
    const auto got = texts();
    REQUIRE(!got.empty());
    for (const auto& e : got)
        CHECK(e.timestamp == got[0].timestamp && e.text.view() == "are you there");
    // The next one is another message, also when it says the same.
    REQUIRE(s.a.send_text(kb.pub, "are you there", 8));
    s.run(45000);
    CHECK(texts().back().timestamp != got[0].timestamp);
    // As is the same number with other words (a device that starts to count anew).
    REQUIRE(s.a.send_text(kb.pub, "something else", 7));
    s.run(45000);
    CHECK(texts().back().timestamp != got[0].timestamp &&
          texts().back().text.view() == "something else");

    // A receipt that comes after the last try still counts, once.
    std::vector<std::uint8_t> receipt;
    s.rb.sent.clear();
    REQUIRE(s.a.send_text(kb.pub, "late", 9));
    s.run(45000);
    CHECK(Sim::find(s.ea, CoreNode::EventKind::failed, 9) != nullptr);
    CHECK(!Sim::find(s.ea, CoreNode::EventKind::delivered, 9));
    REQUIRE(!s.rb.sent.empty());
    receipt = s.rb.sent.front();
    const auto hand = [&](const std::vector<std::uint8_t>& frame_bytes) {
        LoRaRadio::Frame f{};
        std::memcpy(f.data.data(), frame_bytes.data(), frame_bytes.size());
        f.size = frame_bytes.size();
        s.ra.inbox.push_back(f);
        s.run(200);
    };
    hand(receipt);
    CHECK(Sim::find(s.ea, CoreNode::EventKind::delivered, 9) != nullptr);
    s.ea.clear();
    for (const auto& r : s.rb.sent)
        hand(r);
    CHECK(!Sim::find(s.ea, CoreNode::EventKind::delivered));

    // To a channel nobody confirms. When the chip fails with the packet on the
    // air already, the same packet goes out again and is shown once.
    const auto on_channel = [&] {
        std::size_t n = 0;
        for (const auto& e : s.eb)
            n += e.kind == CoreNode::EventKind::channel;
        return n;
    };
    s.run(10000);
    s.eb.clear();
    REQUIRE(s.a.send_channel("hello all", 30));
    const auto quiet = s.ra.sent.size();
    for (int i = 0; i < 200 && s.ra.sent.size() == quiet; ++i)
        s.a.service(s.now += 50);  // on the air, and the chip is lost before it says so
    REQUIRE(s.ra.sent.size() == quiet + 1);
    s.a.stop();
    REQUIRE(s.a.start(core_config(ka, "Alice"), s.now));
    s.run(1000);
    CHECK(on_channel() == 1);
    REQUIRE(s.a.send_channel("hello all", 30));
    s.run(5000);
    CHECK(on_channel() == 1 && s.ra.sent.size() == quiet + 2 &&
          s.ra.sent[quiet] == s.ra.sent[quiet + 1]);
    CHECK(Sim::find(s.ea, CoreNode::EventKind::delivered, 30) != nullptr);
    // Once it is out, the same words under the same number are another one.
    REQUIRE(s.a.send_channel("hello all", 30));
    s.run(5000);
    CHECK(on_channel() == 2);

    // While it is being sent again, a receipt for the earlier try ends that.
    s.rb.sent.clear();
    REQUIRE(s.a.send_text(kb.pub, "early try", 10));
    s.run(45000);
    REQUIRE(!s.rb.sent.empty());
    receipt = s.rb.sent.front();
    REQUIRE(s.a.send_text(kb.pub, "early try", 10));
    s.run(2000);
    const auto sent = s.ra.sent.size();
    s.ea.clear();
    hand(receipt);
    CHECK(Sim::find(s.ea, CoreNode::EventKind::delivered, 10) != nullptr);
    s.run(45000);
    CHECK(!Sim::find(s.ea, CoreNode::EventKind::failed, 10));
    CHECK(s.ra.sent.size() <= sent + 2);  // Alice's own reply to Bob's path at most

    // Sixteen messages are remembered; the one before them is a new message.
    // Bob's device shows a message once, whatever the attempt number.
    const auto shown = [&](std::uint32_t token, const char* text) {
        s.eb.clear();
        CHECK(s.a.send_text(kb.pub, text, token));
        s.run(45000);
        return texts().size();
    };
    for (std::uint32_t t = 100; t < 117; ++t)
        CHECK(shown(t, "one of many") == 1);
    for (std::uint32_t t = 101; t < 117; ++t)
        CHECK(shown(t, "one of many") == 0);
    CHECK(shown(100, "one of many") == 1);
    // The attempt number has one byte, and 255 is not a number (it would read
    // as padding): the message starts anew before that.
    CHECK(shown(200, "persistent") == 1);
    unsigned rounds = 1;
    while (rounds < 100 && !shown(200, "persistent"))
        ++rounds;
    CHECK(rounds == 85);

    // The longest text has no room for numbers above 3: each round is new, and
    // so are its packets.
    const std::string longest(mc::max_text, 'w');
    s.eb.clear();
    const auto from = s.ra.sent.size();
    for (int round = 0; round < 2; ++round) {
        REQUIRE(s.a.send_text(kb.pub, longest.c_str(), 11));
        s.run(60000);
    }
    CHECK(s.ra.sent.size() == from + 6);
    const auto long_ones = texts();
    REQUIRE(long_ones.size() >= 2);
    CHECK(long_ones.front().timestamp != long_ones.back().timestamp);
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

// Repeaters give names to routes (v0.1.250): only with a true signature, only
// when nothing else waits, and never as people.
void repeater_names() {
    const auto kb = keys_from(b_seed);
    SimRadio r;
    Air air;
    r.air = &air;
    CoreNode n(r);
    REQUIRE(n.start(core_config(kb, "Bob"), 0));
    std::uint64_t t = 0;
    auto deliver = [&](const mc::Packet& p) {
        LoRaRadio::Frame f{};
        const auto v = frame(p);
        std::memcpy(f.data.data(), v.data(), v.size());
        f.size = v.size();
        r.inbox.push_back(f);
        n.service(t += 10);
    };
    // Seeds counted up until the IDs start as wanted.
    unsigned used = 0;
    const auto key = [&](int first) {
        for (;;) {
            char seed[65];
            std::snprintf(seed, sizeof seed, "%04x5a%058x", ++used, 0u);
            const auto k = keys_from(seed);
            if (k.pub[0] != 0 && k.pub[0] != 0xff && (first < 0 || k.pub[0] == first)) return k;
        }
    };
    const auto hill = key(-1);
    const auto id = hill.pub.data();
    mc::Packet p{};
    mc::make_advert(p, hill.pub, hill.prv, golden_ts, mc::advert_repeater, "Hilltop");
    auto forged = p;
    forged.payload[40] ^= 1;
    deliver(forged);
    CHECK(n.name_of(id, 1).empty() && n.stats().adverts_bad == 1 && !n.places_epoch());
    deliver(p);
    CHECK(n.name_of(id, 1).view() == "Hilltop" && n.name_of(id, 3).view() == "Hilltop");
    CHECK(n.places_epoch() == 1 && !n.find(hill.pub));
    // An older one says nothing new and is not worth checking; a newer renames.
    auto old = p;
    mc::make_advert(old, hill.pub, hill.prv, golden_ts - 1, mc::advert_repeater, "Before");
    old.payload[40] ^= 1;
    deliver(old);
    CHECK(n.stats().adverts_bad == 1 && n.name_of(id, 1).view() == "Hilltop");
    mc::make_advert(p, hill.pub, hill.prv, golden_ts + 1, mc::advert_repeater, "Hilltop");
    deliver(p);
    CHECK(n.places_epoch() == 1);
    mc::make_advert(p, hill.pub, hill.prv, golden_ts + 2, mc::advert_room,
                    "A room with a very long name");
    deliver(p);
    CHECK(n.places_epoch() == 2 && n.name_of(id, 2).view() == "A room with a very l");
    // Sensors do not pass anything on.
    const auto other = key(-1);
    mc::make_advert(p, other.pub, other.prv, golden_ts, mc::advert_sensor, "Rain");
    deliver(p);
    CHECK(n.name_of(other.pub.data(), 3).empty());
    // Two that start alike: no name, rather than a wrong one. A person counts too.
    const auto twin = key(hill.pub[0]);
    mc::make_advert(p, twin.pub, twin.prv, golden_ts, mc::advert_chat, "Twin");
    deliver(p);
    CHECK(n.name_of(id, 1).empty() && n.name_of(id, 3).view() == "A room with a very l" &&
          n.name_of(twin.pub.data(), 3).view() == "Twin");
    // The list is bounded: the one not heard for the longest time makes room.
    std::vector<meshable::mesh::ed25519::PublicKey> many;
    for (std::size_t i = 0; i < CoreNode::places_capacity; ++i) {
        const auto k = key(-1);
        many.push_back(k.pub);
        char name[8];
        std::snprintf(name, sizeof name, "R%u", static_cast<unsigned>(i));
        mc::make_advert(p, k.pub, k.prv, golden_ts, mc::advert_repeater, name);
        deliver(p);
    }
    CHECK(n.name_of(id, 3).empty());
    for (std::size_t i = 0; i < many.size(); ++i)
        CHECK(n.name_of(many[i].data(), 3).view() == "R" + std::to_string(i));
    // Across a restart, and not from a damaged record.
    std::uint8_t b[CoreNode::places_max];
    const auto size = n.save_places(b, sizeof b);
    CHECK(size == 5 + 12 * 4 + 10 * 2 + 2 * 3 && !n.save_places(b, sizeof b - 1));
    CoreNode again(r);
    again.restore_places(b, size);
    CHECK(again.name_of(many[11].data(), 3).view() == "R11" && !again.places_epoch());
    for (std::size_t cut = 0; cut < size; ++cut) {
        CoreNode part(r);
        part.restore_places(b, cut);
        CHECK(part.name_of(many[10].data(), 3).empty());  // the last in the record
    }
    b[3] = 2;
    CoreNode later(r);
    later.restore_places(b, size);
    CHECK(later.name_of(many[0].data(), 3).empty());
    // Another identity starts without them.
    CHECK(n.forget_identity() && n.name_of(many[0].data(), 3).empty());
}

void forgets_a_route() {
    const auto ka = keys_from(a_seed), kb = keys_from(b_seed);
    Sim s(true);
    REQUIRE(s.a.start(core_config(ka, "Alice", golden_ts), s.now));
    REQUIRE(s.b.start(core_config(kb, "Bob"), s.now));
    s.run(32000);
    CHECK(!s.a.forget_route(kb.pub));  // none yet
    REQUIRE(s.a.send_text(kb.pub, "x", 1));
    s.run(8000);
    REQUIRE(s.a.find(kb.pub) && s.a.find(kb.pub)->route_known());
    const auto epoch = s.a.epoch();
    CHECK(s.a.forget_route(kb.pub) && !s.a.find(kb.pub)->route_known() && s.a.epoch() != epoch);
    CHECK(!s.a.forget_route(kb.pub) && !s.a.forget_route(ka.pub));
    REQUIRE(s.a.send_text(kb.pub, "y", 2));
    s.run(8000);
    CHECK(s.a.find(kb.pub)->route_known());
}

// How well the repeaters on a known route hear each other (v0.1.251), by the
// rules of Mesh::onRecvPacket: the path holds signals, the payload the hashes.
void asks_along_a_route() {
    const auto ka = keys_from(a_seed), kb = keys_from(b_seed);
    const auto with_route = [&](CoreNode& n, std::size_t count, std::size_t bytes) {
        std::vector<std::uint8_t> r{'M', 'C', 'P', 1, 0, 0, 0, 0, 1};
        r.insert(r.end(), kb.pub.begin(), kb.pub.end());
        r.insert(r.end(), {mc::advert_chat, 0, 0, 0, 0});
        r.push_back(static_cast<std::uint8_t>(count | (bytes - 1) << 6));
        for (std::size_t i = 0; i < count * bytes; ++i)
            r.push_back(static_cast<std::uint8_t>(0x20 + i));
        r.insert(r.end(), {3, 'B', 'o', 'b'});
        REQUIRE(n.restore(r.data(), r.size()));
    };
    for (const std::size_t bytes : {1u, 2u, 3u}) {
        Air air;
        SimRadio radio;
        radio.air = &air;
        CoreNode n(radio);
        std::uint64_t now = 1000;
        const auto run = [&](std::uint64_t ms) {
            for (std::uint64_t t = 0; t < ms; t += 50)
                n.service(now += 50);
        };
        CHECK(!n.trace(kb.pub));
        REQUIRE(n.start(core_config(ka, "Alice"), now));
        CHECK(!n.trace(kb.pub) && !n.traced(kb.pub));  // nobody of that name
        with_route(n, 3, bytes);
        CHECK(!n.traced(kb.pub));
        REQUIRE(n.trace(kb.pub));
        CHECK(n.traced(kb.pub) && n.tracing().state == CoreNode::Trace::State::waiting);
        CHECK(!n.trace(kb.pub));  // one question at a time
        run(1000);
        REQUIRE(radio.sent.size() == 1);
        mc::Packet p{};
        REQUIRE(mc::parse(radio.sent[0].data(), radio.sent[0].size(), p));
        const std::size_t size = bytes == 1 ? 1 : 2;
        CHECK(p.direct() && p.type() == mc::type_trace && p.path_len == 0 &&
              p.payload_len == 9 + 5 * size && p.payload[8] == size - 1);
        for (std::size_t i = 0; i < 5; ++i)  // out over 0, 1, 2 and back over 1, 0
            for (std::size_t k = 0; k < size; ++k)
                CHECK(p.payload[9 + i * size + k] == 0x20 + (i < 3 ? i : 4 - i) * bytes + k);
        const auto hear = [&](const mc::Packet& back, int snr) {
            LoRaRadio::Frame f{};
            const auto v = frame(back);
            std::memcpy(f.data.data(), v.data(), v.size());
            f.size = v.size();
            f.snr_db = static_cast<std::int8_t>(snr);
            radio.inbox.push_back(f);
            run(100);
        };
        auto back = p;
        back.path_len = 4;  // the first repeater, heard on its way back to it
        hear(back, 3);
        CHECK(n.tracing().state == CoreNode::Trace::State::waiting);
        back.path_len = 5;
        for (std::size_t i = 0; i < 5; ++i)
            back.path[i] = static_cast<std::uint8_t>(-10 * static_cast<int>(i) - 1);
        auto other = back;
        other.payload[0] ^= 1;  // somebody else's question
        hear(other, 3);
        CHECK(n.tracing().state == CoreNode::Trace::State::waiting);
        hear(back, -7);
        const auto& t = n.tracing();
        CHECK(t.state == CoreNode::Trace::State::known && t.there[0] == -1 && t.there[1] == -11 &&
              t.there[2] == -21 && t.back[0] == -31 && t.back[1] == -41 && t.here == -28);
        back.path[0] = 99;
        hear(back, 1);  // once more, over another way: the first answer stays
        CHECK(t.there[0] == -1 && t.here == -28 && radio.sent.size() == 1);
        // Another route is another question; one that is not known is none.
        with_route(n, 8, bytes);
        CHECK(!n.traced(kb.pub) && !n.trace(kb.pub));
        run(CoreNode::trace_gap_ms);
        REQUIRE(n.trace(kb.pub));
        run(33900);
        CHECK(t.state == CoreNode::Trace::State::waiting);
        run(200);
        CHECK(t.state == CoreNode::Trace::State::silent && n.traced(kb.pub));
        for (const std::size_t count : {0u, 9u}) {
            with_route(n, count, bytes);
            CHECK(!n.trace(kb.pub));
        }
        CHECK(n.forget_route(kb.pub) && !n.trace(kb.pub));
        with_route(n, 1, bytes);
        REQUIRE(n.trace(kb.pub));
        CHECK(n.forget_identity() && n.tracing().state == CoreNode::Trace::State::none);
    }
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
    CHECK(!s.a.set_channel(0, "#x") && !s.a.set_channel(CoreNode::channels_capacity, "#x") &&
          !s.a.set_channel(2, "nohash"));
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

// v0.1.244: from the mutation survivors of the node (tools/mutate.py).
struct RefusingWorker final : Worker {
    int refuse = 0;
    bool submit(Job& job) noexcept override {
        if (refuse > 0) return --refuse, false;
        return Worker::submit(job);
    }
};
Keys nth_keys(unsigned n) {
    ed25519::Seed seed{};
    seed[0] = static_cast<std::uint8_t>(n);
    seed[1] = static_cast<std::uint8_t>(n >> 8);
    seed[2] = 0x5a;
    Keys k{};
    ed25519::keypair(seed, k.pub, k.prv);
    return k;
}
void hear(CoreNode& node, SimRadio& r, std::uint64_t& now, const mc::Packet& p) {
    LoRaRadio::Frame f{};
    const auto v = frame(p);
    std::memcpy(f.data.data(), v.data(), v.size());
    f.size = v.size();
    r.inbox.push_back(f);
    node.service(now += 50);
}
void node_details() {
    const auto ka = keys_from(a_seed);
    std::uint64_t now = 1000;
    Air air;
    SimRadio r;
    r.air = &air;
    CoreNode a(r);
    REQUIRE(a.start(core_config(ka, "Alice", golden_ts), now));
    auto meet = [&](const Keys& k, const char* name, std::uint32_t ts) {
        mc::Packet p{};
        mc::make_advert(p, k.pub, k.prv, ts, mc::advert_chat, name);
        hear(a, r, now, p);
    };
    // Two people whose keys start with the same byte: the hash in a packet
    // means either, and the checksum decides, whoever was heard first.
    unsigned first = 1, second = 0;
    const auto k1 = nth_keys(first);
    for (second = first + 1; nth_keys(second).pub[0] != k1.pub[0];)
        ++second;
    const auto k2 = nth_keys(second);
    meet(k1, "One", 10);
    meet(k2, "Two", 10);
    REQUIRE(a.find(k1.pub) && a.find(k2.pub));
    auto write = [&](const Keys& from, const char* text, std::uint8_t attempt, std::uint32_t ts) {
        x25519::Key k{};
        mc::Secret secret{};
        ed25519::key_exchange(from.prv, ka.pub, k);
        std::memcpy(secret.data(), k.data(), 32);
        std::uint8_t body[5 + mc::max_text + 2];
        std::uint32_t ack = 0;
        const auto n = mc::text_body(body, ts, attempt, text, from.pub, ack);
        mc::Packet p{};
        mc::make_datagram(p, mc::type_txt, ka.pub[0], from.pub[0], secret, body, n);
        hear(a, r, now, p);
        return std::pair(secret, ack);
    };
    CoreNode::Event e{};
    while (a.poll(e)) {
    }
    write(k1, "from one", 0, 100);
    CHECK(a.poll(e) && e.kind == CoreNode::EventKind::text && e.from == k1.pub &&
          e.name.view() == "One");
    // The acknowledgement repeats the sender's extended attempt number (from
    // the fourth try on), so repeaters do not take it for the earlier one.
    for (const std::uint8_t attempt : {std::uint8_t{4}, std::uint8_t{9}, std::uint8_t{1}}) {
        for (int i = 0; i < 100; ++i)
            a.service(now += 50);  // earlier replies go out first
        r.sent.clear();
        const auto [secret, ack] = write(k2, "from two", attempt, 200u + attempt);
        CHECK(a.poll(e) && e.kind == CoreNode::EventKind::text && e.from == k2.pub);
        for (int i = 0; i < 100 && r.sent.empty(); ++i)
            a.service(now += 50);
        REQUIRE(r.sent.size() == 1);
        mc::Packet p{};
        std::uint8_t plain[mc::max_payload];
        REQUIRE(mc::parse(r.sent[0].data(), r.sent[0].size(), p) && p.type() == mc::type_path);
        const auto n = mc::mac_then_decrypt(secret, plain, sizeof plain, p.payload.data() + 2,
                                            p.payload_len - 2);
        REQUIRE(n == 16);  // no path, type 3, the ACK, the attempt, one random byte
        CHECK(plain[0] == 0 && (plain[1] & 15) == mc::type_ack);
        CHECK(meshtastic::get32(plain + 2) == ack && plain[6] == (attempt > 3 ? attempt : 0));
    }
    // An advert that finds the worker's queue full is checked a moment later.
    RefusingWorker w;
    a.attach_worker(w);
    w.refuse = 3;
    const auto k3 = nth_keys(first + 1 == second ? first + 2 : first + 1);
    meet(k3, "Three", 5);
    for (int i = 0; i < 4; ++i)
        a.service(now += 50);
    CHECK(a.find(k3.pub) && a.find(k3.pub)->name.view() == "Three");
    // The same or an older advert changes nothing; a newer one renames.
    while (a.poll(e)) {
    }
    meet(k3, "Old", 5);
    meet(k3, "Older", 4);
    CHECK(!a.poll(e) && a.find(k3.pub)->name.view() == "Three");
    meet(k3, "Three", 6);
    CHECK(a.poll(e) && e.kind == CoreNode::EventKind::peer && !e.is_new);
    meet(k3, "Drei", 7);
    CHECK(a.poll(e) && e.is_new && a.find(k3.pub)->name.view() == "Drei");

    // Saved people: every room and every truncation.
    std::vector<std::uint8_t> buf(CoreNode::saved_max);
    const auto n = a.save(buf.data(), buf.size());
    CHECK(n == 9 + 3 * 39 + 3 + 3 + 4);
    for (std::size_t cap = 0; cap <= n; ++cap) {
        std::vector<std::uint8_t> room(cap);
        CHECK(a.save(room.data(), cap) == (cap == n ? n : 0));
        const std::vector<std::uint8_t> part(buf.begin(),
                                             buf.begin() + static_cast<std::ptrdiff_t>(cap));
        CoreNode other(r);
        CHECK(other.restore(part.data(), cap) == (cap == n));
        CHECK((other.find(k3.pub) != nullptr) == (cap == n));
    }
    for (std::size_t i = 0; i < 4; ++i) {
        auto bad = buf;
        ++bad[i];
        CHECK(!CoreNode(r).restore(bad.data(), n));
    }
    CHECK(!CoreNode(r).restore(nullptr, 9));
    {
        CoreNode later(r);  // time goes on from what was saved, never back
        REQUIRE(later.restore(buf.data(), n));
        CHECK(later.find(k3.pub)->last_advert == 7);
        const auto saved = meshtastic::get32(buf.data() + 4);
        CHECK(later.clock_now() > saved - 1 && later.clock_now() <= saved + 1);
    }

    // The list full: whoever was heard longest ago makes room.
    a.attach_worker(inline_worker());
    unsigned n_keys = 1000;
    while (std::count_if(a.peers().begin(), a.peers().end(),
                         [](const auto& p) { return p.used(); }) < 32)
        meet(nth_keys(n_keys++), "Filler", 1);
    write(k1, "still here", 0, 300);
    meet(nth_keys(n_keys++), "New", 1);
    CHECK(a.find(k1.pub) && !a.find(k3.pub) + !a.find(k2.pub) == 1);
}
// A message whose secret is still being made does not hold up the others.
void waiting_message_lets_others_pass() {
    const auto ka = keys_from(a_seed), kb = keys_from(b_seed);
    Sim s(false);
    DeferredWorker w;
    REQUIRE(s.a.start(core_config(ka, "Alice", golden_ts), s.now));
    s.run(30000);  // its own advert is out
    s.a.attach_worker(w);
    REQUIRE(s.a.add_peer(kb.pub, "Bob"));
    s.ra.sent.clear();
    REQUIRE(s.a.send_text(kb.pub, "waits", 1) && s.a.send_channel("goes", 2));
    s.run(3000);
    CHECK(s.ra.sent.size() == 1 && Sim::find(s.ea, CoreNode::EventKind::delivered, 2) &&
          !Sim::find(s.ea, CoreNode::EventKind::delivered, 1));
}

std::size_t count_type(const SimRadio& r, std::uint8_t type) {
    std::size_t n = 0;
    for (const auto& f : r.sent) {
        mc::Packet p{};
        n += mc::parse(f.data(), f.size(), p) && p.type() == type;
    }
    return n;
}
void clock_and_first_try() {
    const auto ka = keys_from(a_seed), kb = keys_from(b_seed), kc = nth_keys(77);
    Sim s(true);
    // Bob has no clock: he takes Alice's from her advert, to the second.
    REQUIRE(s.a.start(core_config(ka, "Alice", golden_ts), s.now));
    REQUIRE(s.b.start(core_config(kb, "Bob"), s.now));
    s.run(32000);
    const auto* bob = s.a.find(kb.pub);
    REQUIRE(bob && s.b.find(ka.pub));
    const auto drift =
        static_cast<std::int64_t>(s.b.clock_now()) - static_cast<std::int64_t>(s.a.clock_now());
    CHECK(drift >= -2 && drift <= 2);
    // One minute ahead is left alone, more is followed, never back.
    auto advert_at = [&](std::uint32_t ts) {
        mc::Packet p{};
        mc::make_advert(p, kc.pub, kc.prv, ts, mc::advert_chat, "Clock");
        const auto before = s.b.clock_now();
        hear(s.b, s.rb, s.now, p);
        return static_cast<std::int64_t>(s.b.clock_now()) - before;
    };
    CHECK(advert_at(s.b.clock_now() + 60) <= 1);
    const auto jump = advert_at(s.b.clock_now() + 500);
    CHECK(jump >= 499 && jump <= 501);
    CHECK(advert_at(s.b.clock_now() + 100) >= 99 && advert_at(5) <= 1);
    // Delivered on the first try, although a repeater is in between: the
    // acknowledgement inside the path return is read (retries hid this).
    s.ra.sent.clear();
    REQUIRE(s.a.send_text(kb.pub, "once", 1));
    s.run(4000);
    CHECK(Sim::find(s.ea, CoreNode::EventKind::delivered, 1) &&
          count_type(s.ra, mc::type_txt) == 1);
    CHECK(bob->route_known() && bob->out_len == 1);
    REQUIRE(s.a.send_text(kb.pub, "again", 2));
    s.run(4000);
    CHECK(Sim::find(s.ea, CoreNode::EventKind::delivered, 2) &&
          count_type(s.ra, mc::type_txt) == 2);
    // Messages in the same second still get different, rising times.
    s.eb.clear();
    for (std::uint32_t i = 0; i < 4; ++i)
        REQUIRE(s.a.send_channel("tick", 10 + i));
    s.run(6000);
    std::uint32_t last = 0;
    unsigned ticks = 0;
    for (const auto& e : s.eb)
        if (e.kind == CoreNode::EventKind::channel) {
            CHECK(e.timestamp != last);
            last = e.timestamp;
            ++ticks;
        }
    CHECK(ticks == 4);
    // Another key: secrets are made anew, so people already known still get through.
    REQUIRE(s.a.start(core_config(kc, "Carol", 0), s.now));
    s.run(32000);
    CHECK(s.a.clock_now() >= golden_ts);
    REQUIRE(s.a.send_text(kb.pub, "new key", 3));
    s.eb.clear();
    s.run(6000);
    const auto* got = Sim::find(s.eb, CoreNode::EventKind::text);
    CHECK(got && got->from == kc.pub && Sim::find(s.ea, CoreNode::EventKind::delivered, 3));
}
void unanswered_and_unread() {
    const auto ka = keys_from(a_seed), kb = keys_from(b_seed);
    Air air;
    SimRadio r;
    r.air = &air;
    CoreNode a(r);
    std::uint64_t now = 1000;
    REQUIRE(a.start(core_config(ka, "Alice", golden_ts), now));
    // Its own advert: once after the start, then every twelve hours.
    for (int i = 0; i < 13 * 360; ++i)
        a.service(now += 10000);
    CHECK(count_type(r, mc::type_advert) == 2);
    // A secret that never comes: the message fails after 20 seconds, once.
    DeferredWorker w;
    a.attach_worker(w);
    REQUIRE(a.add_peer(kb.pub, "Bob") && a.send_text(kb.pub, "x", 1));
    CHECK(a.working() == false);
    unsigned failed = 0;
    const auto start = now;
    std::uint64_t when = 0;
    CoreNode::Event e{};
    for (int i = 0; i < 600; ++i) {
        a.service(now += 100);
        while (a.poll(e))
            if (e.kind == CoreNode::EventKind::failed && e.token == 1) ++failed, when = now;
    }
    CHECK(failed == 1 && when - start >= 20000 && when - start <= 20500);
    CHECK(a.working() && !a.forget_identity());  // the worker still has the job
    w.drain();
    a.service(now += 100);
    CHECK(!a.working() && a.forget_identity() && !a.find(kb.pub));
    // Nobody reads the events: the newest are kept, in order.
    a.attach_worker(inline_worker());
    REQUIRE(a.start(core_config(ka, "Alice", golden_ts), now));
    for (std::uint32_t i = 1; i <= 15; ++i) {
        REQUIRE(a.send_channel("x", i));
        for (int k = 0; k < 20; ++k)
            a.service(now += 100);
    }
    std::vector<std::uint32_t> tokens;
    while (a.poll(e))
        tokens.push_back(e.token);
    std::vector<std::uint32_t> want;
    for (std::uint32_t i = 16 - CoreNode::events_capacity; i <= 15; ++i)
        want.push_back(i);
    CHECK(tokens == want);
}

// v0.1.244: the hourly transmit limit (EU 868: 10 %). MeshCore remembered only
// its last 64 packets, which together never reach 360 seconds there, so the
// limit never took effect.
void hourly_limit() {
    // The counter against an exact list: never less than the last hour, never
    // more than the last 61 minutes.
    AirtimeHour hour;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> sent;
    std::uint64_t t = 5000, seed = 12345;
    for (int i = 0; i < 4000; ++i) {
        seed = seed * 6364136223846793005ull + 1442695040888963407ull;
        t += (seed >> 40) % (i % 500 == 0 ? 5000000 : 30000);
        const auto us = (seed >> 20) % 2000000;
        hour.add(t, us);
        sent.emplace_back(t, us);
        const auto at = t + (seed >> 50) * 100;
        std::uint64_t least = 0, most = 0;
        for (const auto& [when, cost] : sent) {
            if (at - when < 3600000) least += cost;
            if (at - when < 3660000) most += cost;
        }
        const auto used = hour.used(at);
        CHECK(used >= least && used <= most);
    }
    AirtimeHour limit;
    limit.add(1000, 359000000);
    CHECK(limit.allows(1000, 1000000, 100) && !limit.allows(1000, 1000001, 100) &&
          limit.allows(1000, 1000001, 1000) && !limit.allows(1000 + 3599999, 1000001, 100) &&
          limit.allows(1000 + 3660000, 1000001, 100));

    // A node that keeps talking: refused at 360 seconds, and again once the
    // hour moved on, never above it in any hour.
    Sim s(false);
    auto cfg = core_config(keys_from(a_seed), "Alice", golden_ts);
    cfg.settings = {869618, 62500, 8, 8};
    REQUIRE(s.a.start(cfg, s.now));
    const std::string text(s.a.channel_room(), 'x');
    std::vector<std::uint64_t> at;
    std::size_t refused = 0, count = 0;
    for (std::uint32_t i = 1; i <= 1500; ++i) {
        CHECK(s.a.send_channel(text.c_str(), i));
        s.run(5000);
        for (; count < s.ra.sent.size(); ++count)
            at.push_back(s.now);
        for (const auto& e : s.ea)
            if (e.kind == CoreNode::EventKind::failed && e.failure == CoreNode::Failure::busy)
                ++refused;
        s.ea.clear();
    }
    CHECK(refused > 100);
    std::uint64_t worst = 0;
    for (std::size_t i = 0; i < at.size(); ++i) {
        std::uint64_t us = 0;
        for (std::size_t k = i; k < at.size() && at[k] - at[i] < 3590000; ++k)
            us += meshtastic::airtime_us(s.ra.p, s.ra.sent[k].size());
        worst = std::max(worst, us);
    }
    CHECK(worst > 350000000 && worst <= 360000000);
}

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
    sent_again_is_the_same_message();
    adverts_filtered();
    repeater_names();
    forgets_a_route();
    asks_along_a_route();
    saved_peers_and_clock();
    refuses_bad_config();
    hashtag_channels();
    multipart_ack();
    slow_worker(400);
    slow_worker(3000);
    slow_worker(50);
    kept_until_secret();
    recent_ring();
    node_details();
    waiting_message_lets_others_pass();
    clock_and_first_try();
    unanswered_and_unread();
    hourly_limit();
    return meshable_test::summary("meshcore_core");
}
