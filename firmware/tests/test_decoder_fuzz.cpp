// Deterministic mutation fuzzing of every decoder that reads bytes from the
// air, an NFC tag, a link or storage (v0.1.241). There is no libFuzzer
// runtime on the build hosts, so this is an in-tree fuzzer: real encodings
// are mutated with a fixed-seed generator (bit flips, byte changes, inserts,
// deletes, truncation, splices, boundary values) and fed to the decoders.
// Run under the asan and ubsan profiles it finds out-of-bounds reads and
// undefined behaviour; in every profile it checks properties that must hold
// for any input:
//  - an accepted record re-encodes, and decoding that gives the same record;
//  - a MeshCore packet that parses serializes back to the same bytes;
//  - pointers and lengths a decoder returns stay inside its input;
//  - both mesh nodes survive a stream of damaged frames and keep working.
// The same seed gives the same inputs on every host, so a failure replays.
#include "check.hpp"
#include "meshable/contacts/book.hpp"
#include "meshable/contacts/card.hpp"
#include "meshable/contacts/join.hpp"
#include "meshable/mesh/meshcore_node.hpp"
#include "meshable/mesh/node.hpp"
#include <cstring>
#include <deque>
#include <string>
#include <vector>

using namespace meshable;
using namespace meshable::mesh;
namespace mc = meshable::mesh::meshcore;
using Bytes = std::vector<std::uint8_t>;

