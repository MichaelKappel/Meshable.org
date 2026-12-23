#include "fixture_scheduler.hpp"
#include "mc_group_fixture.hpp"
#include <cstdlib>
#include <iostream>
#include "check.hpp"
using namespace dualmesh;
using namespace meshable::simulator;
int main() {
    const auto accept_sink = [](const FixtureScheduler::Attempt&) noexcept {
        return FixtureScheduler::SinkResult::accepted;
    };
    using S = FixtureScheduler::State;
    wire::Frame frame{};
    CHECK(mc_group::encode(1, "F: x", frame) == mc_group::Status::accepted);
    FixtureScheduler gate(group_rule());
    FixtureScheduler::Attempt out{};
    out.id = 99;
    const auto budget = gate.remaining();
    CHECK(!gate.schedule(frame, EmissionIntent::user, 1, 0, 10, 100));
    CHECK(gate.configure(group_profile(), 0));
    CHECK(!gate.schedule(frame, static_cast<EmissionIntent>(255), 1, 0, 10, 100));
    CHECK(!gate.schedule(frame, EmissionIntent::user, UINT64_MAX, 0, 10, 100));
    CHECK(!gate.schedule(frame, EmissionIntent::user, 1, 0, UINT64_MAX, 100));
    CHECK(gate.schedule(frame, EmissionIntent::user, 1, 0, 10, 100));
    CHECK(!gate.schedule(frame, EmissionIntent::user, 1, 0, 0, 100));
    CHECK(gate.service(Network::meshcore, 1, 9, true, out, accept_sink) == S::waiting &&
          out.id == 99 && gate.remaining() == budget);
    CHECK(gate.service(Network::meshcore, 1, 10, false, out, accept_sink) == S::waiting &&
          out.id == 99);
    CHECK(gate.service(Network::meshcore, 3, 10, true, out, accept_sink) == S::stale &&
          out.id == 99 && !gate.pending());
    CHECK(gate.schedule(frame, EmissionIntent::user, 3, 10, 0, 1));
    CHECK(gate.service(Network::meshcore, 3, 11, true, out, accept_sink) == S::expired &&
          out.id == 99);
    CHECK(gate.schedule(frame, EmissionIntent::user, 3, 11, 0, 1) && gate.cancel() &&
          !gate.cancel());
    std::uint64_t now = 1000;
    const auto exact = model_lora_airtime_us(
        {static_cast<std::uint16_t>(frame.length), 8, 125000, 7, 1, false, true, false});
    CHECK(exact);
    for (auto intent : {EmissionIntent::user, EmissionIntent::ack, EmissionIntent::relay,
                        EmissionIntent::timer}) {
        auto mutable_frame = frame;
        CHECK(gate.schedule(mutable_frame, intent, 3, now, 0, 100));
        mutable_frame.bytes.fill(0);
        const auto before = gate.remaining();
        CHECK(gate.service(Network::meshcore, 3, now, true, out, accept_sink) == S::admitted &&
              out.frame.bytes == frame.bytes && out.frame.length == frame.length &&
              out.intent == intent && gate.remaining() == before - *exact);
        CHECK(gate.service(Network::meshcore, 3, now, true, out, accept_sink) == S::idle);
        CHECK(gate.schedule(frame, intent, 3, now, 0, 100));
        CHECK(gate.service(Network::meshcore, 3, now, true, out, accept_sink) == S::rejected &&
              !gate.pending());
        now += *exact;
    }
    CHECK(gate.schedule(frame, EmissionIntent::user, 3, now, 0, 100));
    CHECK(gate.service(Network::meshtastic, 3, now, true, out, accept_sink) == S::stale);
    CHECK(gate.schedule(frame, EmissionIntent::user, 3, now, 0, 100));
    CHECK(gate.configure(group_profile(), now) && !gate.pending());
    CHECK(gate.service(Network::meshcore, 3, now - 1, true, out, accept_sink) == S::rejected &&
          !gate.configure(group_profile(), now));
    // Same explicitly synthetic rule, one modeled radio ledger and queue.
    FixtureScheduler shared(group_rule(), Network::meshtastic);
    CHECK(shared.configure(group_profile(), 0));
    wire::Frame mt{};
    CHECK(wire::decode_hex(Network::meshtastic, "8877665544332211010000000300000001", mt) ==
          wire::Status::ok);
    CHECK(!shared.schedule(mt, EmissionIntent::user, 1, 0, 0, 100));
    CHECK(shared.schedule(frame, EmissionIntent::user, 1, 0, 0, 100));
    CHECK(shared.service(Network::meshcore, 1, 0, true, out, accept_sink) == S::admitted);
    const auto charged = shared.remaining();
    CHECK(charged < budget);
    CHECK(shared.configure(direct_profile(), 0) && shared.remaining() == charged);
    CHECK(!shared.schedule(frame, EmissionIntent::user, 2, 0, 0, 100));
    CHECK(shared.schedule(mt, EmissionIntent::user, 2, 0, 0, 100));
    CHECK(shared.service(Network::meshtastic, 2, 0, true, out, accept_sink) == S::rejected &&
          shared.remaining() == charged);
    CHECK(shared.schedule(mt, EmissionIntent::user, 2, *exact, 0, 100));
    CHECK(shared.service(Network::meshtastic, 2, *exact, true, out, accept_sink) == S::admitted &&
          out.frame.bytes == mt.bytes);
    const auto twice = shared.remaining();
    CHECK(twice < charged);
    CHECK(shared.configure(group_profile(), *exact) && shared.remaining() == twice);
    CHECK(shared.schedule(frame, EmissionIntent::user, 3, *exact, 0, 100));
    CHECK(shared.service(Network::meshcore, 3, *exact, true, out, accept_sink) == S::rejected &&
          shared.remaining() == twice);
    CHECK(shared.advance(10000000 + *exact) && shared.remaining() == budget - (charged - twice));
    FixtureScheduler invalid(group_rule(), static_cast<Network>(255));
    CHECK(!invalid.configure(group_profile(), 0));
    FixtureScheduler duplicate(group_rule(), Network::meshcore);
    CHECK(!duplicate.configure(group_profile(), 0));
    std::cout << "Exact owned frame, all four synthetic labels, one-shot charge, no retry, "
                 "stale/cancel/expiry/rollback passed\n";
    return meshable_test::summary("fixture_scheduler");
}
