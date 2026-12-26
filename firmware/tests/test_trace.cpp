// Trace route (v0.1.250): the list a trace carries, against bytes made with the
// official Meshtastic classes, and devices in a row on a channel where frames
// take time. Rules: stock 2.8.4, modules/TraceRouteModule.cpp.
#include "mesh_bench.hpp"
#include <string>

using namespace meshable;
using namespace meshable::mesh;
using sim::Mesh;
namespace mt = meshable::mesh::meshtastic;

namespace {
using Kind = Node::EventKind;
using State = Node::Trace::State;
constexpr auto none = mt::signal_unknown;

std::vector<std::uint8_t> hex(const char* s) {
    std::vector<std::uint8_t> out;
    for (; s[0] && s[1]; s += 2)
        out.push_back(static_cast<std::uint8_t>(std::stoi(std::string(s, 2), nullptr, 16)));
    return out;
}

void the_list() {
    // meshtastic 2.7.11 (Python): route, snr_towards, route_back, snr_back.
    const auto golden = hex(
        "0a0844332211ffffffff12152280ffffffffffffffff01cfffffffffffffffff011a04d4c3b2a1220bffffffff"
        "ffffffffff017f");
    mt::Route r{};
    r.there.node = {0x11223344, mt::node_unknown};
    r.there.nodes = 2;
    r.there.signal = {34, none, -49};
    r.there.signals = 3;
    r.back.node = {0xa1b2c3d4};
    r.back.nodes = 1;
    r.back.signal = {-1, 127};
    r.back.signals = 2;
    std::uint8_t b[mt::route_bytes_max];
    const auto n = mt::encode_route(r, b, sizeof b);
    CHECK(std::vector<std::uint8_t>(b, b + n) == golden);
    CHECK(!mt::encode_route(r, b, n - 1));
    const auto back = mt::decode_route(golden.data(), golden.size());
    CHECK(back && back->there.node == r.there.node && back->there.signal == r.there.signal &&
          back->there.nodes == 2 && back->there.signals == 3 && back->back.nodes == 1 &&
          back->back.signals == 2 && back->back.heard(1) == 127 && back->back.heard(2) == none);
    // An empty list is what a question starts with.
    const auto empty = mt::decode_route(nullptr, 0);
    CHECK(empty && !empty->there.nodes && !mt::encode_route(*empty, b, sizeof b));
    // Cut short, and one entry at a time as older programs write them.
    for (std::size_t i = 1; i < golden.size(); ++i)
        if (const auto cut = mt::decode_route(golden.data(), i))
            CHECK(i == 10 || i == 33 || i == 39);  // only between two lists
    const auto single = hex("0d4433221110220d0100000010051828");
    const auto s = mt::decode_route(single.data(), 14);
    CHECK(s && s->there.nodes == 2 && s->there.node[1] == 1 && s->there.signal[0] == 34 &&
          s->there.signal[1] == 5);
    CHECK(!mt::decode_route(single.data(), single.size()));  // a node as a plain number
    // More than eight, or a signal beyond a byte: not a list we know.
    auto nine = hex("0a24");
    nine.resize(2 + 36);
    CHECK(!mt::decode_route(nine.data(), nine.size()));
    const auto loud = hex("12028001"), low = hex("120affffffffffffffffff00");
    CHECK(!mt::decode_route(loud.data(), loud.size()));
    CHECK(!mt::decode_route(low.data(), low.size()));
    // Fields of later versions are skipped, and what follows them is read.
    const auto later = hex("9a060101120124");
    const auto l = mt::decode_route(later.data(), later.size());
    CHECK(l && l->there.signals == 1 && l->there.signal[0] == 36);
    // The longest list fits its own bound.
    for (auto* w : {&r.there, &r.back}) {
        w->node.fill(0x01020304);
        w->signal.fill(-127);
        w->nodes = w->signals = 8;
    }
    CHECK(mt::encode_route(r, b, sizeof b) == mt::route_bytes_max);
}

void one_step() {
    mt::Way w{};
    w.step(0, 7, 0x10);  // the first one: nobody before
    CHECK(w.nodes == 1 && w.node[0] == 0x10 && w.signals == 1 && w.signal[0] == 28);
    w.step(3, -20, 0x20);  // two in between did not write themselves down
    CHECK(w.nodes == 4 && w.node[1] == mt::node_unknown && w.node[2] == mt::node_unknown &&
          w.node[3] == 0x20);
    CHECK(w.signals == 4 && w.signal[1] == none && w.signal[2] == none && w.signal[3] == -80);
    w.step(4, 40, 0);  // the end only adds what it heard; the scale ends at 31.75 dB
    CHECK(w.nodes == 4 && w.signals == 5 && w.signal[4] == 127);
    mt::Way quiet{};
    quiet.step(-1, -40, 0x30);  // unknown number of hops; -128 stays "unknown"
    CHECK(quiet.nodes == 1 && quiet.signal[0] == -127);
    // A name without its signal: that one is not known, also with no hop left.
    mt::Way named{};
    named.node[0] = 0x40;
    named.nodes = 1;
    named.step(0, 5, 0);
    CHECK(named.nodes == 1 && named.signals == 2 && named.signal[0] == none &&
          named.signal[1] == 20);
    mt::Way full{};
    for (std::uint32_t i = 1; i < 20; ++i)
        full.step(static_cast<int>(i), 1, i);
    CHECK(full.nodes == 8 && full.signals == 8);
    full.step(100, 1, 0);
    CHECK(full.nodes == 8 && full.signals == 8);
}

void link(Mesh& m, std::size_t a, std::size_t b, int ab, int ba) {
    m.air.link(a, b);
    m.air.signal[{a, b}] = ab;
    m.air.signal[{b, a}] = ba;
}
std::size_t traced(const Mesh& m, std::size_t i) {
    std::size_t n = 0;
    for (const auto& e : m.events[i])
        n += e.kind == Kind::traced;
    return n;
}

void there_and_back() {
    for (const bool aead : {false, true}) {
        Mesh m(4);
        for (std::size_t i = 0; aead && i < 4; ++i) {  // a private network with tamper protection
            auto c = Mesh::config(i, true, false, 1);
            c.channel.name.assign("Team");
            c.channel.key_size = 16;
            c.channel.key[3] = 9;
            c.channel.aead = true;
            CHECK(m.nodes[i]->start(c, m.air.now));
        }
        link(m, 0, 1, 9, 8);
        link(m, 1, 2, -5, -6);
        link(m, 2, 3, -14, -15);
        m.settle();
        auto& a = *m.nodes[0];
        CHECK(a.tracing().state == State::none && !a.trace_wait_ms());
        CHECK(!a.trace(Mesh::number(0)) && !a.trace(0) && !a.trace(mt::broadcast));
        CHECK(a.trace(Mesh::number(3)) && a.tracing().state == State::waiting);
        CHECK(!a.trace(Mesh::number(1)));  // one at a time, every 30 s
        m.run(29000);
        CHECK(traced(m, 0) == 1 && a.tracing().state == State::known);
        const auto& r = a.tracing().route;
        CHECK(r.there.nodes == 2 && r.there.node[0] == Mesh::number(1) &&
              r.there.node[1] == Mesh::number(2));
        CHECK(r.there.signals == 3 && r.there.signal[0] == 36 && r.there.signal[1] == -20 &&
              r.there.signal[2] == -56);
        CHECK(r.back.nodes == 2 && r.back.node[0] == Mesh::number(2) &&
              r.back.node[1] == Mesh::number(1));
        CHECK(r.back.signals == 3 && r.back.signal[0] == -60 && r.back.signal[1] == -24 &&
              r.back.signal[2] == 32);
        CHECK(m.nodes[3]->stats().traces_answered == 1);
        CHECK(m.nodes[1]->stats().traces_joined == 2 && m.nodes[2]->stats().traces_joined == 2);
        // The app hears nothing else of it: no delivered message, no failure.
        for (const auto& e : m.events[0])
            CHECK(e.kind == Kind::traced || e.kind == Kind::heard);
        CHECK(!a.trace(Mesh::number(1)));
        m.run(2000);
        CHECK(a.trace(Mesh::number(1)));  // a neighbour: nobody in between
        m.run(9000);
        CHECK(a.tracing().state == State::known && !r.there.nodes && !r.back.nodes &&
              r.there.signals == 1 && r.there.signal[0] == 36 && r.back.signal[0] == 32);
    }
}

// The device in between is on another channel: it cannot read the trace, passes
// it on as it is, and shows as a gap.
void a_gap_for_who_cannot_read_it() {
    Mesh m(3);
    auto c = Mesh::config(1, true, false, 1);
    c.settings.slot = 20;
    c.channel.name.assign("Other");
    c.channel.key_size = 1;
    c.channel.key[0] = 2;
    CHECK(m.nodes[1]->start(c, m.air.now) && m.nodes[1]->params().slot == 20);
    link(m, 0, 1, 9, 8);
    link(m, 1, 2, 4, 3);
    m.settle();
    CHECK(m.nodes[0]->trace(Mesh::number(2)));
    m.run(20000);
    const auto& t = m.nodes[0]->tracing();
    CHECK(t.state == State::known && t.route.there.nodes == 1 &&
          t.route.there.node[0] == mt::node_unknown && t.route.there.signal[0] == none &&
          t.route.there.signal[1] == 16);
    CHECK(t.route.back.nodes == 1 && t.route.back.node[0] == mt::node_unknown &&
          t.route.back.signals == 2 && t.route.back.signal[1] == 32);
    CHECK(!m.nodes[1]->stats().traces_joined);
}

void lost_and_silent() {
    // The first answer is lost: the question goes out again and is answered again.
    Mesh m(2);
    m.together();
    m.settle();
    int lost = 0;
    m.air.lose = [&](std::size_t from, std::size_t, const std::vector<std::uint8_t>&) {
        return from == 1 && lost++ == 0;
    };
    CHECK(m.nodes[0]->trace(Mesh::number(1)));
    m.run(28000);
    CHECK(lost == 2 && m.nodes[0]->tracing().state == State::known && traced(m, 0) == 1);
    CHECK(m.nodes[1]->stats().traces_answered == 2);
    // Nobody there: three tries, then one report.
    m.air.lose = {};
    m.run(5000);
    m.events[0].clear();
    m.air.links.clear();
    const auto sent = m.air.radios[0].sent.size();
    CHECK(m.nodes[0]->trace(Mesh::number(1)));
    m.run(60000);
    CHECK(m.nodes[0]->tracing().state == State::silent && traced(m, 0) == 1);
    CHECK(m.air.radios[0].sent.size() == sent + Node::text_tries);
    CHECK(!m.nodes[0]->trace_wait_ms());
    // Stopping the radio ends a trace that is still out; a new identity forgets it.
    CHECK(m.nodes[0]->trace(Mesh::number(1)));
    m.nodes[0]->stop();
    CHECK(m.nodes[0]->tracing().state == State::silent && !m.nodes[0]->trace(Mesh::number(1)));
    CHECK(m.nodes[0]->forget_identity() && m.nodes[0]->tracing().state == State::none);
}

std::vector<std::uint8_t> packet(std::uint32_t from, std::uint32_t to, std::uint32_t id,
                                 std::uint8_t start, std::uint8_t limit, const mt::Data& d,
                                 bool want_ack = false) {
    const auto c = Mesh::config(0, true, false, 1);
    mt::Header h{};
    h.to = to;
    h.from = from;
    h.id = id;
    h.flags = static_cast<std::uint8_t>(start << 5 | limit | (want_ack ? 8 : 0));
    h.relay = static_cast<std::uint8_t>(from);
    std::vector<std::uint8_t> f(mt::max_frame);
    f.resize(mt::build(h, d, c.channel, c.settings.preset, f.data(), f.size()));
    return f;
}
mt::Data data(std::uint32_t port, const std::vector<std::uint8_t>& payload, bool ask,
              std::uint32_t request = 0) {
    mt::Data d{};
    d.portnum = port;
    d.payload = payload.data();
    d.payload_size = payload.size();
    d.want_response = ask;
    d.request_id = request;
    return d;
}

// Packets a stock device sends, one at a time.
void answers_like_stock() {
    constexpr std::uint32_t stranger = 0xabc51;
    const auto me = Mesh::number(0);
    const auto one_hop = hex("0a0402000200120124");
    // The last frame, as the stranger reads it.
    const auto read = [&](Mesh& m) {
        mt::Parsed p;
        const auto c = Mesh::config(0, true, false, 1);
        const auto& sent = m.air.radios[0].sent;
        CHECK(!sent.empty() &&
              mt::parse(sent.back().data(), sent.back().size(), c.channel, c.settings.preset, p));
        const auto r = mt::decode_route(p.data.payload, p.data.payload_size);
        CHECK(r.has_value());
        return std::make_pair(p.data.request_id, r.value_or(mt::Route{}));
    };
    {
        Mesh m(1);
        m.settle();
        m.hand(0, packet(stranger, me, 0x900, 3, 1, data(mt::port_traceroute, one_hop, true)), -3);
        m.run(3000);
        const auto [asked, r] = read(m);
        CHECK(m.air.radios[0].sent.size() == 1 && asked == 0x900);
        CHECK(r.there.nodes == 2 && r.there.node[0] == 0x20002 &&
              r.there.node[1] == mt::node_unknown && r.there.signals == 3 &&
              r.there.signal[0] == 36 && r.there.signal[1] == none && r.there.signal[2] == -12);
        CHECK(!r.back.nodes && !r.back.signals);
        const auto h = mt::get_header(m.air.radios[0].sent[0].data());
        CHECK(h.to == stranger && h.hop_limit() == 3 && !h.want_ack());
        // The same question again at once is the same question; later it is
        // answered once more.
        m.hand(0, packet(stranger, me, 0x900, 3, 1, data(mt::port_traceroute, one_hop, true)));
        m.run(3000);
        CHECK(m.air.radios[0].sent.size() == 1);
        m.run(6000);
        m.hand(0, packet(stranger, me, 0x900, 3, 1, data(mt::port_traceroute, one_hop, true)));
        m.run(3000);
        CHECK(m.air.radios[0].sent.size() == 2 && m.nodes[0]->stats().traces_answered == 2);
    }
    {
        // "Who is next to me?" to everyone: answered by neighbours only.
        Mesh m(1);
        m.settle();
        const auto ask = data(mt::port_traceroute, one_hop, true);
        m.hand(0, packet(stranger, mt::broadcast, 0x901, 3, 2, ask));
        m.run(4000);
        CHECK(!m.nodes[0]->stats().traces_answered && m.nodes[0]->stats().traces_joined == 1);
        m.hand(0, packet(stranger, mt::broadcast, 0x902, 0, 0, ask));
        m.run(3000);
        CHECK(!m.nodes[0]->stats().traces_answered);  // no start count: not known to be next to us
        m.hand(0, packet(stranger, mt::broadcast, 0x903, 1, 1, ask));
        m.run(4000);
        CHECK(m.nodes[0]->stats().traces_answered == 1);
    }
    {
        // A list we cannot read gets no answer and travels unchanged.
        Mesh m(1);
        m.settle();
        const auto bad = hex("0a03010203");
        m.hand(0, packet(stranger, me, 0x904, 3, 3, data(mt::port_traceroute, bad, true)));
        const auto through =
            packet(stranger, 0xabc52, 0x905, 3, 3, data(mt::port_traceroute, bad, true));
        m.hand(0, through);
        m.run(4000);
        REQUIRE(m.air.radios[0].sent.size() == 1);
        const auto& f = m.air.radios[0].sent[0];
        CHECK(f.size() == through.size() &&
              std::equal(f.begin() + mt::header_size, f.end(), through.begin() + mt::header_size));
        CHECK(!m.nodes[0]->stats().traces_answered && !m.nodes[0]->stats().traces_joined);
    }
    {
        // Marks a relay must not lose, such as "may go to MQTT".
        Mesh m(1);
        m.settle();
        auto d = data(mt::port_traceroute, one_hop, true);
        d.bitfield = 3;
        m.hand(0, packet(stranger, 0xabc52, 0x906, 3, 3, d));
        m.run(4000);
        mt::Parsed p;
        const auto c = Mesh::config(0, true, false, 1);
        REQUIRE(m.air.radios[0].sent.size() == 1);
        const auto& f = m.air.radios[0].sent[0];
        CHECK(mt::parse(f.data(), f.size(), c.channel, c.settings.preset, p) &&
              p.data.bitfield == 3 && p.data.want_response);
        CHECK(p.header.hop_limit() == 2 && p.header.hop_start() == 3 && p.header.relay == 1);
    }
}

// Answers to our own question that are not the list.
void other_answers() {
    const auto start = [](Mesh& m) {
        m.settle();
        CHECK(m.nodes[0]->trace(0xabc51));
        m.run(1500);
        return m.nodes[0]->tracing().id;
    };
    const std::vector<std::uint8_t> ok = {0x18, 0}, no_module = {0x18, 8};
    for (const auto* reason : {&ok, &no_module}) {
        Mesh m(1);
        const auto id = start(m);
        // From someone else: nothing.
        m.hand(0,
               packet(0xabc52, 0x10001, 0x910, 3, 3, data(mt::port_routing, *reason, false, id)));
        m.run(500);
        CHECK(m.nodes[0]->tracing().state == State::waiting);
        m.hand(0,
               packet(0xabc51, 0x10001, 0x911, 3, 3, data(mt::port_routing, *reason, false, id)));
        m.run(500);
        CHECK(m.nodes[0]->tracing().state == State::reached && traced(m, 0) == 1);
    }
    Mesh m(1);
    const auto id = start(m);
    const auto list = hex("120124");
    const auto hand = [&](std::uint32_t from, std::uint32_t number, std::uint32_t request,
                          const std::vector<std::uint8_t>& payload) {
        m.hand(0, packet(from, 0x10001, number, 3, 3,
                         data(mt::port_traceroute, payload, false, request), true));
        m.run(1500);
    };
    hand(0xabc52, 0x920, id, list);         // another sender
    hand(0xabc51, 0x921, id + 1, list);     // another question
    hand(0xabc51, 0x922, id, hex("0a01"));  // not a list
    CHECK(m.nodes[0]->tracing().state == State::waiting);
    const auto before = m.air.radios[0].sent.size();
    hand(0xabc51, 0x923, id, list);
    CHECK(m.nodes[0]->tracing().state == State::known && traced(m, 0) == 1);
    CHECK(m.nodes[0]->tracing().route.back.signal[0] == 28);
    // Stock wants its answer confirmed: once, to the neighbourhood, and our
    // question is not repeated any more.
    m.run(30000);
    REQUIRE(m.air.radios[0].sent.size() == before + 1);
    CHECK(mt::get_header(m.air.radios[0].sent.back().data()).hop_limit() == 0);
    hand(0xabc51, 0x924, id, list);  // the answer once more changes nothing
    CHECK(traced(m, 0) == 1);
}
}  // namespace

int main() {
    the_list();
    one_step();
    there_and_back();
    a_gap_for_who_cannot_read_it();
    lost_and_silent();
    answers_like_stock();
    other_answers();
    return meshable_test::summary("trace");
}
