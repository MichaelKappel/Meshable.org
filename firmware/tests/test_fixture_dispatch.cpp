#include "direct_fixture_session.hpp"
#include "mc_group_fixture.hpp"
#include "mt_direct_vectors.hpp"
#include <cstdlib>
#include <iostream>
#include "check.hpp"
using namespace dualmesh;
using namespace meshable::simulator;
using F = FixtureScheduler;
using R = F::SinkResult;
using S = F::State;
using D = DirectFixtureSession::State;
constexpr auto mc = Network::meshcore, mt = Network::meshtastic;
constexpr auto id = 0x01020304u;
class FailedReplay final : public pki::ReplayStore {
public:
    pki::StoreState load(pki::ReplayState&) noexcept override { return pki::StoreState::ready; }
    bool initialize() noexcept override { return false; }
    bool append(const pki::ReplayState&, std::uint32_t) noexcept override {
        ++writes;
        return false;
    }
    unsigned writes{};
};
int main() {
    wire::Frame group{}, direct{}, response{};
    CHECK(mc_group::encode(1, "F: x", group) == mc_group::Status::accepted);
    CHECK(pki::encode_direct(id, "X", direct) == pki::Status::text);
    CHECK(wire::decode_hex(mt, direct_vectors::match, response) == wire::Status::ok);
    unsigned cases = 0;
    // Every intent, network, outcome. The callback sees the charged exact
    // immutable frame once. Neither rejection nor uncertainty returns it.
    for (auto n : {mc, mt})
        for (auto intent : {EmissionIntent::user, EmissionIntent::ack, EmissionIntent::relay,
                            EmissionIntent::timer})
            for (auto outcome : {R::accepted, R::rejected, R::uncertain, static_cast<R>(255)}) {
                F f(group_rule(), mt);
                const auto profile = n == mc ? group_profile() : direct_profile();
                const auto frame = n == mc ? group : direct;
                CHECK(f.configure(profile, 0));
                const auto budget = f.remaining();
                F::Attempt out{};
                out.id = 99;
                const auto charge = model_lora_airtime_us({static_cast<std::uint16_t>(frame.length),
                                                           8, 125000, 7, 1, false, true, false});
                CHECK(charge);
                CHECK(f.schedule(frame, intent, 1, 0, 10, 100));
                const auto ticket = f.pending_id();
                unsigned calls = 0;
                auto sink = [&](const F::Attempt& a) noexcept {
                    ++calls;
                    CHECK(a.id == ticket && a.intent == intent && a.frame.bytes == frame.bytes &&
                          a.frame.length == frame.length && a.frame.network == n);
                    CHECK(!f.pending() && f.remaining() == budget - *charge);
                    CHECK(!f.configure(profile, 10) && !f.schedule(frame, intent, 1, 10, 0, 100) &&
                          !f.cancel() && !f.advance(10));
                    F::Attempt nested{};
                    CHECK(f.service(n, 1, 10, true, nested, [](const F::Attempt&) noexcept {
                        std::abort();
                        return R::accepted;
                    }) == S::rejected);
                    return outcome;
                };
                CHECK(f.service(n, 1, 9, true, out, sink) == S::waiting &&
                      f.service(n, 1, 10, false, out, sink) == S::waiting && calls == 0 &&
                      out.id == 99 && f.remaining() == budget);
                auto state = f.service(n, 1, 10, true, out, sink);
                CHECK(calls == 1 && !f.pending() && f.remaining() == budget - *charge);
                if (outcome == R::accepted)
                    CHECK(state == S::admitted && out.id == ticket &&
                          out.frame.bytes == frame.bytes);
                else
                    CHECK(out.id == 99 &&
                          state == (outcome == R::rejected ? S::sink_rejected : S::sink_uncertain));
                if (outcome == R::accepted || outcome == R::rejected) {
                    CHECK(f.service(n, 1, 10, true, out, sink) == S::idle && calls == 1);
                    CHECK(f.configure(n == mc ? direct_profile() : group_profile(), 10) &&
                          f.remaining() == budget - *charge);
                    CHECK(f.schedule(n == mc ? direct : group, intent, 2, 10, 0, 100));
                    CHECK(f.service(n == mc ? mt : mc, 2, 10, true, out, sink) == S::rejected &&
                          calls == 1);
                } else
                    CHECK(!f.configure(n == mc ? direct_profile() : group_profile(), 10) &&
                          !f.schedule(frame, intent, 1, 10, 0, 100) && calls == 1);
                ++cases;
            }
    // A sink can report uncertainty during execution even if it returns an
    // accepted result. Re-entry must not restore authority.
    {
        F f(group_rule(), mt);
        CHECK(f.configure(group_profile(), 0) &&
              f.schedule(group, EmissionIntent::user, 1, 0, 0, 10));
        F::Attempt out{};
        out.id = 99;
        CHECK(f.service(mc, 1, 0, true, out,
                        [&](const F::Attempt&) noexcept {
                            f.uncertain();
                            return R::accepted;
                        }) == S::sink_uncertain &&
              out.id == 99 && !f.configure(direct_profile(), 1));
    }
    // Direct correlation owns exactly one receiver and never takes raw decoded
    // RoutingData from a caller. Early/failed sink, replay, wrong lifecycle,
    // corrupt auth and failed durable ingress cannot open a response match.
    for (auto outcome : {R::accepted, R::rejected, R::uncertain}) {
        F f(group_rule(), mt);
        CHECK(f.configure(direct_profile(), 0));
        pki::Receiver rx;
        DirectFixtureSession d(f, rx);
        F::Attempt out{};
        out.id = 99;
        pki::Result result{};
        CHECK(d.schedule(id, "X", mt, 1, 0, 0));
        unsigned calls = 0;
        const auto success = d.service(mt, 1, 0, true, out, [&](const F::Attempt& a) noexcept {
            ++calls;
            CHECK(a.frame.bytes == direct.bytes);
            CHECK(!d.cancel() && !d.schedule(id + 1, "X", mt, 1, 0, 0));
            CHECK(d.receive(response, result, mt, 1, 0).status == pki::Status::bad_frame &&
                  rx.accepted() == 0);
            return outcome;
        });
        CHECK(calls == 1 && success == (outcome == R::accepted) && d.highest_id() == id);
        CHECK(d.state() == (outcome == R::accepted   ? D::awaiting
                            : outcome == R::rejected ? D::sink_rejected
                                                     : D::sink_uncertain));
        auto ingress = d.receive(response, result, mt, 1, 1);
        CHECK(ingress.status == pki::Status::routing && ingress.matched == success &&
              rx.accepted() == 1);
        CHECK(d.receive(response, result, mt, 1, 2).status == pki::Status::replay);
        CHECK(!d.schedule(id, "X", mt, 1, 3, 0));
    }
    {
        F f(direct_rule());
        CHECK(f.configure(direct_profile(), 0));
        FailedReplay store;
        pki::Receiver rx(&store);
        DirectFixtureSession d(f, rx);
        F::Attempt out{};
        pki::Result result{};
        result.routing.request_id = 99;
        CHECK(
            d.schedule(id, "X", mt, 1, 0, 0) &&
            d.service(mt, 1, 0, true, out, [](const F::Attempt&) noexcept { return R::accepted; }));
        auto blocked = d.receive(response, result, mt, 1, 1);
        CHECK(blocked.status == pki::Status::storage_blocked && !blocked.matched &&
              result.routing.request_id == 99 && store.writes == 1 && rx.accepted() == 0 &&
              d.state() == D::awaiting);
        CHECK(d.receive(response, result, mt, 1, 2).status == pki::Status::storage_blocked &&
              store.writes == 1);
    }
    {
        F f(direct_rule());
        CHECK(f.configure(direct_profile(), 0));
        pki::Receiver rx;
        DirectFixtureSession d(f, rx);
        F::Attempt out{};
        pki::Result result{};
        CHECK(
            d.schedule(id, "X", mt, 1, 0, 0) &&
            d.service(mt, 1, 0, true, out, [](const F::Attempt&) noexcept { return R::accepted; }));
        CHECK(d.receive(response, result, mc, 2, 1).status == pki::Status::bad_frame &&
              rx.accepted() == 0 && d.state() == D::canceled);
        const auto next = d.receive(response, result, mt, 3, 2);
        CHECK(next.status == pki::Status::routing && !next.matched && rx.accepted() == 1);
    }
    {
        F f(direct_rule());
        const auto now = UINT64_MAX - DirectFixtureSession::response_window;
        CHECK(f.configure(direct_profile(), now));
        pki::Receiver rx;
        DirectFixtureSession d(f, rx);
        F::Attempt out{};
        CHECK(d.schedule(id, "X", mt, 1, now, 0));
        CHECK(!d.service(mt, 1, now + 1, true, out,
                         [](const F::Attempt&) noexcept {
                             std::abort();
                             return R::accepted;
                         }) &&
              d.state() == D::rejected && !f.pending());
    }
    std::cout << cases
              << " dispatch outcome combinations, exact callback/re-entry/no retry, bound ingress "
                 "and failed replay commit passed\n";
    return meshable_test::summary("fixture_dispatch");
}
