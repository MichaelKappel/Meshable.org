#include "dualmesh/regional_admission.hpp"
#include <cstdlib>
#include <iostream>
#include <string>
#include <type_traits>
#include "check.hpp"
using namespace dualmesh;
constexpr std::uint64_t duration = 25856, window = 200000;
// Fictitious band around 1 MHz, not a real regional profile.
SyntheticRadioRule rule() {
    return {1,
            2,
            3,
            4,
            5,
            6,
            7,
            Network::meshcore,
            1000000,
            2000000,
            125000,
            50000,
            3 * duration,
            1000,
            1200,
            true,
            window,
            10000000,
            100};
}
SyntheticRadioProfile profile() {
    return {1,       2,      3,      4,     5,    6,    7,    Network::meshcore,
            1062500, 125000, 125000, 1000,  300,  100,  true, true,
            8,       7,      1,      false, true, false};
}
struct Fake final : IProtocol {
    SyntheticRegionalAdmission* gate{};
    unsigned sent{}, serviced{};
    Network n;
    bool ambiguous{}, fail_stop{}, fault{}, revoke{}, revoke_on_submit{};
    std::uint64_t now{}, sequence{};
    explicit Fake(Network network) : n(network) {}
    Network network() const noexcept override { return n; }
    bool start() noexcept override { return true; }
    bool stop() noexcept override { return !fail_stop; }
    std::uint32_t tx_epoch() const noexcept override { return gate ? gate->epoch() : 0; }
    Error admit_tx(const Message& m) noexcept override {
        if (!gate) return Error::invalid;
        auto result = gate->admit(m.tx_epoch, m.network, std::string_view("\0", 1), now,
                                  {m.tx_epoch, ++sequence, now});
        if (revoke && result == Error::none) gate->configure(profile());
        return result;
    }
    Error submit(const Message&) noexcept override {
        ++sent;
        if (revoke_on_submit) gate->configure(profile());
        return ambiguous ? Error::uncertain : Error::none;
    }
    void tx_uncertain() noexcept override {
        if (gate) gate->uncertain();
    }
    ServiceState service(DecodedMessage& m) noexcept override {
        ++serviced;
        if (fault) return ServiceState::fault;
        m.sender.assign("peer");
        m.text.assign("rx");
        return ServiceState::received;
    }
};
void airtime() {
    CHECK(model_lora_airtime_us({33, 8, 125000, 12, 1, false, true, true}) == 1810432);
    CHECK(model_lora_airtime_us({33, 8, 125000, 7, 1, false, true, false}) == 71936);
    CHECK(model_lora_airtime_us({24, 8, 125000, 10, 1, false, true, false}) == 370688);
    CHECK(model_lora_airtime_us({235, 8, 500000, 8, 1, false, true, false}) == 163968);
    CHECK(model_lora_airtime_us({40, 16, 250000, 11, 1, false, true, false}) == 559104);
    CHECK(model_lora_airtime_us({40, 16, 500000, 11, 4, false, true, false}) == 377856);
    CHECK(!model_lora_airtime_us({33, 8, 125000, 12, 1, false, true, false}));
    CHECK(!model_lora_airtime_us({33, 8, 125000, 5, 1, false, true, false}));
    CHECK(!model_lora_airtime_us({33, 8, 0, 7, 1, false, true, false}));
}
void constraints() {
    auto r = rule();
    auto p = profile();
    SyntheticRegionalAdmission gate(r);
    CHECK(!gate.arm(0));
    CHECK(gate.configure(p));
    CHECK(gate.arm(0));
    auto epoch = gate.epoch();
    CHECK(gate.admit(epoch, Network::meshcore, std::string(255, 'x'), 0, {epoch, 1, 0}) ==
          Error::invalid);  // dwell
    CHECK(gate.admit(epoch, Network::meshcore, std::string(256, 'x'), 0, {epoch, 1, 0}) ==
          Error::invalid);
    CHECK(gate.admit(epoch, Network::meshcore, "", 0, {epoch, 1, 0}) == Error::invalid);
    CHECK(gate.admit(epoch, Network::meshtastic, "x", 0, {epoch, 1, 0}) == Error::invalid);
    CHECK(gate.admit(epoch, Network::meshcore, "x", 0) == Error::invalid);
    auto bad = p;
    bad.center_hz--;
    CHECK(!gate.configure(bad));
    CHECK(!gate.arm(0));
    bad = p;
    bad.center_hz = UINT64_MAX;
    CHECK(!gate.configure(bad));
    bad = p;
    bad.hardware = 99;
    CHECK(!gate.configure(bad));
    bad = p;
    bad.rule_revision = 3;
    CHECK(!gate.configure(bad));
    bad = p;
    bad.occupied_evidence = false;
    CHECK(!gate.configure(bad));
    bad = p;
    bad.gain_mdbi = 301;
    CHECK(!gate.configure(bad));
    bad = p;
    bad.jurisdiction = 0;
    CHECK(!gate.configure(bad));
    bad = p;
    bad.spreading_factor = 6;
    CHECK(!gate.configure(bad));
    bad = p;
    bad.nominal_bw_hz = UINT64_MAX;
    CHECK(!gate.configure(bad));
    CHECK(gate.configure(p));
    CHECK(gate.arm(0));
    CHECK(gate.admit(epoch, Network::meshcore, "x", 0, {epoch, 1, 0}) == Error::invalid);
}
void budget() {
    static_assert(!std::is_copy_constructible<SyntheticRegionalAdmission>::value,
                  "ledger must not copy");
    auto r = rule();
    auto p = profile();
    SyntheticRegionalAdmission gate(r);
    CHECK(gate.configure(p));
    CHECK(gate.arm(100));
    auto e = gate.epoch();
    auto admit = [&](std::uint64_t now, std::uint64_t seq, std::uint64_t observed) {
        return gate.admit(e, Network::meshcore, "x", now, {e, seq, observed});
    };
    CHECK(admit(100, 1, 99) == Error::invalid);   // predates arm
    CHECK(admit(201, 1, 100) == Error::invalid);  // old access
    CHECK(admit(201, 1, 202) == Error::invalid);  // future observation
    CHECK(admit(201, 1, 201) == Error::none);
    CHECK(gate.remaining() == 2 * duration);
    CHECK(admit(202, 2, 202) == Error::invalid);  // overlap
    const auto second = 201 + duration;
    CHECK(admit(second, 1, second) == Error::invalid);      // reused sequence
    CHECK(admit(second, 2, second - 1) == Error::invalid);  // before prior modeled end
    CHECK(admit(second, 2, second) == Error::none);
    const auto third = second + duration;
    CHECK(admit(third, 3, third) == Error::none && gate.remaining() == 0);
    CHECK(admit(third + duration, 4, third + duration) == Error::invalid);
    const auto release = second + window;
    CHECK(gate.advance(release - 1) && gate.remaining() == 0);
    CHECK(gate.configure(p) && gate.arm(release - 1));
    CHECK(gate.remaining() == 0);
    e = gate.epoch();
    CHECK(gate.advance(release) && gate.remaining() == duration);
    CHECK(admit(release, 3, release) ==
          Error::invalid);  // sequence does not reset on profile change
    CHECK(admit(release, 4, release) == Error::none && gate.remaining() == 0);
    CHECK(!gate.advance(release - 1) && gate.epoch() == 0);  // rollback terminal
    CHECK(gate.configure(p) && !gate.arm(release + 1));
    r.valid_until_us = duration + 100;
    SyntheticRegionalAdmission exp(r);
    CHECK(exp.configure(p) && exp.arm(101));
    e = exp.epoch();
    CHECK(exp.admit(e, Network::meshcore, "x", 101, {e, 1, 101}) ==
          Error::invalid);  // would end after expiry
    CHECK(!exp.advance(r.valid_until_us) && !exp.arm(r.valid_until_us));
    r.valid_until_us = UINT64_MAX;
    SyntheticRegionalAdmission overflow(r);
    CHECK(overflow.configure(p) && overflow.arm(UINT64_MAX - duration));
    e = overflow.epoch();
    CHECK(overflow.admit(e, Network::meshcore, "x", UINT64_MAX - duration,
                         {e, 1, UINT64_MAX - duration}) ==
          Error::invalid);  // charge horizon overflow
    r = rule();
    r.window_us = 1000000;
    r.budget_us = 1000000;
    r.require_access_evidence = false;
    SyntheticRegionalAdmission ring(r);
    CHECK(ring.configure(p) && ring.arm(0));
    e = ring.epoch();
    for (std::size_t i = 0; i < ring.history_capacity; i++)
        CHECK(ring.admit(e, Network::meshcore, "x", i * duration) == Error::none);
    CHECK(ring.admit(e, Network::meshcore, "x", ring.history_capacity * duration) ==
          Error::invalid);  // bounded ledger full
    CHECK(ring.admit(e, Network::meshcore, "x", duration + r.window_us) ==
          Error::none);  // freed exact head, wrap
    CHECK(ring.advance(2 * duration + r.window_us));
    CHECK(ring.remaining() == r.budget_us - 15 * duration);
}
void integration() {
    auto r = rule();
    auto p = profile();
    SyntheticRegionalAdmission gate(r);
    CHECK(gate.configure(p) && gate.arm(0));
    Fake mc(Network::meshcore), mt(Network::meshtastic);
    MessagingService service(mc, mt);
    Outcome out{};
    CHECK(service.activate(Network::meshcore) == Error::none);
    CHECK(service.enqueue(Network::meshcore, "peer", "unset").error == Error::none);
    mc.gate = &gate;
    CHECK(service.pump(out) && out.delivery == Delivery::failed && mc.sent == 0);
    CHECK(service.enqueue(Network::meshcore, "peer", "stale").error == Error::none);
    CHECK(gate.configure(p) && gate.arm(0));
    CHECK(service.pump(out) && out.delivery == Delivery::failed && mc.sent == 0);
    for (unsigned i = 0; i < 3; i++) {
        mc.now = i * duration;
        CHECK(service.enqueue(Network::meshcore, "peer", "new").error == Error::none);
        CHECK(service.pump(out) && out.delivery == Delivery::submitted);
    }
    mc.now = 3 * duration;
    CHECK(gate.remaining() == 0);
    CHECK(service.enqueue(Network::meshcore, "peer", "exhausted").error == Error::none);
    CHECK(service.pump(out) && out.delivery == Delivery::failed && mc.sent == 3);
    CHECK(gate.configure(p) && gate.arm(mc.now) && gate.remaining() == 0);
    Network n{};
    DecodedMessage decoded{};
    CHECK(service.service_active(n, decoded) == ServiceState::received &&
          decoded.text.view() == "rx");
    CHECK(service.pending() == 0 && service.shutdown() == Error::none);
    SyntheticRegionalAdmission fresh(r);
    CHECK(fresh.configure(p) && fresh.arm(0));
    mc.gate = &fresh;
    mc.now = 0;
    CHECK(service.activate(Network::meshcore) == Error::none);
    CHECK(service.enqueue(Network::meshcore, "peer", "revoked during admission").error ==
          Error::none);
    mc.revoke = true;
    CHECK(service.pump(out) && out.delivery == Delivery::failed && mc.sent == 3);
    mc.revoke = false;
    mc.now = duration;
    CHECK(fresh.arm(mc.now));
    CHECK(service.enqueue(Network::meshcore, "peer", "ambiguous").error == Error::none);
    CHECK(service.enqueue(Network::meshcore, "peer", "no replay").error == Error::none);
    mc.ambiguous = true;
    mc.fail_stop = true;
    CHECK(service.pump(out) && out.delivery == Delivery::uncertain);
    CHECK(service.release_pending() && !fresh.arm(mc.now) && service.pending() == 1);
    CHECK(service.activate(Network::meshtastic) == Error::transport);
    mc.fail_stop = false;
    mc.ambiguous = false;
    CHECK(service.shutdown() == Error::none);
    CHECK(service.activate(Network::meshcore) == Error::none);
    CHECK(service.pump(out) && out.delivery == Delivery::failed);
    CHECK(service.pending() == 0 && service.shutdown() == Error::none);
    SyntheticRegionalAdmission after(r);
    CHECK(after.configure(p) && after.arm(0));
    mc.gate = &after;
    CHECK(service.activate(Network::meshcore) == Error::none);
    mc.fault = true;
    CHECK(service.service_active(n, decoded) == ServiceState::fault && !after.arm(0) &&
          !service.online());
}
// Connect the real synthetic regional budget owner rather than only a fake
// integer grant. A profile reconfiguration cannot erase a charge or allow a
// held message to inherit the new grant.
void grant_continuity() {
    auto r = rule();
    auto p = profile();
    SyntheticRegionalAdmission gate(r, Network::meshtastic);
    CHECK(gate.configure(p) && gate.arm(0));
    Fake mc(Network::meshcore), mt(Network::meshtastic);
    mc.gate = mt.gate = &gate;
    MessagingService service(mc, mt);
    Outcome out{};
    CHECK(service.activate(Network::meshcore) == Error::none);
    service.hold_tx();
    const auto old = service.enqueue(Network::meshcore, "peer", "old grant");
    CHECK(old.error == Error::none);
    auto review = service.review_tx_resume();
    CHECK(review && review->meshtastic_epoch == gate.epoch() &&
          review->meshcore_epoch == gate.epoch());
    CHECK(gate.configure(p) && gate.arm(0) && !service.resume_tx(*review) && service.tx_held());
    review = service.review_tx_resume();
    CHECK(review && service.resume_tx(*review));
    CHECK(service.pump_step(out) == PumpState::completed && out.id == old.id &&
          out.error == Error::invalid && mc.sent == 0 && gate.remaining() == r.budget_us);
    const auto fresh = service.enqueue(Network::meshcore, "peer", "new grant");
    CHECK(fresh.error == Error::none);
    mc.revoke_on_submit = true;
    CHECK(service.pump_step(out) == PumpState::completed && out.id == fresh.id &&
          out.delivery == Delivery::uncertain && mc.sent == 1);
    CHECK(!service.online() && gate.epoch() == 0 && !gate.arm(0) &&
          gate.remaining() == r.budget_us - duration);
    CHECK(service.pump_step(out) == PumpState::idle && mc.sent == 1 && service.pending() == 0);
    // A shared owner cannot acquire a new budget by switching network after loss.
    p.network = Network::meshtastic;
    CHECK(gate.configure(p) && !gate.arm(duration) && gate.remaining() == r.budget_us - duration);
    CHECK(service.shutdown() == Error::none);
}
void envelope_admission() {
    for (auto n : {Network::meshcore, Network::meshtastic}) {
        auto r = rule();
        auto p = profile();
        r.network = n;
        p.network = n;
        r.dwell_us = 100000;
        r.budget_us = 400000;
        r.window_us = 500000;
        SyntheticRegionalAdmission gate(r);
        CHECK(gate.configure(p));
        wire::Frame frame{};
        const auto fixture =
            n == Network::meshcore ? "0100aa" : "78563412efcdab9004030201bb123456aa";
        CHECK(wire::decode_hex(n, fixture, frame) == wire::Status::ok);
        CHECK(gate.admit_frame(0, EmissionIntent::user, frame, 0) == Error::invalid);
        CHECK(gate.arm(0));
        const auto epoch = gate.epoch();
        const auto cost = model_lora_airtime_us(
            {static_cast<std::uint16_t>(frame.length), 8, 125000, 7, 1, false, true, false});
        CHECK(cost);
        auto malformed = frame;
        malformed.length = SIZE_MAX;
        CHECK(gate.admit_frame(epoch, EmissionIntent::user, malformed, 0, {epoch, 1, 0}) ==
              Error::invalid);
        CHECK(gate.admit_frame(epoch, static_cast<EmissionIntent>(255), frame, 0, {epoch, 1, 0}) ==
              Error::invalid);
        CHECK(gate.remaining() == r.budget_us);
        std::uint64_t now = 0, seq = 0;
        for (auto intent : {EmissionIntent::user, EmissionIntent::ack, EmissionIntent::relay,
                            EmissionIntent::timer}) {
            ++seq;
            CHECK(gate.admit_frame(epoch, intent, frame, now, {epoch, seq, now}) == Error::none);
            CHECK(gate.remaining() == r.budget_us - seq * (*cost));
            CHECK(gate.admit_frame(epoch, intent, frame, now, {epoch, seq + 1, now}) ==
                  Error::invalid);
            now += *cost;
        }
        CHECK(gate.admit_frame(epoch, EmissionIntent::timer, frame, now, {epoch, seq, now}) ==
              Error::invalid);
        CHECK(gate.admit_frame(epoch, EmissionIntent::user, malformed, 0) == Error::invalid);
        CHECK(gate.epoch() == 0 && !gate.arm(now));
    }
}
int main() {
    airtime();
    constraints();
    budget();
    integration();
    grant_continuity();
    envelope_admission();
    return meshable_test::summary("regional_admission");
}
