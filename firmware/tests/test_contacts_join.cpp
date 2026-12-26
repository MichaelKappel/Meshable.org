// Join links and NFC tags, the version 2 contacts record, and two simulated
// Pagers that set up, exchange a join tag and message each other over
// Meshtastic (simulated LoRa air), including private networks and channel
// chat. Bluetooth is present but never turned on.
#include "check.hpp"
#include "meshable/contacts/app.hpp"
#include "meshable/contacts/identity_store.hpp"
#include <string>
#include <vector>
#include <map>
#include <algorithm>

using namespace meshable;
using namespace meshable::contacts;
namespace mtm = meshable::mesh::meshtastic;

namespace {

Join sample_join() {
    Join j{};
    j.meshtastic = {1, meshtastic::long_fast, 0};
    j.meshcore = meshcore::presets[0].settings;
    j.channel.name.assign("Family");
    j.channel.key_size = 16;
    for (std::size_t i = 0; i < 16; ++i)
        j.channel.key[i] = static_cast<std::uint8_t>(0xa0 + i);
    j.key = Join::Key::included;
    j.has_contact = true;
    for (std::size_t i = 0; i < 16; ++i)
        j.id[i] = static_cast<std::uint8_t>(i + 1);
    j.model = Model::pager;
    j.node = 0x04030201;
    j.name.assign("Mike Kappel Pager");
    return j;
}

void codec() {
    auto j = sample_join();
    std::uint8_t buf[join_payload_max];
    auto n = encode(j, buf, sizeof buf);
    REQUIRE(n > 0);
    auto back = decode_join(buf, n);
    REQUIRE(back);
    CHECK(back->meshtastic == j.meshtastic && back->meshcore == j.meshcore &&
          back->channel == j.channel);
    CHECK(back->key == Join::Key::included && back->has_contact && back->id == j.id &&
          back->node == j.node);
    CHECK(back->name == j.name && back->model == Model::pager);
    // Withheld key: the key bytes are not in the payload at all.
    j.key = Join::Key::withheld;
    n = encode(j, buf, sizeof buf);
    back = decode_join(buf, n);
    REQUIRE(back);
    CHECK(back->key == Join::Key::withheld && back->channel.key_size == 1);
    for (std::size_t i = 0; i + 4 <= n; ++i)
        CHECK(!(buf[i] == 0xa0 && buf[i + 1] == 0xa1 && buf[i + 2] == 0xa2));
    // Public channel, no contact.
    Join pub{};
    pub.meshtastic = {3, meshtastic::long_fast, 0};
    n = encode(pub, buf, sizeof buf);
    back = decode_join(buf, n);
    CHECK(back && back->key == Join::Key::public_key && !back->has_contact &&
          back->channel.public_key());
    // Invalid: nothing to offer, private key claimed for a public channel,
    // bad version, wrong flag, repeated tag, truncated.
    CHECK(!encode(Join{}, buf, sizeof buf));
    Join wrong = pub;
    wrong.key = Join::Key::included;
    CHECK(!encode(wrong, buf, sizeof buf));
    n = encode(sample_join(), buf, sizeof buf);
    std::vector<std::uint8_t> v(buf, buf + n);
    auto bad = v;
    bad[2] = 2;
    CHECK(!decode_join(bad.data(), bad.size()));
    bad = v;
    bad[3] = 0;
    CHECK(!decode_join(bad.data(), bad.size()));
    CHECK(!decode_join(v.data(), v.size() - 1));
    bad = v;
    bad.insert(bad.end(), {1, 4, 1, 0, 0, 0});
    CHECK(!decode_join(bad.data(), bad.size()));
    // Unknown TLVs are skipped.
    bad = v;
    bad.insert(bad.end(), {42, 2, 9, 9});
    CHECK(decode_join(bad.data(), bad.size()));
}

// Tamper protection (v0.1.247) travels as version 2, which older devices
// refuse: skipping it would put them on a channel they cannot hear.
void protected_codec() {
    auto j = sample_join();
    std::uint8_t plain[join_payload_max], buf[join_payload_max];
    const auto pn = encode(j, plain, sizeof plain);
    j.channel.aead = true;
    const auto n = encode(j, buf, sizeof buf);
    REQUIRE(pn > 0 && n == pn + 2);
    CHECK(plain[2] == 1 && buf[2] == 2);
    auto back = decode_join(buf, n);
    REQUIRE(back);
    CHECK(back->channel.aead && back->channel == j.channel && back->key == Join::Key::included);
    back = decode_join(plain, pn);
    CHECK(back && !back->channel.aead && back->channel != j.channel);
    // AES-256 keys too, and only the three lengths a key can have.
    auto big = j;
    big.channel.key_size = 32;
    for (std::size_t i = 16; i < 32; ++i)
        big.channel.key[i] = static_cast<std::uint8_t>(i);
    std::uint8_t wide[join_payload_max];
    const auto wn = encode(big, wide, sizeof wide);
    back = decode_join(wide, wn);
    CHECK(wn == n + 16 && back && back->channel == big.channel);
    for (const std::uint8_t len : {std::uint8_t{0}, std::uint8_t{15}, std::uint8_t{31}}) {
        std::vector<std::uint8_t> odd{'M', 'J', 1, 0, 1, 4, 1, 0, 0, 0, 3, len};
        odd.insert(odd.end(), len, 0x55);
        CHECK(!decode_join(odd.data(), odd.size()));
    }
    // Only together with the key itself: not withheld, not for a public channel.
    auto wrong = j;
    wrong.key = Join::Key::withheld;
    CHECK(!encode(wrong, buf, sizeof buf));
    wrong = j;
    wrong.key = Join::Key::public_key;
    wrong.channel.key_size = 1;
    CHECK(!encode(wrong, buf, sizeof buf));
    // Version and TLV 7 belong together, both ways.
    (void)encode(j, buf, sizeof buf);
    std::vector<std::uint8_t> v(buf, buf + n);
    v[2] = 1;
    CHECK(!decode_join(v.data(), v.size()));
    v.assign(plain, plain + pn);
    v[2] = 2;
    CHECK(!decode_join(v.data(), v.size()));
    v[2] = 3;
    CHECK(!decode_join(v.data(), v.size()));
    v.assign(buf, buf + n);
    v.insert(v.end(), {7, 0});
    CHECK(!decode_join(v.data(), v.size()));  // twice
    // Protected but the key withheld or public: made by hand only.
    const std::uint8_t withheld[] = {'M', 'J', 2, 0, 1, 4, 1, 0, 0, 0, 6, 0, 7, 0};
    const std::uint8_t open[] = {'M', 'J', 2, 0, 1, 4, 1, 0, 0, 0, 3, 1, 1, 7, 0};
    CHECK(!decode_join(withheld, sizeof withheld) && !decode_join(open, sizeof open));
    // The same link as the website's test (backend/tests/check_join.js).
    Join shared{};
    shared.meshtastic = {1, meshtastic::long_fast, 0};
    shared.channel = j.channel;
    shared.key = Join::Key::included;
    char url[128];
    const auto u = join_url(shared, url, sizeof url);
    CHECK(std::string(url, u) ==
          "https://meshable.org/join#TUoCAAEEAQAAAAIGRmFtaWx5AxCgoaKjpKWmp6ipqqusra6vBwA");
}

void links_and_tags() {
    const auto j = sample_join();
    char url[256];
    const auto n = join_url(j, url, sizeof url);
    REQUIRE(n > 0);
    const std::string u(url, n);
    CHECK(u.rfind("https://meshable.org/join#", 0) == 0);
    CHECK(u.substr(26).find_first_of("+/=") == std::string::npos);
    auto back = parse_join_url(u);
    CHECK(back && back->node == j.node);
    CHECK(parse_join_url("meshable.org/join#" + u.substr(26)));
    CHECK(parse_join_url("http://www.meshable.org/join/#" + u.substr(26)));
    CHECK(!parse_join_url("https://example.org/join#" + u.substr(26)));
    CHECK(!parse_join_url("https://meshable.org/join#"));
    CHECK(!parse_join_url("https://meshable.org/join#%%%"));
    // base64url known vector (RFC 4648 "foobar" without padding).
    char b[16];
    CHECK(base64url(reinterpret_cast<const std::uint8_t*>("foobar"), 6, b, sizeof b) == 8 &&
          std::string(b) == "Zm9vYmFy");
    CHECK(base64url(reinterpret_cast<const std::uint8_t*>("fo"), 2, b, sizeof b) == 3 &&
          std::string(b) == "Zm8");
    std::uint8_t raw[8];
    CHECK(unbase64url("Zm8", raw, sizeof raw) == 2 && raw[0] == 'f' && raw[1] == 'o');
    CHECK(unbase64url("Z", raw, sizeof raw) == 0);
    // NDEF URI record with the https:// abbreviation, inside a Type 2 TLV.
    std::uint8_t ndef[300], area[320];
    const auto m = ndef_uri(u, ndef, sizeof ndef);
    REQUIRE(m == 4 + 1 + u.size() - 8);
    CHECK(ndef[0] == 0xd1 && ndef[3] == 'U' && ndef[4] == 0x04);
    const auto t = type2_image(ndef, m, area, sizeof area);
    REQUIRE(t > 0);
    CHECK(t % 4 == 0 && area[0] == 0x03 && area[1] == m && area[2 + m] == 0xfe);
    // This large example (long name, MeshCore too) needs an NTAG215 (496).
    CHECK(t > 144 && t <= 496);
    // A typical tag (private 16-byte key, short name, no MeshCore) fits an NTAG213 (144).
    Join typical = j;
    typical.meshcore = {};
    typical.name.assign("Mike");
    char tu[256];
    std::uint8_t tn[300], ta[320];
    const auto tl = join_url(typical, tu, sizeof tu);
    const auto tm = ndef_uri(std::string_view(tu, tl), tn, sizeof tn);
    CHECK(type2_image(tn, tm, ta, sizeof ta) <= 144);
    // The largest private 16-byte key tag for a short name, tamper protected.
    typical.channel.aead = true;
    const auto pl = join_url(typical, tu, sizeof tu);
    const auto pm = ndef_uri(std::string_view(tu, pl), tn, sizeof tn);
    CHECK(pl > tl && type2_image(tn, pm, ta, sizeof ta) <= 144);
    const std::uint8_t* msg = nullptr;
    std::size_t len = 0;
    CHECK(type2_ndef(area, t, msg, len) && len == m);
    char out[300];
    CHECK(ndef_first_uri(msg, len, out, sizeof out) == u.size() && u == out);
    // Lock control TLV before the NDEF TLV is skipped; empty tag has none.
    std::vector<std::uint8_t> with_lock{0x01, 0x03, 0xa0, 0x0c, 0x34};
    with_lock.insert(with_lock.end(), area, area + t);
    CHECK(type2_ndef(with_lock.data(), with_lock.size(), msg, len) && len == m);
    const std::uint8_t blank[8] = {0x03, 0x00, 0xfe, 0, 0, 0, 0, 0};
    CHECK(type2_ndef(blank, 8, msg, len) && len == 0 && !ndef_first_uri(msg, len, out, sizeof out));
    const std::uint8_t cc213[4] = {0xe1, 0x10, 0x12, 0x00}, cc215[4] = {0xe1, 0x10, 0x3e, 0x00};
    CHECK(type2_capacity(cc213) == 144 && type2_capacity(cc215) == 496);
}

void record_v2() {
    Saved s{};
    s.has_identity = true;
    for (std::size_t i = 0; i < 16; ++i)
        s.id[i] = static_cast<std::uint8_t>(i + 9);
    s.name.assign("Alice");
    s.bluetooth = true;
    s.setup_done = true;
    s.lora = false;
    s.settings.meshtastic = {1, meshtastic::long_fast, 0};
    s.channel = sample_join().channel;
    Card paired{};
    for (std::size_t i = 0; i < 16; ++i)
        paired.id[i] = static_cast<std::uint8_t>(i + 40);
    paired.name.assign("Bob");
    paired.node = 0x55667788;
    Address a{};
    a.bytes = {1, 2, 3, 4, 5, 6};
    CHECK(s.book.put(a, paired) == ContactBook::Put::added);
    s.book.at(0)->via = Via::all;
    Card remote = sample_join().id == paired.id ? paired : Card{};
    remote.id = sample_join().id;
    remote.name.assign("Mike");
    remote.node = 0x04030201;
    CHECK(s.book.put_remote(remote) == ContactBook::Put::added);
    std::vector<std::uint8_t> buf(saved_max);
    const auto n = encode(s, buf.data(), buf.size());
    REQUIRE(n > 0);
    Saved back{};
    CHECK(decode(buf.data(), n, back) == Load::ok);
    CHECK(back.setup_done && !back.lora && back.channel == s.channel && back.book.size() == 2);
    CHECK(back.book.at(0)->via == Via::all && back.book.at(0)->card.node == 0x55667788 &&
          back.book.at(0)->paired());
    CHECK(!back.book.at(1)->paired() && back.book.find_node(0x04030201));
    // Empty addresses never match a Bluetooth lookup.
    CHECK(!back.book.find(Address{}));
    // v0.1.221 "Help relay messages" is flag 16 of the same record version, on
    // by default since v0.1.248; turned off is flag 128, which older firmware
    // refuses. Neither flag: an older record, where nobody had chosen.
    CHECK(back.relay && buf[3] == 2 && (buf[4] & 144) == 16);
    const auto with_flags = [&](std::uint8_t clear, std::uint8_t set) {
        std::vector<std::uint8_t> r(buf.begin(), buf.begin() + static_cast<std::ptrdiff_t>(n));
        r[4] = static_cast<std::uint8_t>((r[4] & ~clear) | set);
        const auto crc = crc32(r.data(), r.size() - 4);
        for (unsigned i = 0; i < 4; ++i)
            r[r.size() - 4 + i] = static_cast<std::uint8_t>(crc >> (8 * i));
        return r;
    };
    Saved older{};
    auto undecided = with_flags(144, 0);
    CHECK(decode(undecided.data(), undecided.size(), older) == Load::ok && older.relay);
    auto both = with_flags(0, 144);
    CHECK(decode(both.data(), both.size(), older) == Load::corrupt);
    Saved quiet = s;
    quiet.relay = false;
    std::vector<std::uint8_t> off(saved_max);
    CHECK(encode(quiet, off.data(), off.size()) == n && off[4] == ((buf[4] & ~16) | 128));
    CHECK(decode(off.data(), n, older) == Load::ok && !older.relay && older.lora == back.lora);
    Saved relaying = s;
    std::vector<std::uint8_t> on(saved_max);
    const auto m = encode(relaying, on.data(), on.size());
    REQUIRE(m == n);
    CHECK(on[4] == buf[4]);
    CHECK(std::equal(on.begin() + 5, on.begin() + static_cast<std::ptrdiff_t>(n) - 4,
                     buf.begin() + 5));
    Saved relay_back{};
    CHECK(decode(on.data(), m, relay_back) == Load::ok && relay_back.relay && !relay_back.lora);
    // v0.1.232: flag 32 is "LoRa uses MeshCore"; off leaves the bytes as before.
    CHECK((buf[4] & 32) == 0 && !back.meshcore);
    Saved core = relaying;
    core.meshcore = true;
    std::vector<std::uint8_t> core_on(saved_max);
    const auto cm = encode(core, core_on.data(), core_on.size());
    REQUIRE(cm == n);
    CHECK(core_on[4] == (on[4] | 32));
    Saved core_back{};
    CHECK(decode(core_on.data(), cm, core_back) == Load::ok && core_back.meshcore &&
          core_back.relay);
    // v0.1.247: flag 64 is the channel's tamper protection, only with a private
    // key; off leaves the bytes as before.
    CHECK((buf[4] & 64) == 0 && !back.channel.aead);
    Saved sealed = s;
    sealed.channel.aead = true;
    std::vector<std::uint8_t> sealed_on(saved_max);
    const auto sm = encode(sealed, sealed_on.data(), sealed_on.size());
    REQUIRE(sm == n);
    CHECK(sealed_on[4] == (buf[4] | 64) &&
          std::equal(sealed_on.begin() + 5, sealed_on.begin() + static_cast<std::ptrdiff_t>(n) - 4,
                     buf.begin() + 5));
    Saved sealed_back{};
    CHECK(decode(sealed_on.data(), sm, sealed_back) == Load::ok && sealed_back.channel.aead &&
          sealed_back.channel == sealed.channel);
    sealed.channel = Channel{};
    sealed.channel.aead = true;
    CHECK(!encode(sealed, sealed_on.data(), sealed_on.size()));
    // A version 1 record (v0.1.214) still loads, with public channel defaults.
    std::vector<std::uint8_t> v1{'M', 'B', 'K', 1, 3, 1, 0, 0};
    v1.insert(v1.end(), s.id.begin(), s.id.end());
    v1.push_back(5);
    v1.insert(v1.end(), {'A', 'l', 'i', 'c', 'e'});
    v1.insert(v1.end(), {1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
    std::uint8_t card[card_max];
    Card old = paired;
    old.node = 0;
    const auto cn = encode(old, card, sizeof card);
    v1.push_back(a.type);
    v1.insert(v1.end(), a.bytes.begin(), a.bytes.end());
    v1.push_back(0);
    v1.push_back(static_cast<std::uint8_t>(cn));
    v1.insert(v1.end(), card, card + cn);
    const auto crc = crc32(v1.data(), v1.size());
    for (unsigned i = 0; i < 4; ++i)
        v1.push_back(static_cast<std::uint8_t>(crc >> (8 * i)));
    Saved old_back{};
    CHECK(decode(v1.data(), v1.size(), old_back) == Load::ok);
    CHECK(old_back.bluetooth && !old_back.setup_done && old_back.lora &&
          old_back.channel.public_key());
    CHECK(old_back.book.size() == 1 && old_back.book.at(0)->via == Via::automatic);
    // Card node extension: older cards decode with node 0; new cards keep it.
    std::uint8_t cb[card_max];
    const auto cl = encode(paired, cb, sizeof cb);
    auto dc = decode_card(cb, cl);
    CHECK(dc && dc->node == 0x55667788);
}

// ---- simulated devices ------------------------------------------------------
struct QuietLink final : Link {
    std::uint32_t seed;
    explicit QuietLink(std::uint32_t s) : seed(s) {}
    bool start() noexcept override { return false; }
    void stop() noexcept override {}
    bool publish(const Card&) noexcept override { return true; }
    bool trust(const Address*, std::size_t) noexcept override { return true; }
    bool discover(bool) noexcept override { return false; }
    bool pair(const Address&) noexcept override { return false; }
    bool confirm(const Address&, bool) noexcept override { return false; }
    bool send(const Address&, const Frame&, std::uint32_t) noexcept override { return false; }
    bool forget(const Address&) noexcept override { return true; }
    bool poll(Event&) noexcept override { return false; }
    bool random(std::uint8_t* out, std::size_t n) noexcept override {
        for (std::size_t i = 0; i < n; ++i) {
            seed = seed * 1103515245u + 12345u;
            out[i] = static_cast<std::uint8_t>(seed >> 16);
        }
        return true;
    }
};
// Like the device: no true random numbers until Bluetooth is running.
struct ColdLink final : Link {
    bool on{}, told{};
    unsigned starts{};
    bool start() noexcept override {
        ++starts;
        on = true;
        return true;
    }
    void stop() noexcept override { on = false; }
    bool publish(const Card&) noexcept override { return true; }
    bool trust(const Address*, std::size_t) noexcept override { return true; }
    bool discover(bool) noexcept override { return false; }
    bool pair(const Address&) noexcept override { return false; }
    bool confirm(const Address&, bool) noexcept override { return false; }
    bool send(const Address&, const Frame&, std::uint32_t) noexcept override { return false; }
    bool forget(const Address&) noexcept override { return true; }
    bool poll(Event& e) noexcept override {
        if (!on || told) return false;
        told = true;
        e = Event{};
        e.kind = EventKind::started;
        e.peer.bytes = {0x10, 0x3f, 0x11, 0x22, 0x33, 0x44};
        return true;
    }
    bool random(std::uint8_t* out, std::size_t n) noexcept override {
        if (!on) return false;
        for (std::size_t i = 0; i < n; ++i)
            out[i] = static_cast<std::uint8_t>(0x5a + i * 7);
        return true;
    }
};
struct MemStore final : Store {
    std::vector<std::uint8_t> bytes;
    StoreRead load(Saved& out) noexcept override {
        if (bytes.empty()) return StoreRead::empty;
        return decode(bytes.data(), bytes.size(), out) == Load::ok ? StoreRead::ok
                                                                   : StoreRead::corrupt;
    }
    bool save(const Saved& s) noexcept override {
        bytes.assign(saved_max, 0);
        const auto n = encode(s, bytes.data(), bytes.size());
        bytes.resize(n);
        return n > 0;
    }
    // v0.1.222: the Meshtastic private key, beside the record.
    bool has_secret{};
    std::array<std::uint8_t, 32> secret{};
    unsigned secret_saves{};
    bool load_secret(std::array<std::uint8_t, 32>& out) noexcept override {
        if (has_secret) out = secret;
        return has_secret;
    }
    bool save_secret(const std::array<std::uint8_t, 32>& key) noexcept override {
        secret = key;
        has_secret = true;
        ++secret_saves;
        return true;
    }
    // v0.1.223: named records ("meshpeers").
    std::map<std::string, std::vector<std::uint8_t>> blobs;
    bool load_blob(const char* name, std::uint8_t* out, std::size_t& size) noexcept override {
        const auto it = blobs.find(name);
        if (it == blobs.end() || it->second.size() > size) return false;
        std::copy(it->second.begin(), it->second.end(), out);
        size = it->second.size();
        return true;
    }
    bool save_blob(const char* name, const std::uint8_t* data, std::size_t size) noexcept override {
        blobs[name].assign(data, data + size);
        return true;
    }
};
struct Air;
struct Radio final : mesh::LoRaRadio {
    Air* air{};
    mtm::LoRaParams p{};
    bool on{};
    bool wide{true};  // false models an SX1262 (no 2.4 GHz)
    bool no_turbo{};  // an LR1121: no 1625 kHz
    int done{};
    std::vector<Frame> inbox;
    bool configure(const mtm::LoRaParams& lp) noexcept override {
        p = lp;
        on = true;
        return true;
    }
    bool transmit(const std::uint8_t* d, std::size_t n) noexcept override;
    bool channel_busy() noexcept override { return false; }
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
    void sleep() noexcept override { on = false; }
    std::int8_t max_power_dbm(bool) const noexcept override { return 22; }
    bool can(const mesh::meshtastic::LoRaParams& lp) const noexcept override {
        return (wide || !lp.wide) && lp.bandwidth_hz != 15600 &&
               !(no_turbo && lp.bandwidth_hz == 1625000);
    }
};
struct Air {
    std::vector<Radio*> radios;
};
bool Radio::transmit(const std::uint8_t* d, std::size_t n) noexcept {
    if (!on) return false;
    ++done;
    for (auto* r : air->radios)
        if (r != this && r->on && r->p.frequency_hz == p.frequency_hz) {
            Frame f{};
            std::memcpy(f.data.data(), d, n);
            f.size = n;
            r->inbox.push_back(f);
        }
    return true;
}
struct Tag final : Nfc {
    std::vector<std::uint8_t> area;  // the "physical" tag held to the reader
    std::size_t capacity{496};
    bool present{}, reading{}, writing{}, started{};
    std::vector<std::uint8_t> pending;
    bool start_read() noexcept override {
        reading = started = true;
        return true;
    }
    bool start_write(const std::uint8_t* a, std::size_t n) noexcept override {
        pending.assign(a, a + n);
        writing = started = true;
        return true;
    }
    Result poll(std::uint8_t* out, std::size_t cap, std::size_t& size) noexcept override {
        if (!present) return Result::pending;
        if (reading) {
            reading = false;
            size = std::min(cap, area.size());
            std::memcpy(out, area.data(), size);
            return Result::read;
        }
        if (writing) {
            writing = false;
            if (pending.size() > capacity) return Result::too_small;
            area = pending;
            return Result::written;
        }
        return Result::pending;
    }
    void stop() noexcept override { reading = writing = started = false; }
};

struct Device {
    QuietLink link;
    MemStore store;
    Radio radio;
    mesh::Node node{radio};
    Tag tag;
    App app;
    // `other` replaces the device's own store (v0.1.236: an identity store).
    Device(std::uint32_t seed, Air& air, Store* other = nullptr)
        : link(seed),
          app(link, other ? *other : static_cast<Store&>(store), Model::pager, Version{0, 1, 215},
              pager_keys) {
        radio.air = &air;
        air.radios.push_back(&radio);
        app.attach_lora(&node);
        app.attach_nfc(&tag);
        app.set_first_run_setup(true);
        app.set_rows(13);
    }
    std::string screen() const {
        App::Rows rows{};
        app.draw(rows);
        std::string s;
        for (const auto& r : rows)
            s += std::string(r.data()) + "\n";
        return s;
    }
    void type(const char* text, std::uint64_t now) {
        for (; *text; ++text)
            app.input(Key::character, *text, now);
    }
};

void tick(std::vector<Device*> ds, std::uint64_t& now, std::uint64_t ms) {
    for (std::uint64_t t = 0; t < ms; t += 50) {
        now += 50;
        for (auto* d : ds)
            d->app.service(now);
    }
}

bool has(const std::string& screen, const char* text) {
    return screen.find(text) != std::string::npos;
}

void setup(Device& d, const char* name, std::size_t region_down, std::uint64_t& now) {
    d.app.service(now);
    d.app.show();
    CHECK(d.app.view() == App::View::setup);
    CHECK(has(d.screen(), "Welcome to Meshable"));
    d.app.input(Key::select, 0, now);
    CHECK(has(d.screen(), "Your name"));
    for (int i = 0; i < 20; ++i)
        d.app.input(Key::erase, 0, now);
    d.type(name, now);
    d.app.input(Key::select, 0, now);
    CHECK(has(d.screen(), "Where are you?"));
    CHECK(has(d.screen(), "Not now (Bluetooth only)"));
    for (std::size_t i = 0; i < region_down; ++i)
        d.app.input(Key::down, 0, now);
    d.app.input(Key::select, 0, now);
    CHECK(has(d.screen(), "You are ready"));
    d.app.input(Key::select, 0, now);  // Start
    CHECK(d.app.view() == App::View::list);
    CHECK(d.app.state().setup_done && d.app.state().name.chars.data() == std::string(name));
}

// The chimes the app has asked for since the last call (v0.1.246).
std::vector<sound::Chime> chimes(App& app) {
    std::vector<sound::Chime> all;
    while (const auto c = app.take_chime())
        all.push_back(*c);
    return all;
}
using Chimes = std::vector<sound::Chime>;

void end_to_end() {
    Air air;
    Device a(11, air), b(22, air);
    std::uint64_t now = 1000;
    setup(a, "Alice", 1, now);  // first region in the list: US
    setup(b, "Bob", 1, now);
    tick({&a, &b}, now, 200);
    CHECK(a.app.lora_state() == App::Lora::on && b.app.lora_state() == App::Lora::on);
    CHECK(a.radio.p.frequency_hz == 906875000u);
    char badge[16];
    a.app.lora_badge(badge, sizeof badge);
    CHECK(std::string(badge) == "LORA ON");
    auto screen = a.screen();
    CHECK(has(screen, "Contacts") && has(screen, "LongFast") && has(screen, "My network and tags"));
    CHECK(has(screen, "LORA ON"));

    // Alice makes a tag (public channel: no key question).
    a.app.input(Key::down, 0, now);  // Pair
    a.app.input(Key::down, 0, now);  // My network
    a.app.input(Key::select, 0, now);
    CHECK(a.app.view() == App::View::network);
    screen = a.screen();
    CHECK(has(screen, "Channel: LongFast") && has(screen, "public") &&
          !has(screen, "Your Meshtastic ID: !"));
    // The lines that do not fit are read by going on past the last choice.
    for (int i = 0; i < 20; ++i)
        a.app.input(Key::down, 0, now);
    CHECK(has(a.screen(), "Your Meshtastic ID: !") && has(a.screen(), "Passed on for others: 0"));
    for (int i = 0; i < 20; ++i)
        a.app.input(Key::up, 0, now);
    CHECK(a.screen() == screen);
    a.app.input(Key::down, 0, now);  // Make a tag
    a.app.input(Key::select, 0, now);
    CHECK(a.app.tag_stage() == App::TagStage::writing && has(a.screen(), "Hold a blank NTAG tag"));
    a.tag.present = true;
    tick({&a, &b}, now, 100);
    CHECK(a.app.tag_stage() == App::TagStage::written && has(a.screen(), "Tag ready"));
    CHECK(!a.tag.area.empty() && a.tag.area.size() <= 144);
    a.app.input(Key::select, 0, now);
    a.app.input(Key::back, 0, now);

    // Bob joins with Alice's tag.
    b.tag.area = a.tag.area;
    b.app.input(Key::down, 0, now);
    b.app.input(Key::down, 0, now);
    b.app.input(Key::select, 0, now);  // My network
    b.app.input(Key::select, 0, now);  // Join with an NFC tag
    CHECK(b.app.tag_stage() == App::TagStage::reading && has(b.screen(), "Hold the tag flat"));
    tick({&a, &b}, now, 500);
    CHECK(b.app.tag_stage() == App::TagStage::reading);
    b.tag.present = true;
    tick({&a, &b}, now, 100);
    CHECK(b.app.tag_stage() == App::TagStage::offer);
    CHECK((chimes(b.app) == Chimes{sound::Chime::paired}));  // the tag was read
    screen = b.screen();
    CHECK(has(screen, "From Alice") && has(screen, "Network: LongFast") &&
          has(screen, "Public channel"));
    b.app.input(Key::character, 'y', now);
    CHECK(b.app.view() == App::View::list && b.app.state().book.size() == 1);
    const auto* alice = b.app.state().book.at(0);
    CHECK(alice->card.name.chars.data() == std::string("Alice") && !alice->paired());
    CHECK(alice->card.node == a.app.node_number());

    // Bob messages Alice: Auto picks Meshtastic (not paired). The cursor is
    // already on the new contact.
    CHECK(b.app.cursor() == 1);
    b.app.input(Key::select, 0, now);
    CHECK(b.app.view() == App::View::contact && has(b.screen(), "Send by: Auto"));
    b.app.input(Key::select, 0, now);  // Message
    b.type("hi Alice", now);
    b.app.input(Key::select, 0, now);
    tick({&a, &b}, now, 4000);
    // Alice gets a new contact for Bob (direct message from someone new).
    CHECK(a.app.state().book.size() == 1);
    const auto* bob = a.app.state().book.at(0);
    CHECK(bob->card.node == b.app.node_number());
    CHECK(a.app.unread() == 1);
    CHECK((chimes(a.app) == Chimes{sound::Chime::message}));
    bool delivered = false;
    for (std::size_t i = 0; i < b.app.chat().size(); ++i)
        if (b.app.chat().at(i)->status == Status::delivered) delivered = true;
    CHECK(delivered);
    // v0.1.222: Bob waited for Alice's key, so the message was private, and
    // his chat with her shows the lock.
    CHECK(a.node.pki() && b.node.pki() && b.node.knows_key(a.app.node_number()));
    CHECK(b.node.stats().pki_sent >= 1 && a.node.stats().pki_received >= 1);
    // v0.1.223: Bob saved Alice's key beside his record ("meshpeers": 1 | n | node | key).
    tick({&a, &b}, now, 100);
    {
        const auto& peers = b.store.blobs["meshpeers"];
        bool has_alice = false;
        for (std::size_t i = 2; i + 36 <= peers.size(); i += 36)
            has_alice =
                has_alice || mesh::meshtastic::get32(peers.data() + i) == a.app.node_number();
        CHECK(peers.size() >= 38 && peers[0] == 1 && has_alice);
    }
    ui::Page page{};
    b.app.draw(page);  // with markup: the title's icon is the lock
    CHECK(b.app.view() == App::View::chat &&
          std::string(page.title.text.data()).find(ui::ic::lock) != std::string::npos);
    // After Bob's node info arrives, Alice sees his chosen name.
    tick({&a, &b}, now, mesh::Node::first_info_ms + 12000);
    CHECK(std::string(a.app.state().book.at(0)->card.name.chars.data()) == "Bob");
    CHECK(a.app.state().book.at(0)->heard_on(Network::meshtastic));

    // Channel chat: Alice writes to everyone; Bob sees it with her name.
    a.app.hide();
    a.app.show();
    a.app.input(Key::up, 0, now);
    a.app.input(Key::up, 0, now);
    a.app.input(Key::up, 0, now);
    a.app.input(Key::up, 0, now);
    a.app.input(Key::select, 0, now);
    CHECK(a.app.view() == App::View::chat && has(a.screen(), "LongFast - everyone nearby"));
    CHECK(has(a.screen(), "Public: anyone nearby can read this"));
    a.type("hello all", now);
    a.app.input(Key::select, 0, now);
    tick({&a, &b}, now, 3000);
    bool channel_line = false;
    for (std::size_t i = 0; i < b.app.chat().size(); ++i) {
        const auto* e = b.app.chat().at(i);
        if (e->peer == App::everyone_id() &&
            std::string(e->text.chars.data()) == "Alice: hello all")
            channel_line = true;
    }
    CHECK(channel_line);
    // A channel is announced softly, a message to you is not.
    CHECK((chimes(b.app) == Chimes{sound::Chime::channel}) && chimes(a.app).empty());

    // Alice starts a private network and makes a tag with the key.
    a.app.input(Key::back, 0, now);
    a.app.input(Key::down, 0, now);
    a.app.input(Key::down, 0, now);
    a.app.input(Key::down, 0, now);
    a.app.input(Key::select, 0, now);  // My network
    CHECK(a.app.view() == App::View::network);
    a.app.input(Key::down, 0, now);
    a.app.input(Key::down, 0, now);
    a.app.input(Key::down, 0, now);  // Start a private network
    a.app.input(Key::select, 0, now);
    CHECK(has(a.screen(), "Start a private network?") &&
          has(a.screen(), "> Yes, for all Meshtastic devices"));
    a.app.input(Key::character, 'y', now);
    CHECK(!a.app.state().channel.public_key() && !a.app.state().channel.aead &&
          a.app.state().channel.name.chars.data() == std::string("Alice"));
    tick({&a, &b}, now, 200);
    // v0.1.247: it stays on the public channel's frequency instead of moving to
    // where its name says, so that people still there can be reached.
    CHECK(a.radio.p.frequency_hz == 906875000u && a.radio.p.slot == 20 &&
          a.app.state().settings.meshtastic.slot == 20);
    CHECK(a.app.match(*a.app.state().book.at(0), Network::meshtastic) == Match::same ||
          a.app.match(*a.app.state().book.at(0), Network::meshtastic) == Match::heard);
    CHECK(a.app.view() == App::View::list && a.app.cursor() == 1);  // on Bob, to invite him
    a.app.input(Key::down, 0, now);
    a.app.input(Key::down, 0, now);
    a.app.input(Key::select, 0, now);  // My network
    CHECK(a.app.view() == App::View::network);
    for (int i = 0; i < 3; ++i)
        a.app.input(Key::up, 0, now);
    a.app.input(Key::down, 0, now);  // Make a tag
    a.app.input(Key::select, 0, now);
    CHECK(a.app.tag_stage() == App::TagStage::key_choice &&
          has(a.screen(), "No, contact and band only"));
    // The default answer is "No": the key is shared only on purpose.
    a.tag.area.clear();
    a.app.input(Key::select, 0, now);
    tick({&a, &b}, now, 100);
    auto withheld = parse_join_url([&] {
        const std::uint8_t* msg = nullptr;
        std::size_t len = 0;
        static char url[300];
        type2_ndef(a.tag.area.data(), a.tag.area.size(), msg, len);
        ndef_first_uri(msg, len, url, sizeof url);
        return std::string_view(url);
    }());
    CHECK(withheld && withheld->key == Join::Key::withheld);
    a.app.input(Key::select, 0, now);  // done: back on "Make a tag"
    a.app.input(Key::select, 0, now);  // Make a tag again
    a.app.input(Key::up, 0, now);      // "Yes, include the key"
    a.app.input(Key::select, 0, now);
    tick({&a, &b}, now, 100);
    CHECK(has(a.screen(), "Holds your private key"));
    // Bob taps it and joins the private network.
    b.tag.area = a.tag.area;
    b.tag.present = true;
    CHECK(b.app.offer_join([&] {
        const std::uint8_t* msg = nullptr;
        std::size_t len = 0;
        static char url[300];
        type2_ndef(b.tag.area.data(), b.tag.area.size(), msg, len);
        ndef_first_uri(msg, len, url, sizeof url);
        return std::string_view(url);
    }()));
    CHECK(has(b.screen(), "Private network key included"));
    b.app.input(Key::select, 0, now);
    CHECK(b.app.state().channel == a.app.state().channel);
    tick({&a, &b}, now, 300);
    CHECK(a.radio.p.frequency_hz == b.radio.p.frequency_hz);
    // A private channel message reaches Bob; an outsider on LongFast hears nothing.
    Device c(33, air);
    setup(c, "Carol", 1, now);
    tick({&a, &b, &c}, now, 200);
    a.app.hide();
    a.app.show();
    a.app.input(Key::up, 0, now);
    a.app.input(Key::up, 0, now);
    a.app.input(Key::up, 0, now);
    a.app.input(Key::up, 0, now);
    a.app.input(Key::select, 0, now);
    a.type("secret", now);
    a.app.input(Key::select, 0, now);
    tick({&a, &b, &c}, now, 3000);
    bool bob_has = false, carol_has = false;
    for (std::size_t i = 0; i < b.app.chat().size(); ++i)
        if (std::string(b.app.chat().at(i)->text.chars.data()) == "Alice: secret") bob_has = true;
    for (std::size_t i = 0; i < c.app.chat().size(); ++i)
        if (std::string(c.app.chat().at(i)->text.chars.data()).find("secret") != std::string::npos)
            carol_has = true;
    CHECK(bob_has && !carol_has);
    // Saved state survives a restart.
    Device a2(11, air);
    a2.store.bytes = a.store.bytes;
    a2.app.service(now);
    CHECK(a2.app.state().setup_done && a2.app.state().channel == a.app.state().channel);
    CHECK(a2.app.state().book.size() == a.app.state().book.size());
}

void tag_failures() {
    Air air;
    Device d(44, air);
    std::uint64_t now = 1;
    setup(d, "Dee", 1, now);
    d.app.input(Key::down, 0, now);
    d.app.input(Key::down, 0, now);
    d.app.input(Key::select, 0, now);
    d.app.input(Key::select, 0, now);  // Join
    tick({&d}, now, App::tag_ms + 100);
    CHECK(d.app.tag_stage() == App::TagStage::failed && has(d.screen(), "No tag found"));
    CHECK(!d.tag.started);
    // A tag that is not a join tag.
    d.app.input(Key::select, 0, now);  // try again
    d.tag.area = {0x03, 0x00, 0xfe, 0x00};
    d.tag.present = true;
    tick({&d}, now, 100);
    CHECK(has(d.screen(), "not a Meshable join tag"));
    // Too small for the data.
    d.app.input(Key::back, 0, now);
    d.tag.capacity = 16;
    d.app.input(Key::down, 0, now);
    d.app.input(Key::select, 0, now);  // Make a tag
    tick({&d}, now, 100);
    CHECK(has(d.screen(), "too small"));
    // Leaving the screen stops the reader.
    d.tag.present = false;
    d.app.input(Key::select, 0, now);
    CHECK(d.tag.started);
    d.app.input(Key::back, 0, now);
    CHECK(!d.tag.started);
    // Setup without LoRa: "Not now" keeps the radio off.
    Device e(55, air);
    setup(e, "Eve", 0, now);
    tick({&e}, now, 100);
    CHECK(e.app.lora_state() == App::Lora::no_region && !e.radio.on);
    CHECK(!has(e.screen(), "# LongFast"));
}

// Opens the row that says `words`, wherever the menu puts it (v0.1.249; the
// steps used to be counted, and every new row moved them).
template <class D>
void open_row(D& d, const char* words, std::uint64_t now) {
    const std::string row = std::string("> ") + words;
    for (int i = 0; i < 40; ++i)
        d.app.input(Key::up, 0, now);
    for (int i = 0; i < 40 && !has(d.screen(), row.c_str()); ++i)
        d.app.input(Key::down, 0, now);
    CHECK(has(d.screen(), row.c_str()));
    d.app.input(Key::select, 0, now);
}

// A radio without 2.4 GHz (SX1262): the setup picker refuses the 2.4 GHz
// region with an explanation, and a sub-GHz region still works.
void narrow_radio() {
    Air air;
    Device d(66, air);
    d.radio.wide = false;
    std::uint64_t now = 1000;
    std::size_t wide_at = 0;
    for (std::size_t i = 0; i < meshtastic::regions.size(); ++i)
        if (mtm::radio_facts(meshtastic::regions[i].code) &&
            mtm::radio_facts(meshtastic::regions[i].code)->wide)
            wide_at = i + 1;
    CHECK(wide_at > 0);
    d.app.service(now);
    d.app.show();
    d.app.input(Key::select, 0, now);
    d.type("Sam", now);
    d.app.input(Key::select, 0, now);
    CHECK(has(d.screen(), "Where are you?"));
    for (std::size_t i = 0; i < wide_at; ++i)
        d.app.input(Key::down, 0, now);
    CHECK(has(d.screen(), "has no such band"));
    d.app.input(Key::select, 0, now);
    CHECK(has(d.screen(), "Where are you?") && !d.app.state().settings.meshtastic.set());
    for (std::size_t i = 0; i < wide_at - 1; ++i)
        d.app.input(Key::up, 0, now);  // first region: US
    CHECK(!has(d.screen(), "has no such band"));
    d.app.input(Key::select, 0, now);
    CHECK(has(d.screen(), "You are ready"));
    d.app.input(Key::select, 0, now);
    tick({&d}, now, 100);
    CHECK(d.radio.on && !d.radio.p.wide && d.app.lora_state() == App::Lora::on);

    // The same in the settings, and for a preset the radio cannot do (v0.1.250):
    // the 2 m amateur regions and the widest 2.4 GHz presets fit no chip here.
    d.radio.no_turbo = d.radio.wide = true;
    open_row(d, "My network", now);
    open_row(d, "Region and radio settings", now);
    open_row(d, "Meshtastic region", now);
    open_row(d, "ITU2_2M", now);
    CHECK(has(d.screen(), "not on this radio") && d.app.view() == App::View::pick);
    open_row(d, "LORA_24", now);
    CHECK(d.app.state().settings.meshtastic.region == 13);
    open_row(d, "Meshtastic preset", now);
    open_row(d, "Short Turbo", now);
    CHECK(has(d.screen(), "Not possible on this radio.") &&
          d.app.state().settings.meshtastic.preset == meshtastic::long_fast);
    open_row(d, "Short Fast", now);
    CHECK(d.app.state().settings.meshtastic.preset == meshtastic::short_fast);
}

// v0.1.218 regression: on a new device Bluetooth is off, so no device ID
// exists yet. The name typed in setup must be kept, and LoRa must start
// after setup (Bluetooth starts once to make the ID).
void cold_start_setup() {
    Air air;
    ColdLink link;
    MemStore store;
    Radio radio;
    radio.air = &air;
    air.radios.push_back(&radio);
    mesh::Node node{radio};
    App app(link, store, Model::pager, Version{0, 1, 218}, pager_keys);
    app.attach_lora(&node);
    app.set_first_run_setup(true);
    app.set_rows(13);
    std::uint64_t now = 1000;
    app.service(now);
    app.show();
    CHECK(app.view() == App::View::setup && !app.state().has_identity);
    app.input(Key::select, 0, now);
    for (const char* c = "Sam"; *c; ++c)
        app.input(Key::character, *c, now);
    app.input(Key::select, 0, now);
    CHECK(app.state().name.view() == "Sam");  // kept before any ID exists
    app.input(Key::down, 0, now);             // United States
    app.input(Key::select, 0, now);
    app.input(Key::select, 0, now);  // Start
    for (int i = 0; i < 20; ++i)
        app.service(now += 100);
    CHECK(link.starts == 1 && app.state().has_identity && app.state().name.view() == "Sam");
    CHECK(app.lora_state() == App::Lora::on && radio.on);
    // Turning Bluetooth off afterwards keeps the ID and LoRa.
    Saved reloaded{};
    REQUIRE(decode(store.bytes.data(), store.bytes.size(), reloaded) == Load::ok);
    CHECK(reloaded.has_identity && reloaded.name.view() == "Sam");
}

// v0.1.222: the Meshtastic key pair is made once from true random numbers,
// kept beside the record, and used again after a restart. A device updated
// from v0.1.221 (ID but no key) switches Bluetooth on just to make one.
void mesh_key() {
    Air air;
    ColdLink link;
    MemStore store;
    Radio radio;
    radio.air = &air;
    air.radios.push_back(&radio);
    mesh::Node node{radio};
    std::uint64_t now = 1000;
    {
        App app(link, store, Model::pager, Version{0, 1, 222}, pager_keys);
        app.attach_lora(&node);
        app.set_first_run_setup(true);
        app.set_rows(13);
        app.service(now);
        app.show();
        app.input(Key::select, 0, now);
        for (const char* c = "Kim"; *c; ++c)
            app.input(Key::character, *c, now);
        app.input(Key::select, 0, now);
        app.input(Key::down, 0, now);  // United States
        app.input(Key::select, 0, now);
        app.input(Key::select, 0, now);  // Start
        for (int i = 0; i < 20; ++i)
            app.service(now += 100);
        // One Bluetooth start made both the ID and the key.
        CHECK(link.starts == 1 && node.running() && node.pki());
        CHECK(store.has_secret && store.secret_saves == 1);
        CHECK(node.public_key() == mesh::x25519::public_key(store.secret));
        CHECK(store.secret[0] % 8 == 0 && (store.secret[31] & 0xc0) == 0x40);  // clamped
        // The key is not in the contacts record.
        CHECK(std::search(store.bytes.begin(), store.bytes.end(), store.secret.begin(),
                          store.secret.end()) == store.bytes.end());
        node.stop();
    }
    const auto public_key = mesh::x25519::public_key(store.secret);
    // Restart: the stored key, no Bluetooth needed.
    {
        ColdLink cold;
        Radio r2;
        r2.air = &air;
        mesh::Node n2{r2};
        App app(cold, store, Model::pager, Version{0, 1, 222}, pager_keys);
        app.attach_lora(&n2);
        for (int i = 0; i < 10; ++i)
            app.service(now += 100);
        CHECK(cold.starts == 0 && n2.running() && n2.pki() && n2.public_key() == public_key);
        CHECK(store.secret_saves == 1);
        n2.stop();
    }
    // Updated from v0.1.221: the record has an ID, there is no key yet, and
    // Bluetooth is off. It is switched on once for the key and off again.
    {
        MemStore old;
        old.bytes = store.bytes;
        Saved check{};
        REQUIRE(decode(old.bytes.data(), old.bytes.size(), check) == Load::ok && !check.bluetooth);
        ColdLink cold;
        Radio r3;
        r3.air = &air;
        mesh::Node n3{r3};
        App app(cold, old, Model::pager, Version{0, 1, 222}, pager_keys);
        app.attach_lora(&n3);
        app.service(now += 100);
        CHECK(n3.running() && !n3.pki());  // LoRa does not wait for the key
        for (int i = 0; i < 20; ++i)
            app.service(now += 100);
        CHECK(cold.starts == 1 && !cold.on && app.power() == App::Power::off);
        // (ColdLink's "random" bytes are a fixed sequence, so the key repeats.)
        CHECK(old.has_secret && old.secret_saves == 1 && n3.running() && n3.pki() &&
              n3.public_key() == mesh::x25519::public_key(old.secret));
        n3.stop();
    }
}

}  // namespace

// v0.1.221: "Help relay messages" in My network, saved and applied to the
// running node without restarting the radio. On by default since v0.1.248, as
// on every Meshtastic device.
void relay_option() {
    Air air;
    Device a(33, air);
    std::uint64_t now = 1000;
    setup(a, "Ann", 1, now);
    tick({&a}, now, 200);
    CHECK(a.app.lora_state() == App::Lora::on && a.node.relaying() && a.app.state().relay);
    CHECK(a.node.config().user.role == mesh::meshtastic::role_client);
    const auto freq = a.radio.p.frequency_hz;
    a.app.input(Key::down, 0, now);
    a.app.input(Key::down, 0, now);
    a.app.input(Key::select, 0, now);  // My network
    CHECK(a.app.view() == App::View::network);
    // Down to the row itself, wherever the menu puts it.
    for (int i = 0; i < 12 && !has(a.screen(), "> Help relay messages"); ++i)
        a.app.input(Key::down, 0, now);
    auto screen = a.screen();
    CHECK(has(screen, "> Help relay messages") && has(screen, "ON"));
    a.app.input(Key::select, 0, now);
    CHECK(!a.app.state().relay && has(a.screen(), "Relaying off") && has(a.screen(), "OFF"));
    tick({&a}, now, 100);
    CHECK(!a.node.relaying() && a.node.config().user.role == mesh::meshtastic::role_client_mute);
    a.app.input(Key::select, 0, now);
    CHECK(a.app.state().relay);
    CHECK(has(a.screen(), "Relaying: messages you hear"));
    tick({&a}, now, 100);
    CHECK(a.node.relaying() && a.node.running() && a.radio.p.frequency_hz == freq);
    CHECK(a.node.config().user.role == mesh::meshtastic::role_client);
    a.app.input(Key::select, 0, now);
    CHECK(!a.app.state().relay && has(a.screen(), "Relaying off"));
    tick({&a}, now, 100);
    CHECK(!a.node.relaying() && a.node.running());
    // Saved: a restart keeps the choice.
    Saved loaded{};
    CHECK(a.store.load(loaded) == StoreRead::ok && !loaded.relay);
}

// v0.1.232: two devices switch LoRa to MeshCore from the radio settings,
// find each other from adverts (contacts made automatically), message
// privately with acknowledgements, and talk on the Public channel; the
// MeshCore key rides in the card and the people heard are saved.
struct CoreDevice : Device {
    mesh::CoreNode core{radio};
    CoreDevice(std::uint32_t seed, Air& air, Store* other = nullptr) : Device(seed, air, other) {
        app.attach_meshcore(&core);
    }
};
void meshcore_end_to_end() {
    Air air;
    CoreDevice a(41, air), b(42, air);
    std::uint64_t now = 1000;
    setup(a, "Alice", 1, now);
    setup(b, "Bob", 1, now);
    tick({&a, &b}, now, 200);
    CHECK(a.node.running() && !a.core.running() && !a.app.use_meshcore());
    for (auto* d : {&a, &b}) {
        d->app.input(Key::down, 0, now);
        d->app.input(Key::down, 0, now);
        d->app.input(Key::select, 0, now);  // My network
        open_row(*d, "Region and radio settings", now);
        CHECK(d->app.view() == App::View::settings);
        auto screen = d->screen();
        CHECK(has(screen, "LoRa uses: Meshtastic") && has(screen, "MeshCore: Not set"));
        d->app.input(Key::down, 0, now);
        d->app.input(Key::down, 0, now);
        d->app.input(Key::select, 0, now);  // MeshCore
        CHECK(d->app.view() == App::View::pick && has(d->screen(), "USA/Canada (Recommended)"));
        d->app.input(Key::down, 0, now);
        d->app.input(Key::select, 0, now);
        CHECK(d->app.view() == App::View::settings && d->app.use_meshcore());
        CHECK(has(d->screen(), "LoRa uses: MeshCore"));
    }
    tick({&a, &b}, now, 300);
    CHECK(a.core.running() && !a.node.running() && b.core.running());
    CHECK(a.radio.p.frequency_hz == 910525000u && a.radio.p.sync_word == 0x12 &&
          a.radio.p.preamble == 32);
    CHECK(a.app.lora_state() == App::Lora::on);
    CHECK(has(a.screen(), "LoRa on: MeshCore 910.525 MHz"));
    // The key is in the card the device shows paired contacts.
    CHECK(a.app.meshcore_key() != mesh::ed25519::PublicKey{});
    CHECK(a.app.meshcore_key() != b.app.meshcore_key());
    // Adverts within half a minute: each becomes the other's contact.
    tick({&a, &b}, now, 32000);
    REQUIRE(a.app.state().book.size() == 1 && b.app.state().book.size() == 1);
    const auto* bob = a.app.state().book.at(0);
    CHECK(std::string(bob->card.name.chars.data()) == "Bob" &&
          bob->card.meshcore_key == b.app.meshcore_key());
    CHECK(bob->card.id[0] == 'M' && bob->card.id[1] == 'C' && !bob->paired());
    CHECK(bob->heard_on(Network::meshcore));
    // People nearby (v0.1.233) lists Bob, already a contact, and opens him.
    a.app.input(Key::back, 0, now);
    a.app.input(Key::back, 0, now);
    a.app.hide();
    a.app.show();
    for (int i = 0; i < 8; ++i)
        a.app.input(Key::up, 0, now);
    for (int i = 0; i < 3; ++i)
        a.app.input(Key::down, 0, now);  // Everyone, Bob, Pair, My network
    a.app.input(Key::select, 0, now);
    REQUIRE(a.app.view() == App::View::network);
    open_row(a, "People nearby", now);
    REQUIRE(a.app.view() == App::View::nearby);
    CHECK(has(a.screen(), "Bob") && has(a.screen(), "MeshCore people you can message"));
    a.app.input(Key::down, 0, now);
    a.app.input(Key::select, 0, now);
    CHECK(a.app.view() == App::View::contact && a.app.state().book.size() == 1);
    // Announce sends an advert at once.
    a.app.input(Key::back, 0, now);
    for (int i = 0; i < 8; ++i)
        a.app.input(Key::up, 0, now);
    for (int i = 0; i < 3; ++i)
        a.app.input(Key::down, 0, now);
    a.app.input(Key::select, 0, now);
    open_row(a, "People nearby", now);
    const auto adverts = b.core.stats().adverts;
    a.app.input(Key::select, 0, now);
    CHECK(has(a.screen(), "Announced. MeshCore"));
    tick({&a, &b}, now, 2000);
    CHECK(b.core.stats().adverts == adverts + 1);
    // Alice messages Bob from her list (Everyone, then Bob).
    a.app.hide();
    a.app.show();
    a.app.input(Key::back, 0, now);
    a.app.input(Key::back, 0, now);
    for (int i = 0; i < 8; ++i)
        a.app.input(Key::up, 0, now);
    auto screen = a.screen();
    CHECK(has(screen, "Public") && has(screen, "Bob"));
    a.app.input(Key::down, 0, now);
    a.app.input(Key::select, 0, now);
    CHECK(a.app.view() == App::View::contact);
    CHECK(has(a.screen(), "Private: only they can read messages") &&
          has(a.screen(), "MeshCore ID"));
    a.app.input(Key::select, 0, now);  // Message
    a.type("hi Bob", now);
    a.app.input(Key::select, 0, now);
    tick({&a, &b}, now, 6000);
    CHECK(b.app.unread() == 1);
    CHECK((chimes(b.app) == Chimes{sound::Chime::message}));
    bool shown = false;
    for (std::size_t i = 0; i < b.app.chat().size(); ++i)
        shown = shown || std::string(b.app.chat().at(i)->text.chars.data()) == "hi Bob";
    CHECK(shown);
    bool delivered = false;
    for (std::size_t i = 0; i < a.app.chat().size(); ++i)
        delivered = delivered || a.app.chat().at(i)->status == Status::delivered;
    CHECK(delivered);
    CHECK(a.core.find(b.app.meshcore_key()) && a.core.find(b.app.meshcore_key())->route_known());
    // Public channel: Bob sees "Alice: ...".
    a.app.input(Key::back, 0, now);
    a.app.input(Key::back, 0, now);
    for (int i = 0; i < 8; ++i)
        a.app.input(Key::up, 0, now);
    a.app.input(Key::select, 0, now);
    CHECK(a.app.view() == App::View::chat && has(a.screen(), "Public - everyone nearby"));
    a.type("hello all", now);
    a.app.input(Key::select, 0, now);
    tick({&a, &b}, now, 3000);
    bool channel_line = false;
    for (std::size_t i = 0; i < b.app.chat().size(); ++i)
        channel_line = channel_line ||
                       std::string(b.app.chat().at(i)->text.chars.data()) == "Alice: hello all";
    CHECK(channel_line);
    CHECK((chimes(b.app) == Chimes{sound::Chime::channel}));
    // Saved: the choice in the record, the people heard and the clock in "corepeers".
    tick({&a, &b}, now, 31000);
    Saved loaded{};
    CHECK(a.store.load(loaded) == StoreRead::ok && loaded.meshcore);
    const auto& blob = a.store.blobs["corepeers"];
    CHECK(blob.size() > 9 && blob[0] == 'M' && blob[1] == 'C' && blob[2] == 'P');
    // Switching back to Meshtastic ("LoRa uses") stops MeshCore and starts
    // Meshtastic; the Meshtastic-only network items come back.
    a.app.input(Key::back, 0, now);
    a.app.input(Key::back, 0, now);
    for (int i = 0; i < 8; ++i)
        a.app.input(Key::up, 0, now);
    for (int i = 0; i < 3; ++i)
        a.app.input(Key::down, 0, now);
    a.app.input(Key::select, 0, now);  // My network
    REQUIRE(a.app.view() == App::View::network);
    screen = a.screen();
    CHECK(!has(screen, "Help relay messages") && has(screen, "MeshCore: 910.525 MHz"));
    open_row(a, "Region and radio settings", now);
    REQUIRE(a.app.view() == App::View::settings);
    for (int i = 0; i < 3; ++i)
        a.app.input(Key::down, 0, now);
    a.app.input(Key::select, 0, now);  // LoRa uses
    CHECK(!a.app.use_meshcore() && has(a.screen(), "LoRa uses: Meshtastic"));
    tick({&a}, now, 300);
    CHECK(a.node.running() && !a.core.running() && a.radio.p.sync_word == 0x2b);
    a.app.input(Key::back, 0, now);
    CHECK(has(a.screen(), "Help relay messages"));
}

// v0.1.244: MeshCore carries 160 bytes. A longer private message was refused
// by the radio side and retried for hours as "retrying"; a longer channel
// message lost its end and was shown as sent. The composer now stops at what
// the network carries, and a message written before the switch says why.
void meshcore_message_length() {
    Air air;
    CoreDevice a(61, air), b(62, air);
    std::uint64_t now = 1000;
    setup(a, "Alice", 1, now);
    setup(b, "Bob", 1, now);
    auto network = [&](CoreDevice& d, int row) {  // My network > My radio settings > row
        d.app.hide();
        d.app.show();
        for (int i = 0; i < 4; ++i)
            d.app.input(Key::back, 0, now);
        for (int i = 0; i < 9; ++i)
            d.app.input(Key::up, 0, now);
        const int people = static_cast<int>(d.app.state().book.size());
        for (int i = 0; i < 2 + people; ++i)
            d.app.input(Key::down, 0, now);
        d.app.input(Key::select, 0, now);
        REQUIRE(d.app.view() == App::View::network);
        open_row(d, "Region and radio settings", now);
        REQUIRE(d.app.view() == App::View::settings);
        for (int i = 0; i < row; ++i)
            d.app.input(Key::down, 0, now);
        d.app.input(Key::select, 0, now);
    };
    for (auto* d : {&a, &b}) {
        network(*d, 2);
        REQUIRE(d->app.view() == App::View::pick);
        d->app.input(Key::down, 0, now);
        d->app.input(Key::select, 0, now);
    }
    tick({&a, &b}, now, 33000);
    REQUIRE(a.core.running() && a.app.state().book.size() == 1);
    auto open = [&](int row) {  // 0 Public, 1 Bob
        a.app.hide();
        a.app.show();
        for (int i = 0; i < 4; ++i)
            a.app.input(Key::back, 0, now);
        for (int i = 0; i < 9; ++i)
            a.app.input(Key::up, 0, now);
        for (int i = 0; i < row; ++i)
            a.app.input(Key::down, 0, now);
        a.app.input(Key::select, 0, now);
        if (row) a.app.input(Key::select, 0, now);
        REQUIRE(a.app.view() == App::View::chat);
    };
    auto received = [&](const std::string& text) {
        for (std::size_t i = 0; i < b.app.chat().size(); ++i)
            if (std::string(b.app.chat().at(i)->text.chars.data()) == text) return true;
        return false;
    };
    // The Public channel: "Alice: " and the text share the 160 bytes.
    open(0);
    a.type(std::string(153, 'x').c_str(), now);
    CHECK(a.app.draft().size() == 153 && !has(a.screen(), "Longest message"));
    a.type("yz", now);
    CHECK(a.app.draft().size() == 153 && has(a.screen(), "Longest message here: 153"));
    a.app.input(Key::select, 0, now);
    tick({&a, &b}, now, 4000);
    CHECK(received("Alice: " + std::string(153, 'x')));  // nothing cut
    // A private message: all 160.
    open(1);
    a.type((std::string(159, 'p') + "q").c_str(), now);
    CHECK(a.app.draft().size() == 160);
    a.type("r", now);
    CHECK(a.app.draft().size() == 160 && has(a.screen(), "Longest message here: 160"));
    a.app.input(Key::select, 0, now);
    tick({&a, &b}, now, 9000);
    CHECK(received(std::string(159, 'p') + "q"));
    // Off MeshCore the limit is 200 again. What was written there and cannot
    // go over MeshCore fails at once, with the reason.
    network(a, 3);
    CHECK(!a.app.use_meshcore());
    tick({&a, &b}, now, 300);
    open(1);
    a.type(std::string(201, 'w').c_str(), now);
    CHECK(a.app.draft().size() == 200 && has(a.screen(), "Longest message here: 200"));
    a.app.input(Key::select, 0, now);
    a.type(std::string(170, 'v').c_str(), now);  // and one still being written
    network(a, 3);
    CHECK(a.app.use_meshcore());
    tick({&a, &b}, now, 40000);
    const Entry* last = nullptr;
    for (std::size_t i = 0; i < a.app.chat().size(); ++i)
        if (a.app.chat().at(i)->direction == Direction::outgoing) last = a.app.chat().at(i);
    REQUIRE(last && last->text.size() == 200);
    CHECK(last->status == Status::failed && last->failure == Failure::too_long);
    open(1);
    CHECK(has(a.screen(), "Not sent: too long for MeshCore."));
    REQUIRE(a.app.draft().size() == 170);
    {
        const auto count = a.app.chat().size();
        a.app.input(Key::select, 0, now);
        CHECK(a.app.chat().size() == count && has(a.screen(), "Longest message here: 160"));
    }
}

// v0.1.233: People nearby (My network) lists everyone the running network
// has heard; choosing one opens a chat-ready contact. Its first row
// announces this device now, at most once a minute.
void nearby_and_announce() {
    Air air;
    CoreDevice a(51, air), b(52, air);
    std::uint64_t now = 1000;
    setup(a, "Ann", 1, now);
    setup(b, "Ben", 1, now);
    tick({&a, &b}, now, mesh::Node::first_info_ms + 12000);  // node info both ways
    CHECK(a.app.state().book.size() == 0);
    a.app.hide();
    a.app.show();
    a.app.input(Key::down, 0, now);
    a.app.input(Key::down, 0, now);
    a.app.input(Key::select, 0, now);  // My network
    REQUIRE(a.app.view() == App::View::network);
    CHECK(has(a.screen(), "People nearby"));
    open_row(a, "People nearby", now);
    REQUIRE(a.app.view() == App::View::nearby);
    auto screen = a.screen();
    CHECK(has(screen, "People nearby") && has(screen, "Announce me now") && has(screen, "Ben"));
    CHECK(has(screen, "Meshtastic people you can message"));
    // Ben is not a contact yet: choosing him makes one with his node number.
    a.app.input(Key::down, 0, now);
    a.app.input(Key::select, 0, now);
    REQUIRE(a.app.view() == App::View::contact);
    REQUIRE(a.app.state().book.size() == 1);
    const auto* ben = a.app.state().book.at(0);
    CHECK(ben->card.node == b.app.node_number() && ben->card.id[0] == 'M' &&
          ben->card.id[1] == 'T');
    CHECK(std::string(ben->card.name.chars.data()) == "Ben" &&
          has(a.screen(), "Meshtastic node, not paired"));
    // Announce: once, then "a moment ago" within a minute, then again.
    a.app.input(Key::back, 0, now);
    for (int i = 0; i < 8; ++i)
        a.app.input(Key::up, 0, now);
    for (int i = 0; i < 3; ++i)
        a.app.input(Key::down, 0, now);  // Everyone, Ben, Pair, My network
    a.app.input(Key::select, 0, now);
    REQUIRE(a.app.view() == App::View::network);
    open_row(a, "People nearby", now);
    REQUIRE(a.app.view() == App::View::nearby);
    CHECK(has(a.screen(), "Ben"));
    const auto sent = b.node.stats().received;
    a.app.input(Key::select, 0, now);  // Announce me now
    CHECK(has(a.screen(), "Announced."));
    tick({&a, &b}, now, 2000);
    CHECK(b.node.stats().received > sent);
    a.app.input(Key::select, 0, now);
    CHECK(has(a.screen(), "a moment ago"));
    tick({&a, &b}, now, 61000);
    a.app.input(Key::select, 0, now);
    CHECK(has(a.screen(), "Announced."));
}

// v0.1.249: names of people heard who are not contacts survive a restart. The
// record is written after a minute, then every ten minutes at most, and a
// damaged one is ignored.
void names_survive_a_restart() {
    Air air;
    Device a(53, air), b(54, air);
    std::uint64_t now = 1000;
    setup(a, "Ann", 1, now);
    setup(b, "Ben", 1, now);
    tick({&a, &b}, now, mesh::Node::first_info_ms + 12000);
    auto& names = a.store.blobs["meshnames"];
    CHECK(names.empty());
    tick({&a, &b}, now, 60000);
    REQUIRE(names.size() == 2 + 4 + 1 + 3);
    CHECK(names[0] == 1 && names[1] == 1 && names[6] == 3 && names[7] == 'B');
    CHECK(mesh::meshtastic::get32(names.data() + 2) == b.app.node_number());

    // Someone else comes by: kept, but not at once.
    const auto first = names;
    Device d(55, air);
    setup(d, "Benny", 1, now);
    tick({&a, &d}, now, 120000);
    CHECK(names == first);
    tick({&a, &d}, now, 600000);
    REQUIRE(names.size() == first.size() + 4 + 1 + 5);

    const auto shows = [&](const std::vector<std::uint8_t>& record, const char* words) {
        Air quiet;
        Device c(53, quiet);
        c.store = a.store;
        c.store.blobs["meshnames"] = record;
        c.app.show();
        tick({&c}, now, 300);
        c.app.input(Key::down, 0, now);
        c.app.input(Key::down, 0, now);
        c.app.input(Key::select, 0, now);
        open_row(c, "People nearby", now);
        return has(c.screen(), words);
    };
    CHECK(shows(names, "Benny") && shows(names, "earlier"));
    CHECK(!shows({}, "Benny"));
    for (std::size_t n = 0; n < names.size(); ++n)  // cut short
        CHECK(!shows({names.begin(), names.begin() + static_cast<std::ptrdiff_t>(n)}, "Benny"));
    auto bad = names;
    bad[0] = 2;
    CHECK(!shows(bad, "Benny"));
    bad = names;
    bad[first.size() + 4] = 21;  // longer than a name can be
    CHECK(!shows(bad, "Benny"));
    bad = names;
    bad[first.size() + 6] = 1;  // a control character
    CHECK(!shows(bad, "Benny"));
    bad = names;
    std::fill_n(bad.begin() + static_cast<std::ptrdiff_t>(first.size()), 4,
                std::uint8_t{0});  // node 0
    CHECK(!shows(bad, "Benny"));
    // More entries than places: the first sixteen, and no overrun.
    bad = {1, 20};
    for (std::uint8_t i = 1; i <= 16; ++i)
        bad.insert(bad.end(), {i, 0, 0, 1, 2, 'N', static_cast<std::uint8_t>('a' + i)});
    CHECK(shows(bad, "Nb"));
}

// v0.1.234: join a hashtag channel from My network, talk on it, leave it.
void hashtag_channel_app() {
    Air air;
    CoreDevice a(61, air), b(62, air);
    std::uint64_t now = 1000;
    for (auto* d : {&a, &b}) {
        setup(*d, d == &a ? "Ann" : "Ben", 1, now);
        d->app.input(Key::down, 0, now);
        d->app.input(Key::down, 0, now);
        d->app.input(Key::select, 0, now);  // My network
        open_row(*d, "Region and radio settings", now);
        d->app.input(Key::down, 0, now);
        d->app.input(Key::down, 0, now);
        d->app.input(Key::select, 0, now);  // MeshCore
        d->app.input(Key::down, 0, now);
        d->app.input(Key::select, 0, now);  // USA/Canada
        REQUIRE(d->app.use_meshcore());
        d->app.input(Key::back, 0, now);  // My network
        tick({&a, &b}, now, 300);
        REQUIRE(d->app.view() == App::View::network);
        open_row(*d, "MeshCore channels", now);
        REQUIRE(d->app.view() == App::View::channels);
        CHECK(has(d->screen(), "Public (always on)"));
        d->app.input(Key::select, 0, now);
        CHECK(has(d->screen(), "Type a channel name first."));
        d->type("te$st", now);  // "$" is not allowed in a name
        CHECK(has(d->screen(), "Join #test_"));
        d->app.input(Key::select, 0, now);
        CHECK(has(d->screen(), "Joined #test."));
        d->type("test", now);
        d->app.input(Key::select, 0, now);
        CHECK(has(d->screen(), "Already joined."));
        for (int i = 0; i < 4; ++i)
            d->app.input(Key::erase, 0, now);
    }
    // #test is in the list after Public; Ann writes there, Ben reads it there.
    a.app.input(Key::back, 0, now);
    a.app.input(Key::back, 0, now);
    for (int i = 0; i < 8; ++i)
        a.app.input(Key::up, 0, now);
    auto screen = a.screen();
    CHECK(has(screen, "Public") && has(screen, "#test"));
    a.app.input(Key::down, 0, now);
    a.app.input(Key::select, 0, now);
    REQUIRE(a.app.view() == App::View::chat);
    CHECK(has(a.screen(), "#test - topic channel") &&
          has(a.screen(), "Anyone who knows the name can read"));
    a.type("hello topic", now);
    a.app.input(Key::select, 0, now);
    tick({&a, &b}, now, 3000);
    bool topic = false;
    for (std::size_t i = 0; i < b.app.chat().size(); ++i) {
        const auto* e = b.app.chat().at(i);
        if (std::string(e->text.chars.data()) == "Ann: hello topic") {
            topic = true;
            CHECK(e->peer != App::everyone_id());
        }
    }
    CHECK(topic);
    // Saved by name (keys come from the names).
    const auto& blob = a.store.blobs["corechans"];
    REQUIRE(blob.size() > 4);
    CHECK(blob[0] == 'M' && blob[1] == 'C' && blob[2] == 'H' && blob[4] == 5 && blob[5] == '#');
    // Leave: gone from the list and from the channel screen.
    open_row(b, "#test ", now);
    CHECK(has(b.screen(), "Left #test."));
    b.app.input(Key::back, 0, now);
    b.app.input(Key::back, 0, now);
    CHECK(!has(b.screen(), "#test"));
}

// v0.1.235: everything slow on a worker that finishes only when drained,
// as the device's background task does. MeshCore waits for its identity,
// Meshtastic for its public key; messages still arrive and are delivered.
struct DeferredWorker final : mesh::Worker {
    std::vector<mesh::Job*> queue;
    bool submit(mesh::Job& job) noexcept override {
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
struct SlowDevice : CoreDevice {
    SlowDevice(std::uint32_t seed, Air& air, DeferredWorker& w) : CoreDevice(seed, air) {
        app.attach_worker(w);
        node.attach_worker(w);
        core.attach_worker(w);
    }
};
void slow_worker_app() {
    Air air;
    DeferredWorker w;
    SlowDevice a(71, air, w), b(72, air, w);
    std::uint64_t now = 1000;
    setup(a, "Ann", 1, now);
    setup(b, "Ben", 1, now);
    tick({&a, &b}, now, 300);
    CHECK(!a.node.running() && !w.queue.empty());  // the Meshtastic public key comes first
    w.drain();
    tick({&a, &b}, now, 300);
    CHECK(a.node.running() && b.node.running());
    // Switch both to MeshCore: nothing starts until the identity is made.
    for (auto* d : {&a, &b}) {
        d->app.input(Key::down, 0, now);
        d->app.input(Key::down, 0, now);
        d->app.input(Key::select, 0, now);
        open_row(*d, "Region and radio settings", now);
        d->app.input(Key::down, 0, now);
        d->app.input(Key::down, 0, now);
        d->app.input(Key::select, 0, now);
        d->app.input(Key::down, 0, now);
        d->app.input(Key::select, 0, now);
        REQUIRE(d->app.use_meshcore());
    }
    tick({&a, &b}, now, 300);
    CHECK(!a.core.running() && !a.node.running());
    CHECK(a.app.meshcore_key() == mesh::ed25519::PublicKey{});
    for (int i = 0; i < 80; ++i) {  // 40 s, the worker finishing every half second
        tick({&a, &b}, now, 500);
        w.drain();
    }
    CHECK(a.core.running() && b.core.running());
    CHECK(a.app.meshcore_key() != mesh::ed25519::PublicKey{});
    REQUIRE(a.app.state().book.size() == 1 && b.app.state().book.size() == 1);
    a.app.input(Key::back, 0, now);
    a.app.input(Key::back, 0, now);
    a.app.hide();
    a.app.show();
    for (int i = 0; i < 8; ++i)
        a.app.input(Key::up, 0, now);
    a.app.input(Key::down, 0, now);  // Ben
    a.app.input(Key::select, 0, now);
    REQUIRE(a.app.view() == App::View::contact);
    a.app.input(Key::select, 0, now);  // Message
    a.type("over the worker", now);
    a.app.input(Key::select, 0, now);
    for (int i = 0; i < 20; ++i) {
        tick({&a, &b}, now, 500);
        w.drain();
    }
    bool shown = false, delivered = false;
    for (std::size_t i = 0; i < b.app.chat().size(); ++i)
        shown = shown || std::string(b.app.chat().at(i)->text.chars.data()) == "over the worker";
    for (std::size_t i = 0; i < a.app.chat().size(); ++i)
        delivered = delivered || a.app.chat().at(i)->status == Status::delivered;
    CHECK(shown && delivered);
}

// ---- SD-card identities (v0.1.236) ------------------------------------------
// The card's identity is complete (name, ID, keys, settings, channels) and
// comes back whole; without a card the base identity is used, untouched.
struct CardParts {
    MemStore base;
    IdentityStore ids{base};
};
struct CardDevice : CardParts, CoreDevice {
    CardDevice(std::uint32_t seed, Air& air) : CardParts(), CoreDevice(seed, air, &ids) {}
};
void to_meshcore(Device& d, std::uint64_t& now) {
    d.app.input(Key::down, 0, now);
    d.app.input(Key::down, 0, now);
    d.app.input(Key::select, 0, now);  // My network
    open_row(d, "Region and radio settings", now);
    d.app.input(Key::down, 0, now);
    d.app.input(Key::down, 0, now);
    d.app.input(Key::select, 0, now);  // MeshCore
    d.app.input(Key::down, 0, now);
    d.app.input(Key::select, 0, now);  // USA/Canada
}
void sd_identities() {
    using CardRead = IdentityStore::CardRead;
    Air air;
    CardDevice a(81, air);
    std::uint64_t now = 1000;
    // No card: the base identity, on Meshtastic.
    setup(a, "Base", 1, now);
    tick({&a}, now, 300);
    CHECK(a.node.running() && a.ids.identity() == Identity::device);
    const auto base_id = a.app.state().id;
    const auto base_key = a.node.public_key();
    CHECK(!a.base.bytes.empty() && a.base.has_secret);
    // A blank card goes in: a new identity, with first-run setup, radios off.
    a.ids.card_in(CardRead::empty, nullptr, 0, 0);
    tick({&a}, now, 100);
    CHECK(a.ids.identity() == Identity::card && !a.node.running());
    CHECK(a.app.view() == App::View::setup && has(a.screen(), "Welcome to Meshable"));
    setup(a, "Card", 1, now);
    const auto card_id = a.app.state().id;
    CHECK(card_id != base_id);
    // The card's identity uses MeshCore and joins #walk.
    to_meshcore(a, now);
    REQUIRE(a.app.use_meshcore());
    a.app.input(Key::back, 0, now);
    tick({&a}, now, 300);
    open_row(a, "MeshCore channels", now);
    REQUIRE(a.app.view() == App::View::channels);
    a.type("walk", now);
    a.app.input(Key::select, 0, now);
    CHECK(has(a.screen(), "Joined #walk."));
    tick({&a}, now, 300);
    CHECK(a.core.running() && !a.node.running());
    const auto card_core = a.app.meshcore_key();
    CHECK(card_core != mesh::ed25519::PublicKey{});
    // Nothing of the card identity reached the base store.
    Saved base_saved{};
    REQUIRE(decode(a.base.bytes.data(), a.base.bytes.size(), base_saved) == Load::ok);
    CHECK(std::string(base_saved.name.chars.data()) == "Base" && !base_saved.meshcore &&
          base_saved.id == base_id);
    CHECK(a.base.blobs.find("corechans") == a.base.blobs.end());
    // The card service copies the identity out: generation 1.
    std::vector<std::uint8_t> file(identity_file::file_max);
    std::size_t n = 0;
    std::uint32_t serial = 0, gen = 0;
    REQUIRE(a.ids.take_write(file.data(), file.size(), n, serial, gen));
    CHECK(gen == 1 && !a.ids.dirty());
    a.ids.written(serial, gen, true);
    file.resize(n);
    // The card comes out: back to the base identity and its settings.
    a.ids.card_out();
    tick({&a}, now, 300);
    CHECK(a.ids.identity() == Identity::device);
    CHECK(std::string(a.app.state().name.chars.data()) == "Base" && a.app.state().id == base_id);
    CHECK(!a.app.use_meshcore() && a.node.running() && !a.core.running());
    CHECK(a.node.public_key() == base_key);
    CHECK(has(a.screen(), "SD card out: using the base identity."));
    CHECK(a.app.channel_count() == 0);
    // The card goes back in: the card identity returns whole.
    std::uint32_t g = 0;
    const std::uint8_t* payload = nullptr;
    std::size_t len = 0;
    REQUIRE(identity_file::check(file.data(), file.size(), g, payload, len) && g == 1);
    a.ids.card_in(CardRead::ok, payload, len, g);
    tick({&a}, now, 300);
    CHECK(a.ids.identity() == Identity::card && a.app.state().id == card_id);
    CHECK(std::string(a.app.state().name.chars.data()) == "Card");
    CHECK(a.app.use_meshcore() && a.core.running() && !a.node.running());
    CHECK(a.app.meshcore_key() == card_core && a.app.channel_count() == 1);
    CHECK(has(a.screen(), "Now using the identity on this SD card."));
    for (int i = 0; i < 40; ++i)
        a.app.input(Key::up, 0, now);
    for (int i = 0; i < 3; ++i)
        a.app.input(Key::down, 0, now);  // after Everyone and #walk
    a.app.input(Key::select, 0, now);    // My network
    open_row(a, "Region and radio settings", now);
    CHECK(a.app.view() == App::View::settings && has(a.screen(), "Identity: on this SD card"));
    a.app.input(Key::back, 0, now);
    a.app.input(Key::back, 0, now);
    // A damaged file: one flipped byte fails the check.
    auto bad = file;
    bad[identity_file::header + 2] ^= 1;
    CHECK(!identity_file::check(bad.data(), bad.size(), g, payload, len));
    // A card that cannot be read: the base identity, and the card is left alone.
    a.ids.card_out();
    tick({&a}, now, 300);
    a.ids.card_in(CardRead::unreadable, nullptr, 0, 0);
    tick({&a}, now, 100);
    CHECK(a.ids.identity() == Identity::card_unreadable && a.app.state().id == base_id &&
          !a.ids.dirty());
    CHECK(has(a.screen(), "Could not read the SD card identity."));
    std::vector<std::uint8_t> out(identity_file::file_max);
    std::size_t n2 = 0;
    CHECK(!a.ids.take_write(out.data(), out.size(), n2, serial, gen));
    // The switch waits while key work is out on the worker, then goes ahead.
    Air air2;
    DeferredWorker w;
    CardDevice b(83, air2);
    b.app.attach_worker(w);
    b.node.attach_worker(w);
    b.core.attach_worker(w);
    setup(b, "Slow", 1, now);
    tick({&b}, now, 300);
    REQUIRE(!w.queue.empty());  // the Meshtastic public key
    b.ids.card_in(CardRead::empty, nullptr, 0, 0);
    tick({&b}, now, 300);
    CHECK(b.ids.identity() == Identity::device && b.ids.identity_waiting());
    w.drain();
    tick({&b}, now, 100);
    CHECK(b.ids.identity() == Identity::card && b.app.view() == App::View::setup &&
          !b.node.running());
}

int main() {
    codec();
    protected_codec();
    links_and_tags();
    record_v2();
    end_to_end();
    tag_failures();
    narrow_radio();
    cold_start_setup();
    relay_option();
    mesh_key();
    meshcore_end_to_end();
    meshcore_message_length();
    nearby_and_announce();
    names_survive_a_restart();
    hashtag_channel_app();
    slow_worker_app();
    sd_identities();
    return meshable_test::summary("contacts_join");
}