namespace {
struct Rng {
    std::uint64_t s;
    std::uint64_t next() noexcept {
        s ^= s << 13;
        s ^= s >> 7;
        s ^= s << 17;
        return s;
    }
    std::size_t below(std::size_t n) noexcept {
        return n ? static_cast<std::size_t>(next() % n) : 0;
    }
};

// One to four mutations of a seed, chosen from the pool, capped at `cap` bytes.
Bytes mutate(Rng& r, const std::vector<Bytes>& pool, std::size_t cap) {
    Bytes b = pool[r.below(pool.size())];
    static constexpr std::uint8_t edge[] = {0x00, 0x01, 0x7f, 0x80, 0xff, 0xfe, 0x40, 0x20};
    const int rounds = 1 + static_cast<int>(r.below(4));
    for (int k = 0; k < rounds; ++k) {
        const std::size_t at = r.below(b.size() + 1);
        switch (r.below(8)) {
            case 0:  // bit flip
                if (!b.empty()) b[r.below(b.size())] ^= static_cast<std::uint8_t>(1u << r.below(8));
                break;
            case 1:  // random byte
                if (!b.empty()) b[r.below(b.size())] = static_cast<std::uint8_t>(r.next());
                break;
            case 2:  // boundary value
                if (!b.empty()) b[r.below(b.size())] = edge[r.below(sizeof edge)];
                break;
            case 3:  // insert
                b.insert(b.begin() + static_cast<std::ptrdiff_t>(at),
                         static_cast<std::uint8_t>(r.next()));
                break;
            case 4:  // delete
                if (at < b.size()) b.erase(b.begin() + static_cast<std::ptrdiff_t>(at));
                break;
            case 5:  // truncate
                b.resize(r.below(b.size() + 1));
                break;
            case 6: {  // splice the tail of another seed
                const Bytes& o = pool[r.below(pool.size())];
                const std::size_t from = r.below(o.size() + 1);
                b.resize(std::min(at, b.size()));
                b.insert(b.end(), o.begin() + static_cast<std::ptrdiff_t>(from), o.end());
                break;
            }
            default:  // a length byte off by one
                if (!b.empty()) {
                    auto& v = b[r.below(b.size())];
                    v = static_cast<std::uint8_t>(r.below(2) ? v + 1 : v - 1);
                }
                break;
        }
    }
    if (b.size() > cap) b.resize(cap);
    return b;
}

template <typename T>
bool inside(const T* p, std::size_t len, const void* base, std::size_t n) {
    const auto* b = static_cast<const std::uint8_t*>(base);
    const auto* q = reinterpret_cast<const std::uint8_t*>(p);
    return len == 0 || (q >= b && q + len <= b + n);
}

constexpr int rounds = 20000;

// ---- records: cards, message frames, join codes, the saved book ------------

contacts::Card card(std::uint8_t k) {
    contacts::Card c{};
    for (std::size_t i = 0; i < c.id.size(); ++i)
        c.id[i] = static_cast<std::uint8_t>(k * 31 + i + 1);
    c.model = k % 2 ? contacts::Model::pager : contacts::Model::tdeck_plus;
    c.firmware = {0, 1, 241};
    c.name.assign(k % 3 ? "Ana" : "Bertrand Lang");
    c.settings.meshtastic = {1, 0, static_cast<std::uint16_t>(k)};
    c.node = 0x10000000u + k;
    if (k % 2) c.meshcore_key[0] = c.meshcore_key[31] = 0x5a;
    return c;
}

void records() {
    Rng r{0x9e3779b97f4a7c15ull};
    std::vector<Bytes> cards, frames, joins, books;
    std::uint8_t buf[2048];
    for (std::uint8_t k = 0; k < 4; ++k) {
        const auto n = contacts::encode(card(k), buf, sizeof buf);
        REQUIRE(n > 0);
        cards.emplace_back(buf, buf + n);
        contacts::Frame f{};
        f.id = 0x0102030405060708ull * (k + 1);
        f.text.assign(k ? "hello there" : "ok");
        f.sender.meshtastic = {1, 0, k};
        const auto m = contacts::encode(f, buf, sizeof buf);
        REQUIRE(m > 0);
        frames.emplace_back(buf, buf + m);
        contacts::Join j{};
        j.meshtastic = {1, contacts::meshtastic::long_fast, static_cast<std::uint16_t>(k)};
        j.has_contact = k % 2;
        j.id = card(k).id;
        j.model = contacts::Model::pager;
        j.node = 0x20000000u + k;
        j.name.assign("Joiner");
        j.key = k % 2 ? contacts::Join::Key::withheld : contacts::Join::Key::public_key;
        const auto jn = contacts::encode(j, buf, sizeof buf);
        REQUIRE(jn > 0);
        joins.emplace_back(buf, buf + jn);
        contacts::Saved s{};
        s.has_identity = true;
        s.id = card(k).id;
        s.name.assign("Owner");
        s.setup_done = k > 0;
        s.relay = k == 2;
        s.meshcore = k == 3;
        for (std::uint8_t c = 0; c < k + 1; ++c) {
            contacts::Address a{};
            a.bytes[0] = static_cast<std::uint8_t>(c + 1);
            REQUIRE(s.book.put(a, card(static_cast<std::uint8_t>(c + 7))) ==
                    contacts::ContactBook::Put::added);
        }
        const auto bn = contacts::encode(s, buf, sizeof buf);
        REQUIRE(bn > 0);
        books.emplace_back(buf, buf + bn);
    }
    int accepted[4]{};
    for (int i = 0; i < rounds; ++i) {
        {
            const auto in = mutate(r, cards, 512);
            if (const auto c = contacts::decode_card(in.data(), in.size())) {
                ++accepted[0];
                const auto n = contacts::encode(*c, buf, sizeof buf);
                const auto again = n ? contacts::decode_card(buf, n) : std::nullopt;
                CHECK(again && *again == *c);
            }
        }
        {
            const auto in = mutate(r, frames, 512);
            if (const auto f = contacts::decode_frame(in.data(), in.size())) {
                ++accepted[1];
                CHECK(f->text.size() <= contacts::text_max);
                const auto n = contacts::encode(*f, buf, sizeof buf);
                const auto again = n ? contacts::decode_frame(buf, n) : std::nullopt;
                CHECK(again && again->id == f->id && again->text == f->text &&
                      again->sender == f->sender);
            }
        }
        {
            const auto in = mutate(r, joins, 256);
            if (const auto j = contacts::decode_join(in.data(), in.size())) {
                ++accepted[2];
                const auto n = contacts::encode(*j, buf, sizeof buf);
                const auto again = n ? contacts::decode_join(buf, n) : std::nullopt;
                CHECK(again && again->meshtastic == j->meshtastic && again->name == j->name &&
                      again->node == j->node && again->key == j->key);
            }
        }
        {
            const auto in = mutate(r, books, 2048);
            contacts::Saved s{};
            if (contacts::decode(in.data(), in.size(), s) == contacts::Load::ok) {
                ++accepted[3];
                CHECK(s.book.size() <= contacts::ContactBook::capacity);
                std::uint8_t b2[2048];
                const auto n = contacts::encode(s, buf, sizeof buf);
                contacts::Saved t{};
                CHECK(n && contacts::decode(buf, n, t) == contacts::Load::ok);
                const auto n2 = contacts::encode(t, b2, sizeof b2);
                CHECK(n2 == n && std::memcmp(buf, b2, n) == 0);  // decode/encode is a fixed point
            }
        }
    }
    // Each decoder accepted some mutants (the fuzz reached past the first check)
    // and refused others.
    for (const int a : accepted)
        CHECK(a > 20 && a < rounds);
}

// ---- NFC: NDEF messages, Type 2 tag memory, join links -----------------------

void nfc() {
    Rng r{0x2545f4914f6cdd1dull};
    std::vector<Bytes> ndefs, areas;
    std::vector<std::string> urls;
    std::uint8_t buf[600], area[600];
    for (const char* url : {"https://meshable.org/j#AQIDBAUG", "https://meshable.org/j#x",
                            "https://example.com/a/b?c=d"}) {
        const auto n = contacts::ndef_uri(url, buf, sizeof buf);
        REQUIRE(n > 0);
        ndefs.emplace_back(buf, buf + n);
        const auto a = contacts::type2_image(buf, n, area, sizeof area);
        REQUIRE(a > 0);
        areas.emplace_back(area, area + a);
        urls.emplace_back(url);
    }
    std::uint8_t ok[4]{};
    for (int i = 0; i < rounds; ++i) {
        const auto m = mutate(r, ndefs, 600);
        char out[300];
        std::memset(out, 0x55, sizeof out);
        const auto len = contacts::ndef_first_uri(m.data(), m.size(), out, sizeof out);
        CHECK(len < sizeof out);
        if (len) {
            ok[0] = 1;
            CHECK(std::strlen(out) == len);
        }
        const auto t = mutate(r, areas, 600);
        const std::uint8_t* msg = nullptr;
        std::size_t msg_len = 0;
        if (contacts::type2_ndef(t.data(), t.size(), msg, msg_len)) {
            ok[1] = 1;
            CHECK(inside(msg, msg_len, t.data(), t.size()));
        }
        std::uint8_t cc[4];
        for (auto& c : cc)
            c = static_cast<std::uint8_t>(r.next());
        CHECK(contacts::type2_capacity(cc) <= 255u * 8u);
        // Links: mutate the text of a URL.
        std::vector<Bytes> as_bytes;
        for (const auto& u : urls)
            as_bytes.emplace_back(u.begin(), u.end());
        const auto u = mutate(r, as_bytes, 400);
        const std::string s(u.begin(), u.end());
        if (contacts::parse_join_url(s)) ok[2] = 1;
    }
    CHECK(ok[0] && ok[1]);
}

// ---- Meshtastic: protobuf records and the whole receive path -----------------

struct FuzzRadio final : LoRaRadio {
    std::deque<Frame> inbox;
    std::vector<Bytes> sent;
    int done{};
    meshtastic::LoRaParams p{};
    bool configure(const meshtastic::LoRaParams& lp) noexcept override {
        p = lp;
        return true;
    }
    bool transmit(const std::uint8_t* d, std::size_t n) noexcept override {
        sent.emplace_back(d, d + n);
        ++done;
        return true;
    }
    bool channel_busy() noexcept override { return false; }
    Event poll(Frame& out) noexcept override {
        if (done) {
            --done;
            return Event::tx_done;
        }
        if (inbox.empty()) return Event::none;
        out = inbox.front();
        inbox.pop_front();
        return Event::received;
    }
    void sleep() noexcept override {}
    std::int8_t max_power_dbm(bool wide) const noexcept override { return wide ? 13 : 22; }
    void deliver(const Bytes& b) {
        Frame f{};
        f.size = std::min(b.size(), f.data.size());
        std::memcpy(f.data.data(), b.data(), f.size);
        f.rssi_dbm = -90;
        f.snr_db = 5;
        inbox.push_back(f);
    }
};

NodeConfig mt_config(std::uint32_t node, const char* name, std::uint8_t seed) {
    NodeConfig c{};
    c.settings = {1, contacts::meshtastic::long_fast, 0};
    c.node = node;
    meshtastic::node_id(node, c.user.id);
    c.user.long_name.assign(name);
    c.user.short_name.assign("fz01");
    c.user.hw_model = meshtastic::hw_t_lora_pager;
    c.user.role = meshtastic::role_client;
    c.relay = true;  // relaying exercises the rebroadcast path too
    c.pki = true;
    x25519::Key random{};
    for (std::size_t i = 0; i < random.size(); ++i)
        random[i] = static_cast<std::uint8_t>(seed + i * 7);
    c.private_key = x25519::private_key(random);
    return c;
}

template <typename N>
void run(N& n, std::uint64_t& now, int steps) {
    typename N::Event e;
    for (int i = 0; i < steps; ++i) {
        now += 100;
        n.service(now);
        while (n.poll(e)) {
        }
    }
}

void meshtastic_stack() {
    Rng r{0xd1b54a32d192ed03ull};
    FuzzRadio ra, rb;
    Node a{ra}, b{rb};
    std::uint64_t now = 1000;
    REQUIRE(a.start(mt_config(0x11223344, "Alpha", 3), now));
    REQUIRE(b.start(mt_config(0x55667788, "Bravo", 9), now));
    // Real traffic: announcements both ways (so the keys are known), then
    // channel and private text, acknowledgements and relays.
    a.announce_now();
    b.announce_now();
    for (int step = 0; step < 400; ++step) {
        if (step == 50) REQUIRE(a.send_text(meshtastic::broadcast, "to everyone", 101, 1));
        if (step == 120) REQUIRE(a.send_text(0x55667788, "just for you", 102, 2));
        if (step == 200) REQUIRE(b.send_text(0x11223344, "and back", 103, 3));
        const auto sa = ra.sent.size(), sb = rb.sent.size();
        run(a, now, 1);
        run(b, now, 1);
        for (auto k = sa; k < ra.sent.size(); ++k)
            rb.deliver(ra.sent[k]);
        for (auto k = sb; k < rb.sent.size(); ++k)
            ra.deliver(rb.sent[k]);
    }
    std::vector<Bytes> pool = ra.sent;
    pool.insert(pool.end(), rb.sent.begin(), rb.sent.end());
    REQUIRE(pool.size() >= 5);
    CHECK(b.stats().received > 0);

    // Decoders on their own: the frame and the protobufs inside it.
    const auto& cfg = b.config();
    std::vector<Bytes> plains;
    for (const auto& f : pool) {
        meshtastic::Parsed p;
        if (meshtastic::parse(f.data(), f.size(), cfg.channel, cfg.settings.preset, p))
            plains.emplace_back(p.plain.begin(),
                                p.plain.begin() + static_cast<std::ptrdiff_t>(p.plain_size));
    }
    REQUIRE(!plains.empty());
    int parsed = 0;
    for (int i = 0; i < rounds; ++i) {
        const auto f = mutate(r, pool, meshtastic::max_frame + 8);
        meshtastic::Parsed p;
        if (meshtastic::parse(f.data(), f.size(), cfg.channel, cfg.settings.preset, p)) {
            ++parsed;
            CHECK(p.plain_size <= p.plain.size());
            CHECK(inside(p.data.payload, p.data.payload_size, p.plain.data(), p.plain_size));
        }
        const auto d = mutate(r, plains, 300);
        if (const auto data = meshtastic::decode_data(d.data(), d.size())) {
            CHECK(inside(data->payload, data->payload_size, d.data(), d.size()));
            std::uint8_t out[400];
            CHECK(meshtastic::encode_data(*data, out, sizeof out) == meshtastic::data_size(*data));
            meshtastic::decode_user(data->payload, data->payload_size);
            meshtastic::decode_route(data->payload, data->payload_size);
            meshtastic::decode_routing_error(data->payload, data->payload_size);
        }
        meshtastic::decode_user(d.data(), d.size());
        if (const auto way = meshtastic::decode_route(d.data(), d.size())) {
            // What was read can be written, and reads the same.
            std::uint8_t out[meshtastic::route_bytes_max];
            const auto n = meshtastic::encode_route(*way, out, sizeof out);
            const auto again = meshtastic::decode_route(out, n);
            CHECK(again && again->there.nodes == way->there.nodes &&
                  again->back.signal == way->back.signal);
        }
        meshtastic::decode_routing_error(d.data(), d.size());
    }
    CHECK(parsed > 0);

    // The whole receive path: B hears a stream of damaged frames, then still
    // takes a real message from A.
    for (int i = 0; i < 3000; ++i) {
        rb.deliver(mutate(r, pool, meshtastic::max_frame + 8));
        if (i % 4 == 0) run(b, now, 1);
    }
    run(b, now, 300);
    const auto before = b.stats().received;
    const auto sent_before = ra.sent.size();
    REQUIRE(a.send_text(meshtastic::broadcast, "still here", 104, 4));
    bool heard = false;
    for (int step = 0; step < 300 && !heard; ++step) {
        run(a, now, 1);
        for (auto k = sent_before; k < ra.sent.size(); ++k)
            rb.deliver(ra.sent[k]);
        ra.sent.resize(std::min(ra.sent.size(), sent_before));
        now += 100;
        b.service(now);
        Node::Event e;
        while (b.poll(e))
            if (e.kind == Node::EventKind::text && e.text.view() == "still here") heard = true;
    }
    CHECK(heard && b.stats().received > before);
}

// ---- MeshCore: packets, adverts, stored peers, the receive path --------------

CoreConfig core_config(std::uint8_t seed, const char* name) {
    CoreConfig c{};
    c.settings = contacts::meshcore::presets[0].settings;
    ed25519::Seed s{};
    for (std::size_t i = 0; i < s.size(); ++i)
        s[i] = static_cast<std::uint8_t>(seed * 13 + i);
    ed25519::keypair(s, c.public_key, c.private_key);
    c.name.assign(name);
    c.clock = 1766000000u;
    return c;
}

void meshcore_stack() {
    Rng r{0xbf58476d1ce4e5b9ull};
    FuzzRadio ra, rb;
    CoreNode a{ra}, b{rb};
    std::uint64_t now = 1000;
    REQUIRE(a.start(core_config(1, "Alpha"), now));
    REQUIRE(b.start(core_config(2, "Bravo"), now));
    a.advertise();
    b.advertise();
    for (int step = 0; step < 600; ++step) {
        if (step == 100) REQUIRE(a.send_channel("public hello", 1));
        if (step == 200 && b.find(a.config().public_key))
            REQUIRE(b.send_text(a.config().public_key, "direct hello", 2));
        if (step == 350 && a.find(b.config().public_key))
            REQUIRE(a.send_text(b.config().public_key, "direct back", 3));
        const auto sa = ra.sent.size(), sb = rb.sent.size();
        run(a, now, 1);
        run(b, now, 1);
        for (auto k = sa; k < ra.sent.size(); ++k)
            rb.deliver(ra.sent[k]);
        for (auto k = sb; k < rb.sent.size(); ++k)
            ra.deliver(rb.sent[k]);
    }
    std::vector<Bytes> pool = ra.sent;
    pool.insert(pool.end(), rb.sent.begin(), rb.sent.end());
    REQUIRE(pool.size() >= 5);
    CHECK(a.find(b.config().public_key) && b.find(a.config().public_key));

    int parsed = 0, adverts = 0;
    for (const auto& f : pool) {  // the real traffic holds signed adverts
        mc::Packet p;
        mc::Advert ad;
        REQUIRE(mc::parse(f.data(), f.size(), p));
        if (mc::read_advert(p, ad)) ++adverts;
    }
    CHECK(adverts >= 2);
    for (int i = 0; i < rounds; ++i) {
        const auto f = mutate(r, pool, mc::max_frame + 8);
        mc::Packet p;
        if (mc::parse(f.data(), f.size(), p)) {
            ++parsed;
            std::uint8_t out[mc::max_frame];
            const auto n = mc::serialize(p, out, sizeof out);
            CHECK(n == f.size() && std::memcmp(out, f.data(), n) == 0);
            mc::Advert ad;
            if (i % 8 == 0) mc::read_advert(p, ad);  // signature checks are slow
        }
    }
    CHECK(parsed > rounds / 4);

    // Stored peers: what save() wrote, damaged. A refused record leaves the node working.
    std::uint8_t saved[4096];
    const auto sn = a.save(saved, sizeof saved);
    REQUIRE(sn > 0);
    const std::vector<Bytes> stored{Bytes(saved, saved + sn)};
    {
        CoreNode c{rb};
        REQUIRE(c.start(core_config(1, "Alpha"), now));
        CHECK(c.restore(saved, sn) && c.find(b.config().public_key));
        for (int i = 0; i < 4000; ++i) {
            const auto m = mutate(r, stored, sizeof saved);
            if (c.restore(m.data(), m.size())) {
                std::uint8_t again[4096];
                const auto n = c.save(again, sizeof again);
                CHECK(n > 0 && c.restore(again, n));
            }
        }
        c.stop();
    }

    // The receive path, then a real channel message still arrives.
    for (int i = 0; i < 3000; ++i) {
        rb.deliver(mutate(r, pool, mc::max_frame + 8));
        if (i % 4 == 0) run(b, now, 1);
    }
    run(b, now, 300);
    const auto sent_before = ra.sent.size();
    REQUIRE(a.send_channel("still here", 9));
    bool heard = false;
    for (int step = 0; step < 300 && !heard; ++step) {
        run(a, now, 1);
        for (auto k = sent_before; k < ra.sent.size(); ++k)
            rb.deliver(ra.sent[k]);
        ra.sent.resize(std::min(ra.sent.size(), sent_before));
        now += 100;
        b.service(now);
        CoreNode::Event e;
        while (b.poll(e))
            if (e.kind == CoreNode::EventKind::channel && e.text.view() == "Alpha: still here")
                heard = true;
    }
    CHECK(heard);
}
}  // namespace

int main() {
    records();
    nfc();
    meshtastic_stack();
    meshcore_stack();
    return meshable_test::summary("decoder_fuzz");
}
