// Passing packets on in a MeshCore network without a repeater (v0.1.248), on
// a channel where frames take time and collide. The rules are those of the
// companion firmware (Mesh::onRecvPacket, routeRecvPacket and
// forwardMultipartDirect, 0ec9083), see meshcore_node.hpp.
#include "check.hpp"
#include "mesh_air.hpp"
#include "meshable/mesh/meshcore_node.hpp"
#include <algorithm>
#include <memory>
#include <string>
#include <utility>

using namespace meshable::mesh;
using sim::MeshAir;
namespace mc = meshable::mesh::meshcore;
namespace settings = meshable::contacts::meshcore;

namespace {
using Kind = CoreNode::EventKind;
constexpr auto alone = settings::presets[1].settings;  // 918.000 MHz

struct Keys {
    ed25519::PublicKey pub{};
    ed25519::PrivateKey prv{};
};
Keys keys(std::uint8_t seed) {
    std::array<std::uint8_t, 32> s{};
    s.fill(seed);
    Keys k;
    ed25519::keypair(s, k.pub, k.prv);
    return k;
}

struct Core {
    MeshAir air;
    std::vector<Keys> key;
    std::vector<std::unique_ptr<CoreNode>> nodes;
    std::vector<std::vector<CoreNode::Event>> events;
    explicit Core(std::size_t n, bool relay = true,
                  const meshable::contacts::MeshCoreSettings& s = alone) {
        for (std::size_t i = 0; i < n; ++i) {
            key.push_back(keys(static_cast<std::uint8_t>(i + 1)));
            nodes.push_back(std::make_unique<CoreNode>(air.add()));
            CoreConfig c{};
            c.settings = s;
            c.public_key = key[i].pub;
            c.private_key = key[i].prv;
            c.name.assign(std::string(1, static_cast<char>('A' + i)));
            c.relay = relay;
            CHECK(nodes[i]->start(c, air.now));
        }
        events.resize(n);
        run(35000);  // each one's own first advert is out, heard by nobody
        quiet();
    }
    void line() {
        for (std::size_t i = 1; i < nodes.size(); ++i)
            air.link(i - 1, i);
    }
    void run(std::uint64_t ms) {
        for (std::uint64_t t = 0; t < ms; t += 10) {
            air.advance(10);
            for (std::size_t i = 0; i < nodes.size(); ++i) {
                nodes[i]->service(air.now);
                for (CoreNode::Event e{}; nodes[i]->poll(e);)
                    events[i].push_back(e);
            }
        }
    }
    std::size_t count(std::size_t node, Kind kind, std::uint32_t token = 0) const {
        return static_cast<std::size_t>(std::count_if(
            events[node].begin(), events[node].end(),
            [&](const auto& e) { return e.kind == kind && (!token || e.token == token); }));
    }
    void quiet() {
        for (auto& r : air.radios)
            r.sent.clear();
        for (auto& e : events)
            e.clear();
    }
    // One frame for one node only, and what it sends because of it.
    std::vector<mc::Packet> hand(const mc::Packet& p, std::size_t node = 0, std::uint64_t ms = 4000,
                                 int snr = 5) {
        LoRaRadio::Frame f{};
        f.size = mc::serialize(p, f.data.data(), f.data.size());
        CHECK(f.size);
        f.snr_db = static_cast<std::int8_t>(snr);
        auto& radio = air.radios[node];
        radio.sent.clear();
        radio.inbox.push_back(f);
        run(ms);
        std::vector<mc::Packet> out;
        for (const auto& s : radio.sent) {
            mc::Packet q{};
            if (mc::parse(s.data(), s.size(), q)) out.push_back(q);
        }
        return out;
    }
};

mc::Packet packet(std::uint8_t type, std::uint8_t route, std::vector<std::uint8_t> payload,
                  std::vector<std::uint8_t> path = {}, std::uint8_t hash_size = 1) {
    mc::Packet p{};
    p.set(type, route);
    std::copy(payload.begin(), payload.end(), p.payload.begin());
    p.payload_len = payload.size();
    std::copy(path.begin(), path.end(), p.path.begin());
    p.path_len =
        static_cast<std::uint8_t>((hash_size - 1u) << 6 | path.size() / std::size_t{hash_size});
    return p;
}
std::vector<std::uint8_t> path_of(const mc::Packet& p) {
    return {p.path.begin(),
            p.path.begin() + static_cast<std::ptrdiff_t>(mc::path_bytes(p.path_len))};
}
std::vector<std::uint8_t> payload_of(const mc::Packet& p) {
    return {p.payload.begin(), p.payload.begin() + static_cast<std::ptrdiff_t>(p.payload_len)};
}

// Four devices in a row, each hearing only its neighbours. They learn of each
// other, a private message and its confirmation cross the row, first flooded
// and then along the learned route, and so does a channel message.
void across_a_row() {
    Core m(4);
    m.line();
    for (int round = 0; round < 2; ++round)
        for (auto& n : m.nodes) {
            n->advertise();
            m.run(15000);
        }
    REQUIRE(m.nodes[0]->find(m.key[3].pub) && m.nodes[3]->find(m.key[0].pub));
    m.quiet();
    CHECK(m.nodes[0]->send_text(m.key[3].pub, "to the end", 1));
    m.run(20000);
    CHECK(m.count(3, Kind::text) == 1 && m.count(0, Kind::delivered, 1) == 1);
    CHECK(m.count(0, Kind::passed_on, 1) == 1);
    CHECK(m.count(1, Kind::text) == 0 && m.count(2, Kind::text) == 0);
    const auto* route = m.nodes[0]->find(m.key[3].pub);
    REQUIRE(route && route->route_known());
    CHECK(route->out_len == 2 && route->out[0] == m.key[1].pub[0] &&
          route->out[1] == m.key[2].pub[0]);
    m.quiet();
    CHECK(m.nodes[0]->send_text(m.key[3].pub, "straight there", 2));
    m.run(20000);
    CHECK(m.count(3, Kind::text) == 1 && m.count(0, Kind::delivered, 2) == 1);
    for (const auto& e : m.events[3])
        if (e.kind == Kind::text) CHECK(e.direct);
    // Each device between sent it once, and the confirmation once.
    CHECK(m.air.radios[1].sent.size() == 2 && m.air.radios[2].sent.size() == 2);
    m.quiet();
    CHECK(m.nodes[0]->send_channel(0, "hello all", 3));
    m.run(20000);
    for (std::size_t i = 1; i < 4; ++i)
        CHECK(m.count(i, Kind::channel) == 1);
    CHECK(m.count(0, Kind::passed_on, 3) == 1 && m.count(0, Kind::channel) == 0);
    CHECK(m.nodes[1]->stats().relayed > 0 && m.nodes[1]->stats().relays_skipped == 0);
}

// Everywhere else the repeaters do it, and so it is when the owner says no or
// the battery is low.
void only_where_allowed() {
    const auto flood = packet(mc::type_grp_txt, mc::route_flood, std::vector<std::uint8_t>(19, 7));
    using Settings = meshable::contacts::MeshCoreSettings;
    for (const auto& [s, yes] : {std::pair<Settings, bool>{alone, true},
                                 {{869495, 62500, 8, 8}, true},
                                 {{433000, 62500, 8, 8}, true},
                                 {settings::presets[0].settings, false},
                                 {{869525, 62500, 8, 8}, false},
                                 {{917999, 62500, 7, 5}, false}}) {
        if (!core_params(s)) {
            CHECK(!yes || s.frequency_khz == 433000);
            continue;
        }
        Core m(1, true, s);
        CHECK(m.nodes[0]->relaying() == yes && m.hand(flood).size() == (yes ? 1u : 0u));
    }
    Core m(1, false);
    CHECK(!m.nodes[0]->relaying() && m.hand(flood).empty());
    m.nodes[0]->set_relay(true);
    auto next = flood;
    next.payload[3] = 1;
    CHECK(m.hand(next).size() == 1);
    m.nodes[0]->hold_relay(true);
    next.payload[3] = 2;
    CHECK(!m.nodes[0]->relaying() && m.hand(next).empty());
    m.nodes[0]->hold_relay(false);
    next.payload[3] = 3;
    CHECK(m.hand(next).size() == 1);
    // Turned off, what still waits is dropped.
    next.payload[3] = 4;
    CHECK(m.hand(next, 0, 10).empty());
    m.nodes[0]->set_relay(false);
    m.run(5000);
    CHECK(m.air.radios[0].sent.empty());
}

void floods() {
    Core m(1);
    const auto me = m.key[0].pub;
    // What travels on, with our hash at the end of its path and the rest as it
    // came: transport codes too. Hashes of two and three bytes as well.
    for (const auto type :
         {mc::type_ack, mc::type_req, mc::type_response, mc::type_txt, mc::type_path,
          mc::type_anon_req, mc::type_grp_txt, mc::type_grp_data}) {
        const std::vector<std::uint8_t> body(37, type);
        auto out = m.hand(packet(type, mc::route_flood, body, {0x11, 0x22}));
        REQUIRE(out.size() == 1);
        CHECK(out[0].type() == type && out[0].route() == mc::route_flood);
        CHECK((path_of(out[0]) == std::vector<std::uint8_t>{0x11, 0x22, me[0]}));
        CHECK(payload_of(out[0]) == body);
        // Not twice, whichever way it comes back.
        CHECK(m.hand(packet(type, mc::route_flood, body, {0x33})).empty());
        CHECK(m.hand(packet(type, mc::route_direct, body, {me[0], 0x44})).empty());
    }
    auto coded = packet(mc::type_grp_txt, mc::route_transport_flood,
                        std::vector<std::uint8_t>(19, 0x51), {1, 2, 3, 4}, 2);
    coded.transport[0] = 0x1234;
    coded.transport[1] = 0xfedc;
    auto out = m.hand(coded);
    REQUIRE(out.size() == 1);
    CHECK(out[0].route() == mc::route_transport_flood && out[0].transport[0] == 0x1234 &&
          out[0].transport[1] == 0xfedc && out[0].path_len == (1 << 6 | 3));
    CHECK((path_of(out[0]) == std::vector<std::uint8_t>{1, 2, 3, 4, me[0], me[1]}));
    // A path that is full: 63 hops of one byte, 32 of two, 21 of three.
    const auto full = [&](std::size_t hops, std::uint8_t size, std::uint8_t mark) {
        return m
            .hand(packet(mc::type_grp_txt, mc::route_flood, std::vector<std::uint8_t>(19, mark),
                         std::vector<std::uint8_t>(hops * size, 0x77), size))
            .size();
    };
    CHECK(full(62, 1, 1) == 1 && full(63, 1, 2) == 0 && full(31, 2, 3) == 1 &&
          full(32, 2, 4) == 0 && full(20, 3, 5) == 1 && full(21, 3, 6) == 0);
    // Not meant to travel: our own, raw, control, multipart, unknown.
    for (const std::uint8_t type :
         {mc::type_raw, mc::type_control, mc::type_multipart, mc::type_trace, std::uint8_t{12}})
        CHECK(m.hand(packet(type, mc::route_flood, std::vector<std::uint8_t>(20, 0x90))).empty());
}

// What names us as the next hop of a route goes on without that hop.
void routes() {
    Core m(1);
    const auto me = m.key[0].pub;
    const std::vector<std::uint8_t> body(37, 0x31);
    auto out = m.hand(packet(mc::type_txt, mc::route_direct, body, {me[0], 0x22, 0x33}));
    REQUIRE(out.size() == 1);
    CHECK((path_of(out[0]) == std::vector<std::uint8_t>{0x22, 0x33}) && out[0].direct());
    CHECK(payload_of(out[0]) == body);
    CHECK(m.hand(packet(mc::type_txt, mc::route_direct, body, {me[0], 0x22, 0x33})).empty());
    const std::vector<std::uint8_t> last(37, 0x32), other(37, 0x33), wide(37, 0x34);
    out = m.hand(packet(mc::type_txt, mc::route_direct, last, {me[0]}));
    CHECK(out.size() == 1 && out[0].path_len == 0);
    CHECK(m.hand(packet(mc::type_txt, mc::route_direct, other, {0x22, me[0]})).empty());
    CHECK(m.hand(packet(mc::type_txt, mc::route_direct, other)).empty());  // no route: its end
    CHECK(m.hand(packet(mc::type_txt, mc::route_direct, wide,
                        {me[0], static_cast<std::uint8_t>(me[1] + 1), 5, 6}, 2))
              .empty());
    out = m.hand(packet(mc::type_txt, mc::route_direct, wide, {me[0], me[1], 5, 6}, 2));
    CHECK(out.size() == 1 && (path_of(out[0]) == std::vector<std::uint8_t>{5, 6}) &&
          out[0].path_len == (1 << 6 | 1));
    // An ACK, and one of several: the ACK in it goes on alone.
    out = m.hand(packet(mc::type_ack, mc::route_direct, {1, 2, 3, 4, 9}, {me[0], 0x22}));
    CHECK(out.size() == 1 && out[0].type() == mc::type_ack &&
          (payload_of(out[0]) == std::vector<std::uint8_t>{1, 2, 3, 4, 9}) &&
          out[0].path_count() == 1);
    out = m.hand(packet(mc::type_multipart, mc::route_direct, {0x13, 5, 6, 7, 8}, {me[0], 0x22}));
    CHECK(out.size() == 1 && out[0].type() == mc::type_ack && out[0].direct() &&
          (payload_of(out[0]) == std::vector<std::uint8_t>{5, 6, 7, 8}));
    CHECK(
        m.hand(packet(mc::type_multipart, mc::route_direct, {0x12, 5, 6, 7, 9}, {me[0]})).empty());
    CHECK(m.hand(packet(mc::type_multipart, mc::route_direct, {0x13, 5, 6, 7}, {me[0]})).empty());
    // Control packets for the neighbours stay there, others travel.
    CHECK(m.hand(packet(mc::type_control, mc::route_direct, {0x80, 1, 2}, {me[0], 2})).empty());
    CHECK(m.hand(packet(mc::type_control, mc::route_direct, {0x10, 1, 2}, {me[0], 2})).size() == 1);

    // A trace: each hop named in it adds the signal it heard, four per dB.
    const auto trace = [&](std::vector<std::uint8_t> so_far, std::vector<std::uint8_t> hops,
                           std::uint8_t flags = 0) {
        std::vector<std::uint8_t> asked{1, 2, 3, 4, 5, 6, 7, 8, flags};
        asked.insert(asked.end(), hops.begin(), hops.end());
        auto p = packet(mc::type_trace, mc::route_direct, asked);
        std::copy(so_far.begin(), so_far.end(), p.path.begin());
        p.path_len = static_cast<std::uint8_t>(so_far.size());
        return p;
    };
    out = m.hand(trace({}, {me[0], 0x22}), 0, 4000, -7);
    CHECK(out.size() == 1 && (path_of(out[0]) == std::vector<std::uint8_t>{0xe4}) &&  // -28
          out[0].type() == mc::type_trace);
    CHECK(m.hand(trace({}, {me[0], 0x22})).empty());  // once
    CHECK(m.hand(trace({9}, {me[0], 0x22})).empty());
    out = m.hand(trace({9}, {0x22, me[0]}));  // a second visit is another packet
    CHECK(out.size() == 1 && (path_of(out[0]) == std::vector<std::uint8_t>{9, 20}));
    CHECK(m.hand(trace({9, 9}, {0x22, me[0]})).empty());  // it has reached its end
    out = m.hand(trace({9}, {0x22, 0x23, me[0], me[1]}, 1));
    CHECK(out.size() == 1 && out[0].path_count() == 2);
    out = m.hand(trace({3}, {0x24, me[0]}), 0, 4000, 60);
    CHECK(out.size() == 1 && out[0].path[1] == 127);
    // Cut short: no flags, half a hash, a path byte that is no count.
    CHECK(m.hand(packet(mc::type_trace, mc::route_direct, {me[0], 2, 3, 4, 5, 6, 7, 8})).empty());
    CHECK(m.hand(trace({}, {me[0]}, 1)).empty());
    auto odd = trace({}, std::vector<std::uint8_t>(80, me[0]));
    odd.path_len = 0x40;
    CHECK(m.hand(odd).empty());
}

// How long it waits before passing on: a random time of up to two and a half
// times the packet's airtime for floods, one for routes. The ACK out of a
// series waits for the rest of the series, 300 ms each.
void waits() {
    Core m(1);
    const auto me = m.key[0].pub;
    const auto wait = [&](const mc::Packet& p) {
        const auto t = m.air.now;
        LoRaRadio::Frame f{};
        f.size = mc::serialize(p, f.data.data(), f.data.size());
        m.air.radios[0].sent.clear();
        m.air.radios[0].inbox.push_back(f);
        while (m.air.radios[0].sent.empty() && m.air.now < t + 20000)
            m.run(10);
        const auto waited = m.air.now - t;
        m.run(2000);
        return waited;
    };
    std::uint64_t flood = 0, route = 0, series_min = 99999, series_max = 0;
    std::uint64_t air = 0;
    for (std::uint8_t i = 0; i < 60; ++i) {
        const auto body = std::vector<std::uint8_t>(99, i);
        air = meshtastic::airtime_us(m.nodes[0]->params(), 102) / 1000;
        flood = std::max(flood, wait(packet(mc::type_grp_txt, mc::route_flood, body)));
        route = std::max(route, wait(packet(mc::type_txt, mc::route_direct, body, {me[0]})));
        const auto s =
            wait(packet(mc::type_multipart, mc::route_direct, {0x23, i, 6, 7, 8}, {me[0]}));
        series_min = std::min(series_min, s);
        series_max = std::max(series_max, s);
    }
    CHECK(flood > 2 * air && flood <= air * 5 / 2 + 40);
    CHECK(route > air * 3 / 4 && route <= air + 40);
    CHECK(series_min >= 900 && series_max < 900 + air);
}

// Adverts travel once their signature is checked, whoever sent them.
void adverts() {
    Core m(1);
    const auto k = keys(77);
    std::uint32_t t = 1800000000u;
    for (const auto type : {mc::advert_chat, mc::advert_repeater, mc::advert_room}) {
        mc::Packet p{};
        mc::make_advert(p, k.pub, k.prv, ++t, type, "Hill");
        auto out = m.hand(p);
        CHECK(out.size() == 1 && out[0].type() == mc::type_advert && out[0].path_count() == 1 &&
              payload_of(out[0]) == payload_of(p));
        auto forged = p;
        forged.payload[50] ^= 1;
        CHECK(m.hand(forged).empty());
    }
    CHECK(m.count(0, Kind::peer) == 1);  // only the person became one
    // An older one than we know, and one without a name: not for us, but true.
    mc::Packet p{};
    mc::make_advert(p, k.pub, k.prv, t - 100, mc::advert_chat, "Hill");
    CHECK(m.hand(p).size() == 1);
    mc::make_advert(p, k.pub, k.prv, t + 100, mc::advert_chat, "");
    CHECK(m.hand(p).size() == 1);
    const auto bad = m.nodes[0]->stats().adverts_bad;
    CHECK(bad == 3 && m.count(0, Kind::peer) == 1);
    // Our own, come back, is not passed on.
    mc::make_advert(p, m.key[0].pub, m.key[0].prv, t, mc::advert_chat, "A");
    CHECK(m.hand(p).empty());
    // On a network with repeaters none of this costs a signature check.
    Core quiet(1, true, settings::presets[0].settings);
    mc::make_advert(p, k.pub, k.prv, t, mc::advert_repeater, "Hill");
    CHECK(quiet.hand(p).empty() && quiet.nodes[0]->stats().adverts_skipped == 1);
}

// What we can read as ours stops here. Ours by the first byte of the address
// only, it travels on, also when that takes until the key is made.
void ours_or_not() {
    struct Slow final : Worker {
        std::vector<Job*> jobs;
        bool submit(Job& j) noexcept override {
            if (!j.claim()) return false;
            jobs.push_back(&j);
            return true;
        }
        void drain() {
            const auto now = std::exchange(jobs, {});
            for (auto* j : now) {
                j->run();
                j->finish();
            }
        }
    };
    Core m(2);
    CHECK(m.nodes[0]->add_peer(m.key[1].pub, "B") && m.nodes[1]->add_peer(m.key[0].pub, "A"));
    m.run(100);
    CHECK(m.nodes[1]->send_text(m.key[0].pub, "yours", 1));
    m.run(3000);
    mc::Packet p{};
    for (const auto& f : m.air.radios[1].sent)
        if (mc::parse(f.data(), f.size(), p) && p.type() == mc::type_txt) break;
    REQUIRE(p.type() == mc::type_txt);
    auto out = m.hand(p);
    CHECK(m.count(0, Kind::text) == 1);
    for (const auto& q : out)
        CHECK(q.type() != mc::type_txt);  // an answer, not the message
    // Same address byte, other people.
    p.payload[10] ^= 1;
    out = m.hand(p);
    CHECK(out.size() == 1 && out[0].type() == mc::type_txt && out[0].path_count() == 1);

    // While the key is being made nobody can say; then it is decided.
    Slow slow;
    Core w(1);
    w.nodes[0]->attach_worker(slow);
    CHECK(w.nodes[0]->add_peer(m.key[1].pub, "B"));
    w.run(100);
    CHECK(w.hand(p).empty() && w.nodes[0]->stats().kept == 1);
    slow.drain();
    w.run(3000);
    CHECK(w.air.radios[0].sent.size() == 1);
    // Four wait for the key of someone else with that byte: there is room for
    // three, and the one that has to go is passed on rather than lost.
    auto k = m.key[1].pub;
    k[5] ^= 1;
    CHECK(w.nodes[0]->add_peer(k, "C"));
    std::size_t gone = 0;
    for (int i = 0; i < 4; ++i) {
        p.payload[11] = static_cast<std::uint8_t>(p.payload[11] + 1);
        gone += w.hand(p, 0, i < 3 ? 100 : 3000).size();
        CHECK(gone == (i < 3 ? 0u : 1u));
    }
    CHECK(w.nodes[0]->stats().kept == 5);
}

// The owner's messages come first, and others get half of the hourly time.
void limits() {
    Core m(1);
    for (std::uint8_t i = 0; i < 6; ++i) {
        auto p = packet(mc::type_grp_txt, mc::route_flood, std::vector<std::uint8_t>(19, i));
        LoRaRadio::Frame f{};
        f.size = mc::serialize(p, f.data.data(), f.data.size());
        m.air.radios[0].inbox.push_back(f);
    }
    m.nodes[0]->service(m.air.now);
    m.nodes[0]->service(m.air.now);
    CHECK(m.nodes[0]->stats().relays_skipped == 2);  // four wait at most
    unsigned queued = 0;
    for (std::uint32_t i = 1; i < 14; ++i)
        queued += m.nodes[0]->send_channel(0, "mine", i);
    CHECK(queued == 10 && m.nodes[0]->stats().relays_skipped == 6);

    Core eu(1, true, {869495, 62500, 8, 8});  // 10% of an hour
    REQUIRE(eu.nodes[0]->running() && eu.nodes[0]->params().duty_permille == 100);
    std::uint32_t sent = 0;
    for (std::uint32_t i = 0; i < 700; ++i) {
        auto body = std::vector<std::uint8_t>(99, 1);
        body[1] = static_cast<std::uint8_t>(i);
        body[2] = static_cast<std::uint8_t>(i >> 8);
        sent += static_cast<std::uint32_t>(
            eu.hand(packet(mc::type_grp_txt, mc::route_flood, body)).size());
    }
    const auto used = eu.nodes[0]->airtime_used_us();
    CHECK(used > 170000000 && used <= 181000000 && sent < 700);
    CHECK(eu.nodes[0]->send_channel(0, "mine", 1));
    eu.run(5000);
    CHECK(eu.count(0, Kind::delivered, 1) == 1);
}
}  // namespace

int main() {
    across_a_row();
    only_where_allowed();
    floods();
    routes();
    waits();
    adverts();
    ours_or_not();
    limits();
    return meshable_test::summary("core_relay_contract");
}
