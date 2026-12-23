#include "direct_fixture_session.hpp"
#include "mt_direct_vectors.hpp"
#include <cstdlib>
#include <iostream>
#include <string>
#include "check.hpp"
using namespace dualmesh;
using namespace meshable::simulator;
int main() {
    const auto accept_sink = [](const FixtureScheduler::Attempt&) noexcept {
        return FixtureScheduler::SinkResult::accepted;
    };
    constexpr auto mt = Network::meshtastic, mc = Network::meshcore;
    constexpr std::uint32_t id = 0x01020304;
    using S = DirectFixtureSession::State;
    wire::Frame f{}, known{};
    for (auto n : {1, 127, 128, 160}) {
        const char* hex = n == 1     ? direct_vectors::text_1
                          : n == 127 ? direct_vectors::text_127
                          : n == 128 ? direct_vectors::text_128
                                     : direct_vectors::text_160;
        CHECK(wire::decode_hex(mt, hex, known) == wire::Status::ok);
        CHECK(pki::encode_direct(id, std::string(n, 'X'), f) == pki::Status::text &&
              f.bytes == known.bytes && f.length == known.length);
    }
    for (unsigned n = 0; n <= 161; ++n) {
        auto out = f;
        auto s = pki::encode_direct(id, std::string(n, 'X'), out);
        if (n && n <= 160) {
            wire::Envelope e{};
            CHECK(s == pki::Status::text && wire::inspect(out, e) == wire::Status::ok &&
                  e.sender == pki::local_node && e.destination == pki::peer_node &&
                  e.packet_id == id && e.want_ack);
        } else
            CHECK(s != pki::Status::text && out.bytes == f.bytes && out.length == f.length);
    }
    for (unsigned c = 0; c < 256; ++c) {
        auto out = f;
        const auto s = pki::encode_direct(id, std::string(1, static_cast<char>(c)), out);
        CHECK((s == pki::Status::text) == (c >= 32 && c <= 126));
        if (s != pki::Status::text) CHECK(out.bytes == f.bytes && out.length == f.length);
    }
    CHECK(pki::encode_direct(0, "X", f) != pki::Status::text);
    FixtureScheduler scheduler(group_rule(), mt);
    CHECK(scheduler.configure(direct_profile(), 0));
    pki::Receiver receiver;
    DirectFixtureSession session(scheduler, receiver);
    FixtureScheduler::Attempt out{};
    out.id = 99;
    pki::Result result{};
    wire::Frame route{};
    auto receive = [&](const char* hex, std::uint64_t rev, std::uint64_t now) {
        CHECK(wire::decode_hex(mt, hex, route) == wire::Status::ok);
        return session.receive(route, result, mt, rev, now);
    };
    CHECK(!session.schedule(id, "X", mc, 1, 0, 100));
    CHECK(session.schedule(id, "X", mt, 1, 0, 100));
    CHECK(!session.schedule(id + 1, "X", mt, 1, 0, 0));
    auto early = receive(direct_vectors::early, 1, 50);
    CHECK(early.status == pki::Status::routing && !early.matched);
    CHECK(!session.service(mt, 1, 99, true, out, accept_sink) && out.id == 99);
    CHECK(!session.service(mt, 1, 100, false, out, accept_sink) && out.id == 99);
    const auto before = session.remaining();
    CHECK(session.service(mt, 1, 101, true, out, accept_sink) && session.state() == S::awaiting);
    CHECK(wire::decode_hex(mt, direct_vectors::text_1, known) == wire::Status::ok &&
          out.frame.bytes == known.bytes && out.frame.length == known.length);
    const auto airtime = model_lora_airtime_us(
        {static_cast<std::uint16_t>(known.length), 8, 125000, 7, 1, false, true, false});
    CHECK(airtime && session.remaining() == before - *airtime);
    auto wrong = receive(direct_vectors::wrong, 1, 102);
    CHECK(wrong.status == pki::Status::routing && !wrong.matched);
    CHECK(wire::decode_hex(mt, direct_vectors::match, route) == wire::Status::ok);
    route.bytes[16] ^= 1;
    auto bad = session.receive(route, result, mt, 1, 103);
    CHECK(bad.status == pki::Status::authentication_failed && !bad.matched);
    auto matched = receive(direct_vectors::match, 1, 104);
    CHECK(matched.status == pki::Status::routing && matched.matched &&
          session.state() == S::matched && session.reason() == 3);
    auto replay = receive(direct_vectors::match, 1, 105);
    CHECK(replay.status == pki::Status::replay && !replay.matched);
    CHECK(!session.schedule(id, "X", mt, 1, 106, 0));
    CHECK(session.schedule(id + 1, "X", mt, 1, 2000000, 100));
    session.advance(mc, 2, 2000001);
    CHECK(session.state() == S::canceled);
    CHECK(!session.schedule(id + 1, "X", mt, 3, 2000002, 0));
    CHECK(session.schedule(id + 2, "X", mt, 3, 2000002, 0));
    CHECK(session.service(mt, 3, 2000002, true, out, accept_sink));
    auto late = receive(direct_vectors::late, 3, 7000002);
    CHECK(late.status == pki::Status::routing && !late.matched && session.state() == S::expired);
    CHECK(session.schedule(id + 3, "X", mt, 3, 7000002, 10));
    CHECK(session.cancel() && !session.cancel());
    CHECK(session.schedule(id + 4, "X", mt, 3, 7000002, 0));
    CHECK(!session.service(mt, 3, 12000002, true, out, accept_sink) &&
          session.state() == S::expired);
    CHECK(session.schedule(id + 5, "X", mt, 3, 12000002, 0));
    CHECK(!session.service(mt, 3, 12000001, true, out, accept_sink) &&
          session.state() == S::rejected);
    CHECK(!session.schedule(id + 6, "X", mt, 3, 12000003, 0));
    FixtureScheduler other(direct_rule());
    CHECK(other.configure(direct_profile(), 0));
    pki::Receiver other_rx;
    DirectFixtureSession exhausted(other, other_rx);
    CHECK(exhausted.schedule(UINT32_MAX, "X", mt, 9, 0, 0) && exhausted.cancel());
    CHECK(!exhausted.schedule(UINT32_MAX, "X", mt, 9, 1, 0));
    FixtureScheduler replaced(direct_rule());
    CHECK(replaced.configure(direct_profile(), 0));
    pki::Receiver replaced_rx;
    DirectFixtureSession old(replaced, replaced_rx);
    CHECK(old.schedule(id, "X", mt, 1, 0, 0));
    const auto first_ticket = replaced.pending_id();
    CHECK(replaced.cancel());
    CHECK(replaced.schedule(known, EmissionIntent::user, 1, 0, 0, 100));
    CHECK(replaced.pending_id() != first_ticket);
    CHECK(!old.service(mt, 1, 0, true, out, accept_sink) && old.state() == S::canceled &&
          replaced.pending());
    CHECK(replaced.service(mt, 1, 0, true, out, accept_sink) == FixtureScheduler::State::admitted);
    std::cout << "Public direct outgoing 4 fixed vectors, 162 lengths, 256 byte values, exact "
                 "admission and response lifecycle passed\n";
    return meshable_test::summary("direct_fixture_session");
}
