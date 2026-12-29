// Passing messages on in a Meshtastic network (v0.1.248): several nodes on a
// channel where frames take time, collide and get lost. The rules are those
// of stock 2.8.4 (NextHopRouter, FloodingRouter, PacketHistory,
// RepeatScalingModule, RoutingModule), see node.hpp.
#include "check.hpp"
#include "mesh_bench.hpp"
#include <map>
#include <string>

using namespace meshable;
using namespace meshable::mesh;
using sim::Mesh;
using sim::MeshAir;
namespace mt = meshable::mesh::meshtastic;

namespace {
using Kind = Node::EventKind;

constexpr std::uint32_t stranger = 0xabc51, other = 0xabc52;

struct Made {
    std::uint32_t from{stranger}, to{mt::broadcast}, id{0x900};
    std::uint8_t start{3}, limit{3}, next_hop{}, relay{0x51};
    bool want_ack{};
    std::uint32_t port{mt::port_text}, request_id{};
    bool readable{true}, want_response{};
};
std::vector<std::uint8_t> frame(const Made& m) {
    mt::Header h{m.to, m.from, m.id, 0, 0, m.next_hop, m.relay};
    h.flags = static_cast<std::uint8_t>(m.start << 5 | (m.want_ack ? 8 : 0) | m.limit);
    mt::Data d{};
    d.portnum = m.port;
    const std::uint8_t text[] = "hello", routing[] = {0x18, 0};
    d.payload = m.port == mt::port_routing ? routing : text;
    d.payload_size = m.port == mt::port_routing ? 2 : 5;
    d.request_id = m.request_id;
    d.want_response = m.want_response;
    mt::Channel c{};
    if (!m.readable) c.name.assign("Elsewhere");
    std::uint8_t out[mt::max_frame];
    const auto n = mt::build(h, d, c, contacts::meshtastic::long_fast, out, sizeof out);
    return {out, out + n};
}

// Five devices in a row, each hearing only its neighbours: a private message
// and its receipt cross all of them, and so does a channel message.
void across_a_line() {
    Mesh m(6, true);
    m.line();
    m.settle();
    CHECK(m.nodes[0]->send_text(Mesh::number(4), "to the fifth", 0x100, 1));
    m.run(25000);
    CHECK(m.count(4, Kind::text, 0x100) == 1);
    CHECK(m.count(0, Kind::passed_on, 0x100) == 1);
    REQUIRE(m.count(0, Kind::delivered, 0x100) == 1);
    for (const auto& e : m.events[0])
        if (e.kind == Kind::delivered) CHECK(e.proven && e.from == Mesh::number(4));
    for (std::size_t i = 1; i < 4; ++i)  // those between cannot read it, and passed it on
        CHECK(m.count(i, Kind::text, 0x100) == 0 && !m.sent(i, 0x100).empty());
    CHECK(m.sent(4, 0x100).empty());
    // Each pass takes one hop and names who did it; the start stays.
    for (std::size_t i = 0; i < 4; ++i) {
        const auto h = m.sent(i, 0x100).front();
        CHECK(h.hop_limit() == 3 - i && h.hop_start() == 3 && h.hops_used() == static_cast<int>(i));
        CHECK(h.relay == Mesh::byte(i) && h.next_hop == 0 && h.want_ack());
    }
    m.settle();
    CHECK(m.nodes[0]->send_text(mt::broadcast, "everyone", 0x101, 2));
    m.run(40000);
    for (std::size_t i = 1; i < 5; ++i)
        CHECK(m.count(i, Kind::text, 0x101) == 1);
    CHECK(m.count(5, Kind::text, 0x101) == 0);  // out of hops
    CHECK(m.count(0, Kind::delivered, 0x101) == 1 && m.count(0, Kind::passed_on, 0x101) == 1);
}

// Written one after the other, they arrive one after the other (v0.1.262).
void two_in_a_row() {
    Mesh m(2, true);
    m.together();
    m.settle();
    for (std::uint32_t i = 0; i < 40; ++i) {
        const std::uint32_t id = 0x1000 + 2 * i;
        CHECK(m.nodes[0]->send_text(Mesh::number(1), "one", id, id) &&
              m.nodes[0]->send_text(Mesh::number(1), "two", id + 1, id + 1));
        m.events[1].clear();
        m.run(30000);
        std::vector<std::uint32_t> heard;
        for (const auto& e : m.events[1])
            if (e.kind == Kind::text) heard.push_back(e.id);
        CHECK((heard == std::vector<std::uint32_t>{id, id + 1}));
    }
}

// What is lost on the way is sent again and passed on again. Before v0.1.248
// a relay took the repeat for something it had done already.
void lost_on_the_way() {
    {
        // Nobody hears the relay: the sender repeats it, the relay as well.
        Mesh m(3, true);
        m.line();
        m.settle();
        unsigned lost = 0;
        m.air.lose = [&](std::size_t from, std::size_t, const auto& f) {
            return from == 1 && mt::get_header(f.data()).id == 0x200 && lost++ < 2;
        };
        CHECK(m.nodes[0]->send_text(Mesh::number(2), "again", 0x200, 1));
        m.run(20000);
        CHECK(m.sent(0, 0x200).size() == 2 && m.sent(1, 0x200).size() == 2);
        CHECK(m.count(2, Kind::text, 0x200) == 1 && m.count(0, Kind::delivered, 0x200) == 1);
        CHECK(m.nodes[0]->stats().repeats == 1);
    }
    {
        // Only the receiver misses it. The sender heard the relay and waits;
        // the app then sends the same message under the same number.
        Mesh m(3, true);
        m.line();
        m.settle();
        bool lost = false;
        m.air.lose = [&](std::size_t from, std::size_t to, const auto& f) {
            return from == 1 && to == 2 && mt::get_header(f.data()).id == 0x201 &&
                   !std::exchange(lost, true);
        };
        CHECK(m.nodes[0]->send_text(Mesh::number(2), "again", 0x201, 1));
        m.run(35000);
        CHECK(m.count(0, Kind::failed, 0x201) == 1 && m.sent(0, 0x201).size() == 1);
        CHECK(m.nodes[0]->send_text(Mesh::number(2), "again", 0x201, 1));
        m.run(15000);
        CHECK(m.count(2, Kind::text, 0x201) == 1 && m.count(0, Kind::delivered, 0x201) == 1);
        CHECK(m.sent(1, 0x201).size() == 2);
    }
    {
        // The receipt is lost: the repeated question brings another one.
        Mesh m(3, true);
        m.line();
        m.settle();
        unsigned lost = 0;
        m.air.lose = [&](std::size_t from, std::size_t to, const auto& f) {
            const auto h = mt::get_header(f.data());
            return from == 1 && to == 0 && h.from == Mesh::number(2) && lost++ < 1;
        };
        CHECK(m.nodes[0]->send_text(Mesh::number(2), "receipt?", 0x202, 1));
        m.run(35000);
        CHECK(lost == 1 && m.count(0, Kind::failed, 0x202) == 1);
        CHECK(m.nodes[0]->send_text(Mesh::number(2), "receipt?", 0x202, 1));
        m.run(20000);
        CHECK(m.count(2, Kind::text, 0x202) == 1 && m.count(0, Kind::delivered, 0x202) == 1);
    }
}

// Alone, a text is on the air three times; with someone near, once.
void own_repeats() {
    Mesh m(2);
    m.settle();
    CHECK(m.nodes[0]->send_text(mt::broadcast, "anyone?", 0x300, 1));
    m.run(5000);
    CHECK(m.count(0, Kind::delivered, 0x300) == 1);  // on the air, no more is known
    m.run(35000);
    const auto alone = m.sent(0, 0x300);
    CHECK(alone.size() == Node::text_tries && m.count(0, Kind::passed_on, 0x300) == 0);
    CHECK(m.count(0, Kind::delivered, 0x300) == 1 && m.count(0, Kind::failed, 0x300) == 0);
    CHECK(m.nodes[0]->stats().repeats == 2);
    // The same frame each time, so that relays know it.
    std::set<std::vector<std::uint8_t>> frames;
    for (const auto& f : m.air.radios[0].sent)
        if (mt::get_header(f.data()).id == 0x300) frames.insert(f);
    CHECK(frames.size() == 1);
    CHECK(m.nodes[0]->send_text(Mesh::number(1), "you?", 0x301, 2));
    m.run(40000);
    CHECK(m.sent(0, 0x301).size() == Node::text_tries && m.count(0, Kind::failed, 0x301) == 1);
    m.settle();
    m.air.link(0, 1);
    CHECK(m.nodes[0]->send_text(mt::broadcast, "anyone?", 0x302, 3));
    m.run(40000);
    CHECK(m.sent(0, 0x302).size() == 1 && m.sent(1, 0x302).size() == 1);
    CHECK(m.count(0, Kind::passed_on, 0x302) == 1);
    CHECK(m.count(1, Kind::text, 0x302) == 1);
    // A receiver that does not pass on: heard by them, unknown to us.
    m.nodes[1]->set_relay(false);
    CHECK(m.nodes[0]->send_text(mt::broadcast, "anyone?", 0x303, 4));
    m.run(40000);
    CHECK(m.sent(0, 0x303).size() == Node::text_tries && m.count(1, Kind::text, 0x303) == 1);
    CHECK(m.sent(1, 0x303).empty() && m.count(0, Kind::passed_on, 0x303) == 0);
    // Repeats give way to the owner's next messages, and none is refused.
    for (std::uint32_t i = 0; i < 12; ++i) {
        CHECK(m.nodes[0]->send_text(mt::broadcast, "more", 0x310 + i, 10 + i));
        m.run(2500);
    }
    m.run(60000);
    for (std::uint32_t i = 0; i < 12; ++i)
        CHECK(m.count(1, Kind::text, 0x310 + i) == 1 &&
              m.count(0, Kind::delivered, 0x310 + i) == 1);
}

// Passed on at the last try only: the answer still has time to come back.
// The pause between tries is stock's.
void a_late_answer() {
    Mesh m(1);
    m.settle();
    CHECK(m.nodes[0]->send_text(other, "far away", 0x320, 1));
    std::vector<std::uint64_t> at;
    while (at.size() < Node::text_tries && m.air.now < 400000) {
        m.run(10);
        if (m.sent(0, 0x320).size() > at.size()) at.push_back(m.air.now);
    }
    REQUIRE(at.size() == Node::text_tries);
    const auto size = m.air.radios[0].sent.back().size();
    const auto air = mt::airtime_us(m.nodes[0]->params(), size) / 1000;
    const auto pause = 3 * air + (8 + 16 + 32) * m.nodes[0]->slot_ms() + 4500;
    for (std::size_t i = 1; i < at.size(); ++i)
        CHECK(at[i] - at[i - 1] >= pause && at[i] - at[i - 1] <= pause + 650);
    m.run(3000);
    auto echo = m.air.radios[0].sent.back();
    echo[12] = static_cast<std::uint8_t>(echo[12] - 1);
    echo[15] = 0x60;
    m.hand(0, echo);
    m.run(18000);
    CHECK(m.count(0, Kind::passed_on, 0x320) == 1 && m.count(0, Kind::failed, 0x320) == 0);
    Made reply{};
    reply.from = other;
    reply.to = Mesh::number(0);
    reply.port = mt::port_routing;
    reply.request_id = 0x320;
    m.hand(0, frame(reply));
    m.run(100);
    CHECK(m.count(0, Kind::delivered, 0x320) == 1);
    m.run(40000);
    CHECK(m.count(0, Kind::failed, 0x320) == 0 && m.sent(0, 0x320).size() == Node::text_tries);
}

// Many devices close together: a few pass a text on, not all of them.
void a_crowd() {
    Mesh m(9);
    m.together();
    m.settle();
    m.run(60000);
    std::size_t total = 0;
    for (std::uint32_t i = 0; i < 6; ++i) {
        CHECK(m.nodes[i]->send_text(mt::broadcast, "hi", 0x400 + i, 1 + i));
        m.run(70000);
        for (std::size_t n = 0; n < 9; ++n)
            CHECK(n == i || m.count(n, Kind::text, 0x400 + i) == 1);
        const auto passed = m.sent_by_all(0x400 + i) - m.sent(i, 0x400 + i).size();
        CHECK(passed >= 1 && passed <= 4);
        total += passed;
    }
    CHECK(total >= 10 && total <= 18);  // two each, a few more by chance
}

void rules() {
    // One node that hears frames from devices we do not run.
    const auto heard = [](const std::vector<Made>& frames, std::uint64_t gap = 200, int snr = 7) {
        Mesh m(1);
        m.settle();
        for (const auto& f : frames) {
            m.hand(0, frame(f), snr);
            m.run(gap);
        }
        m.run(12000);
        std::vector<mt::Header> out;
        for (const auto& f : m.air.radios[0].sent)
            out.push_back(mt::get_header(f.data()));
        return out;
    };
    // Passed on: everyone's, someone else's private message, an unreadable one.
    CHECK(heard({Made{}}).size() == 1);
    Made dm{};
    dm.to = other;
    CHECK(heard({dm}).size() == 1);
    Made opaque{};
    opaque.readable = false;
    CHECK(heard({opaque}).size() == 1);
    // Not: without hops left, without a number, addressed to us, from us.
    Made none{};
    none.limit = 0;
    CHECK(heard({none}).empty());
    Made unnumbered{};
    unnumbered.id = 0;
    CHECK(heard({unnumbered}).empty());
    Made ours{};
    ours.to = Mesh::number(0);
    CHECK(heard({ours}).empty());
    ours = Made{};
    ours.from = Mesh::number(0);
    CHECK(heard({ours}).empty());

    // The next hop named: only that one, and without counting on others.
    Made named = dm;
    named.next_hop = 0x77;
    CHECK(heard({named}).empty());
    named.next_hop = Mesh::byte(0);
    auto out = heard({named});
    CHECK(out.size() == 1 && out[0].next_hop == 0 && out[0].hop_limit() == 2);
    Made copy = named;
    copy.limit = 2;
    copy.relay = 0x60;
    auto copy2 = copy, copy3 = copy;
    copy2.relay = 0x61;
    copy3.relay = 0x62;
    CHECK(heard({named, copy, copy2, copy3}, 50).size() == 1);
    // The relay that named another gives up on it and asks everyone. Not when
    // the named one did pass it on, nor when it is someone new who asks.
    Made hop = dm;
    hop.limit = 2;
    hop.relay = 0x60;
    hop.next_hop = 0x77;
    auto asks = hop;
    asks.next_hop = 0;
    CHECK(heard({hop}).empty() && heard({hop, asks}, 6000).size() == 1);
    CHECK(heard({hop, asks, asks}, 12000).size() == 1);  // once
    auto did = asks;
    did.relay = 0x77;
    did.limit = 1;
    CHECK(heard({hop, did, asks}, 6000).empty());
    auto newcomer = asks;
    newcomer.relay = 0x78;
    CHECK(heard({hop, newcomer}, 6000).empty());

    // Copies from others: two spare us for texts and private messages, one for
    // the rest and for what we cannot read to everyone.
    const auto copies = [&](Made base, unsigned n) {
        std::vector<Made> all{base};
        for (unsigned i = 0; i < n; ++i) {
            auto c = base;
            c.limit = 2;
            c.relay = static_cast<std::uint8_t>(0x60 + i);
            all.push_back(c);
        }
        return heard(all, 50).size();
    };
    Made position{};
    position.port = 3;
    auto closed_dm = dm;
    closed_dm.readable = false;
    CHECK(copies(Made{}, 1) == 1 && copies(Made{}, 2) == 0);
    CHECK(copies(dm, 1) == 1 && copies(dm, 2) == 0);
    CHECK(copies(closed_dm, 1) == 1 && copies(closed_dm, 2) == 0);
    CHECK(copies(position, 0) == 1 && copies(position, 1) == 0);
    CHECK(copies(opaque, 0) == 1 && copies(opaque, 1) == 0);

    // The sender's own repeat is no copy from others. It is passed on again
    // once ours was sent, and does not add a second one while ours waits.
    CHECK(heard({Made{}, Made{}, Made{}}, 50).size() == 1);
    CHECK(heard({Made{}, Made{}}, 12000).size() == 2);
    {
        // The repeat of a text is still a text: one copy from others does not
        // spare us, two do.
        Mesh m(1);
        m.settle();
        auto one = Made{};
        one.limit = 2;
        one.relay = 0x60;
        for (const std::size_t times : {1u, 2u, 2u}) {
            m.hand(0, frame(Made{}));
            m.run(50);
            m.hand(0, frame(one));
            m.run(50);
            if (times == 2 && m.sent(0, 0x900).size() == 2) {
                auto two = one;
                two.relay = 0x61;
                m.hand(0, frame(two));
            }
            m.run(12000);
            CHECK(m.sent(0, 0x900).size() == times);
        }
    }
    auto late = Made{};
    late.limit = 2;
    late.relay = 0x60;
    CHECK(heard({Made{}, late}, 12000).size() == 1);
    // A copy with more hops left replaces the waiting one.
    auto near = Made{};
    near.limit = 1;
    near.relay = 0x60;
    auto far = late;
    out = heard({near, far}, 50);
    CHECK(out.size() == 1 && out[0].hop_limit() == 1);
    out = heard({far, near}, 50);
    CHECK(out.size() == 1 && out[0].hop_limit() == 1);
    out = heard({near, Made{}}, 50);
    CHECK(out.size() == 1 && out[0].hop_limit() == 2);
    // Only a better copy does: equal ones count as copies from others.
    const auto by = [](Made f, std::uint8_t relay) {
        f.relay = relay;
        return f;
    };
    CHECK(heard({near, by(near, 0x61)}, 50).size() == 1);
    CHECK(heard({near, by(near, 0x61), by(near, 0x62)}, 50).empty());
    CHECK(heard({near, far, by(far, 0x61)}, 50).size() == 1);
    CHECK(heard({near, far, by(far, 0x61), by(far, 0x62)}, 50).empty());
    // Too late: it was sent already, and the better copy is not the sender's.
    CHECK(heard({near, far}, 12000).size() == 1);

    // The receiver has answered: no need any more. Only the receiver's own
    // answer, to this very message.
    Made reply{};
    reply.from = other;
    reply.to = stranger;
    reply.id = 0x901;
    reply.port = mt::port_routing;
    reply.request_id = dm.id;
    reply.limit = 0;  // so the answer itself is not passed on
    CHECK(heard({dm, reply}, 50).empty());
    auto wrong = reply;
    wrong.request_id = dm.id + 1;
    CHECK(heard({dm, wrong}, 50).size() == 1);
    wrong = reply;
    wrong.from = 0xabc53;
    CHECK(heard({dm, wrong}, 50).size() == 1);
    wrong = reply;
    wrong.to = 0xabc54;
    CHECK(heard({dm, wrong}, 50).size() == 1);

    // A weak signal comes from far away, so we are the ones to help: sooner.
    const auto wait = [](int snr) {
        std::uint64_t sum = 0;
        for (std::uint32_t i = 0; i < 20; ++i) {
            Mesh m(1);
            m.run(100000 + i * 370);
            m.air.radios[0].sent.clear();
            const auto t = m.air.now;
            Made f{};
            m.hand(0, frame(f), snr);
            while (m.sent(0, f.id).empty() && m.air.now < t + 20000)
                m.run(10);
            sum += m.air.now - t;
        }
        return sum / 20;
    };
    const auto weak = wait(-18), strong = wait(10);
    CHECK(weak > 440 && weak < 900 && strong > 2000 && strong < 7800);
}

// Busy channel: one copy from others is enough, also for a text.
void busy_channel() {
    for (const bool busy : {false, true}) {
        Mesh m(1);
        m.settle();
        for (std::uint32_t i = 0; busy && i < 30; ++i) {
            Made f{};
            f.id = 0x5000 + i;
            f.limit = 0;
            m.hand(0, frame(f));
            m.run(100);
        }
        m.hand(0, frame(Made{}));
        m.run(50);
        auto c = Made{};
        c.limit = 2;
        c.relay = 0x60;
        m.hand(0, frame(c));
        m.run(12000);
        CHECK(m.sent(0, 0x900).size() == (busy ? 0u : 1u));
        // A minute later it is quiet again.
        m.run(70000);
        auto next = Made{};
        next.id = 0x902;
        m.hand(0, frame(next));
        m.run(50);
        c.id = 0x902;
        m.hand(0, frame(c));
        m.run(12000);
        CHECK(m.sent(0, 0x902).size() == 1);
    }
}

// Answers: enough hops for the way back, and only the neighbourhood for a
// receipt that wants a receipt itself (stock sends those).
void answers() {
    const auto reply = [](Made q) {
        Mesh m(1);
        m.settle();
        q.to = Mesh::number(0);
        m.hand(0, frame(q));
        m.run(3000);
        std::vector<mt::Header> out;
        for (const auto& f : m.air.radios[0].sent)
            if (const auto h = mt::get_header(f.data()); h.to == q.from) out.push_back(h);
        return out;
    };
    Made q{};
    q.want_ack = true;
    const auto hops = [&](std::uint8_t start, std::uint8_t limit) {
        q.start = start;
        q.limit = limit;
        const auto r = reply(q);
        return r.size() == 1 && r[0].hop_start() == r[0].hop_limit() ? r[0].hop_limit() : 99;
    };
    CHECK(hops(3, 3) == 2 && hops(3, 2) == 3 && hops(3, 0) == 3 && hops(7, 2) == 5 &&
          hops(7, 0) == 7 && hops(7, 7) == 2);
    CHECK(hops(0, 3) == 3 && hops(2, 3) == 3);  // not known, or nonsense
    // Not asked for: no answer, unless we were the named next hop.
    q = Made{};
    CHECK(reply(q).empty());
    q.next_hop = Mesh::byte(0);
    auto r = reply(q);
    CHECK(r.size() == 1 && r[0].hop_limit() == 0);
    q.limit = 0;
    CHECK(reply(q).empty());
    q.limit = 3;
    q.next_hop = 0x44;
    CHECK(reply(q).empty());
    // Their receipt for our message.
    Made receipt{};
    receipt.port = mt::port_routing;
    receipt.request_id = 0x77;
    receipt.want_ack = true;
    r = reply(receipt);
    CHECK(r.size() == 1 && r[0].hop_limit() == 0 && !r[0].want_ack());
    receipt.limit = 2;
    CHECK(reply(receipt).empty());  // came through others, who tell the sender themselves
    receipt.next_hop = Mesh::byte(0);
    CHECK(reply(receipt).size() == 1);
    // Anything else that asks, like a position sent to us alone.
    Made position{};
    position.port = 3;
    position.want_ack = true;
    r = reply(position);
    CHECK(r.size() == 1 && r[0].hop_limit() == 2);

    // Asked for our node info, we send that and no receipt as well. Asked again
    // within a minute, a receipt has to do.
    {
        Mesh m(1);
        m.settle();
        Made ask{};
        ask.to = Mesh::number(0);
        ask.port = mt::port_nodeinfo;
        ask.want_ack = ask.want_response = true;
        const auto got = [&](std::uint32_t id) {
            ask.id = id;
            m.air.radios[0].sent.clear();
            m.hand(0, frame(ask));
            m.run(3000);
            std::string out;
            for (const auto& f : m.air.radios[0].sent) {
                mt::Parsed p;
                if (mt::parse(f.data(), f.size(), {}, contacts::meshtastic::long_fast, p) &&
                    p.header.to == stranger && p.data.request_id == id)
                    out += p.data.portnum == mt::port_nodeinfo ? 'i' : 'r';
            }
            return out;
        };
        CHECK(got(0x501) == "i" && got(0x502) == "r");
        m.run(50000);
        CHECK(got(0x503) == "r");
        m.run(5000);
        CHECK(got(0x504) == "i");
    }

    // Repeated because our answer was lost: the same answer again.
    Mesh m(1);
    m.settle();
    receipt = Made{};
    receipt.to = Mesh::number(0);
    receipt.port = mt::port_routing;
    receipt.request_id = 0x77;
    receipt.want_ack = true;
    for (int i = 0; i < 3; ++i) {
        m.hand(0, frame(receipt));
        m.run(5000);
    }
    CHECK(m.nodes[0]->stats().acks_repeated == 2 && m.nodes[0]->stats().acks == 1);
    std::size_t given = 0;
    for (const auto& f : m.air.radios[0].sent)
        if (const auto h = mt::get_header(f.data()); h.to == stranger)
            given += h.hop_limit() == 0 && h.hop_start() == 0;
    CHECK(given == 3);
}

// A private message that came before the sender's key is not lost: the repeat
// is read. Before v0.1.248 it counted as seen, unread, for good.
void unread_until_the_key_comes() {
    Mesh m(2, true);
    m.air.link(0, 1);
    m.settle();
    m.nodes[1]->stop();
    CHECK(m.nodes[1]->forget_identity());
    CHECK(m.nodes[1]->start(Mesh::config(1, true, true, 1), m.air.now));
    CHECK(!m.nodes[1]->knows_key(Mesh::number(0)) && m.nodes[0]->knows_key(Mesh::number(1)));
    std::vector<std::uint8_t> first;
    m.air.lose = [&](std::size_t from, std::size_t to, const auto& f) {
        if (from == 0 && first.empty() && mt::get_header(f.data()).id == 0x600) first = f;
        return to == 0 || mt::get_header(f.data()).id != 0x600;  // node 0 hears nothing back
    };
    CHECK(m.nodes[0]->send_text(Mesh::number(1), "for you", 0x600, 1));
    m.run(3000);
    REQUIRE(!first.empty());
    CHECK(m.count(1, Kind::text, 0x600) == 0 && m.nodes[1]->stats().key_naks == 1);
    m.hand(1, first);  // still without the key: the same refusal
    m.run(3000);
    CHECK(m.count(1, Kind::text, 0x600) == 0 && m.nodes[1]->stats().acks_repeated == 1);
    m.nodes[1]->restore_key(Mesh::number(0), m.nodes[0]->public_key());
    for (int i = 0; i < 2; ++i) {
        m.hand(1, first);
        m.run(3000);
        CHECK(m.count(1, Kind::text, 0x600) == 1);  // read, and only once
    }
}

// Told that the key was missing, the sender sends the message again under
// another number. A copy of the first one can be read by then as well: it is
// one message, whichever comes first (v0.1.251). The same words later are not.
void refused_and_sent_again() {
    for (const bool first_copy_first : {false, true}) {
        Mesh m(2, true);
        m.air.link(0, 1);
        m.settle();
        m.nodes[1]->stop();
        CHECK(m.nodes[1]->forget_identity());
        CHECK(m.nodes[1]->start(Mesh::config(1, true, true, 1), m.air.now));
        std::vector<std::uint8_t> first, second;
        m.air.lose = [&](std::size_t from, std::size_t, const auto& f) {
            const auto h = mt::get_header(f.data());
            if (from != 0 || h.to != Mesh::number(1) || !h.want_ack()) return false;
            if (h.id == 0x600)
                first = f;
            else
                second = f;
            return h.id != 0x600 && first_copy_first;  // held back until later
        };
        const auto texts = [&] {
            return static_cast<std::size_t>(
                std::count_if(m.events[1].begin(), m.events[1].end(),
                              [](const auto& e) { return e.kind == Kind::text; }));
        };
        CHECK(m.nodes[0]->send_text(Mesh::number(1), "for you", 0x600, 1));
        m.run(12000);
        REQUIRE(!first.empty() && !second.empty());
        CHECK(m.nodes[1]->stats().key_naks == 1 && m.nodes[1]->knows_key(Mesh::number(0)));
        CHECK(texts() == (first_copy_first ? 0u : 1u));
        m.hand(1, first);
        m.run(1000);
        CHECK(texts() == 1);
        m.hand(1, second);
        m.run(1000);
        CHECK(texts() == 1);
        m.air.lose = nullptr;
        m.run(40000);
        for (std::uint32_t id : {0x700u, 0x701u}) {
            CHECK(m.nodes[0]->send_text(Mesh::number(1), "for you", id, id));
            m.run(8000);
        }
        CHECK(texts() == 3);
    }
}

// The hourly limit of a region (EU 868: 10 %): passing on uses half of it at
// most, and a message that was on the air once does not fail for a repeat.
void hourly_limit() {
    Mesh m(1, false, 3);
    m.settle();
    std::size_t passed = 0;
    for (std::uint32_t i = 0; i < 1200; ++i) {
        Made f{};
        f.id = 0x7000 + i;
        m.hand(0, frame(f));
        m.run(2500);
        passed += m.sent(0, f.id).size();
        m.air.radios[0].sent.clear();
    }
    m.run(10000);
    const auto used = m.nodes[0]->airtime_used_us();
    CHECK(used > 170000000 && used <= 180000000 && passed < 1200);
    CHECK(m.nodes[0]->send_text(mt::broadcast, "mine still goes", 0x8000, 1));
    m.run(5000);
    CHECK(m.sent(0, 0x8000).size() == 1);
}

// A history of 128 packets: the oldest is forgotten, not the newest.
void remembers() {
    History h;
    CHECK(!h.find(1, 1));
    mt::Header p{};
    p.from = 5;
    for (std::uint32_t i = 1; i <= History::capacity; ++i) {
        p.id = i;
        h.add(p);
    }
    CHECK(h.find(5, 1) && h.find(5, History::capacity) && !h.find(6, 1));
    p.id = 1000;
    h.add(p);
    CHECK(!h.find(5, 1) && h.find(5, 2) && h.find(5, 1000));
    h.clear();
    CHECK(!h.find(5, 1000));
    Heard k{};
    CHECK(!k.has(0));
    for (std::uint8_t i = 0; i < 8; ++i)
        k.add(i);
    CHECK(k.has(1) && k.has(6) && !k.has(7) && !k.has(0));
    k.add(3);
    k.remove(3);
    CHECK(!k.has(3) && k.has(2));
    k.add(7);
    CHECK(k.has(7));
}
}  // namespace

int main() {
    across_a_line();
    two_in_a_row();
    lost_on_the_way();
    own_repeats();
    a_late_answer();
    a_crowd();
    rules();
    busy_channel();
    answers();
    unread_until_the_key_comes();
    refused_and_sent_again();
    hourly_limit();
    remembers();
    return meshable_test::summary("mesh_relay_contract");
}
