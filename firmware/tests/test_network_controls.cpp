#include "app/frame.hpp"
#include "app/runtime.hpp"
#include <cstdlib>
#include <iostream>
#include "check.hpp"
using namespace dualmesh;
using namespace meshable;
using namespace pager_app;
class Radio final : public IProtocol {
public:
    explicit Radio(Network n) : n_(n) {}
    Network network() const noexcept override { return n_; }
    bool start() noexcept override {
        ++starts;
        return true;
    }
    bool stop() noexcept override {
        ++stops;
        return !fail_stop;
    }
    std::uint32_t tx_epoch() const noexcept override { return 1; }
    Error admit_tx(const Message&) noexcept override { return Error::none; }
    Error submit(const Message& m) noexcept override {
        ++submits;
        last = m.id;
        return Error::none;
    }
    ServiceState service(DecodedMessage& d) noexcept override {
        ++services;
        if (fault) return ServiceState::fault;
        if (!rx) return ServiceState::idle;
        rx = false;
        (void)d.sender.assign("peer");
        (void)d.text.assign("overlay RX");
        return ServiceState::received;
    }
    unsigned starts{}, stops{}, submits{}, services{}, last{};
    bool fail_stop{}, fault{}, rx{};

private:
    Network n_;
};
class Power final : public pager_power::RegisterIo, public pager_gauge::WordReader {
public:
    bool read(std::uint8_t, std::uint8_t&) noexcept override { return false; }
    bool write(std::uint8_t, std::uint8_t) noexcept override { return false; }
    bool read(std::uint8_t, std::uint8_t&, std::uint8_t&) noexcept override { return false; }
};
class Alert final : public MessageAlert {
public:
    bool request(Network) noexcept override {
        ++requests;
        return true;
    }
    void set_muted(bool v) noexcept override { muted = v; }
    void service() noexcept override { ++services; }
    unsigned requests{}, services{};
    bool muted{};
};
int main() {
    Radio mt(Network::meshtastic), mc(Network::meshcore);
    MessagingService m(mt, mc);
    Inbox in;
    Power p;
    Alert alert;
    pager_monitor::Monitor monitor(p, p);
    Workspace w;
    Shell sh(m, in, monitor, &w);
    Controller c(sh);
    Runtime run(sh, c, m, in, alert);
    auto tap = [&](Action a) {
        auto r = c.key(1, true, a);
        c.key(1, false, a);
        return r == ActionResult::accepted;
    };
    auto choose = [&](unsigned i) {
        for (unsigned j = 0; j < 7 && c.overlay_focus() != i; ++j)
            c.rotate(true);
    };
    CHECK(sh.open(Screen::networks) && tap(Action::select) &&
          c.overlay() == Overlay::network_review);
    CHECK(!m.online() && mt.starts == 0 && c.overlay_focus() == 0 && !tap(Action::confirm));
    CHECK(tap(Action::select) && c.overlay() == Overlay::none && !m.online());
    CHECK(tap(Action::select) && c.rotate(true) == ActionResult::accepted && tap(Action::confirm) &&
          m.active_network() == Network::meshtastic);
    CHECK(sh.compose(Network::meshcore) && sh.set_destination("peer") &&
          sh.set_text("keep this editor"));
    CHECK(tap(Action::control_center) && c.overlay() == Overlay::controls && tap(Action::select) &&
          c.energy().mode == EnergyMode::saver);
    CHECK(!c.settings().value().mute);
    choose(1);
    CHECK(tap(Action::select) && c.settings().value().mute && c.energy().mode == EnergyMode::saver);
    mt.rx = true;
    run.tick(0);
    CHECK(in.pending() == 1 && alert.requests == 0 && mt.services == 1);
    choose(1);
    CHECK(tap(Action::select) && !c.settings().value().mute);
    mt.rx = true;
    run.tick(1);
    CHECK(in.pending() == 2 && alert.requests == 1);
    choose(3);
    CHECK(tap(Action::select) && c.overlay() == Overlay::network_review && mc.starts == 0);
    auto f = make_frame(sh, c, 1);
    CHECK(f.focused[8] && !f.focused[9]);
    CHECK(c.rotate(true) == ActionResult::accepted);
    CHECK(m.shutdown() == Error::none && m.activate(Network::meshtastic) == Error::none);
    CHECK(!c.network_review_current() && !tap(Action::confirm) &&
          c.network_action_result() == NetworkActionResult::stale && mc.starts == 0);
    choose(3);
    CHECK(tap(Action::select));
    c.sleep();
    CHECK(c.overlay() == Overlay::none && !c.awake());
    CHECK(!tap(Action::confirm) && c.awake() && mc.starts == 0 && sh.text() == "keep this editor");
    CHECK(tap(Action::control_center));
    choose(3);
    CHECK(tap(Action::select));
    c.input_fault();
    CHECK(c.overlay() == Overlay::none && !tap(Action::confirm) && c.recover_input(true));
    CHECK(tap(Action::control_center));
    choose(3);
    CHECK(tap(Action::select) && c.rotate(true) == ActionResult::accepted);
    mt.fail_stop = true;
    CHECK(!tap(Action::confirm) && m.release_pending() && !m.online() && mc.starts == 0 &&
          c.network_action_result() == NetworkActionResult::blocked);
    choose(3);
    CHECK(!tap(Action::select) && c.overlay() == Overlay::controls);
    mt.fail_stop = false;
    choose(4);
    CHECK(tap(Action::select) && c.rotate(true) == ActionResult::accepted && tap(Action::confirm) &&
          !m.release_pending() && !m.online());
    const auto queued = m.enqueue(Network::meshcore, "peer", "queued earlier");
    CHECK(queued.error == Error::none);
    CHECK(m.enqueue(Network::meshtastic, "other", "other queue").error == Error::none);
    choose(3);
    CHECK(tap(Action::select) && c.rotate(true) == ActionResult::accepted && tap(Action::confirm) &&
          m.active_network() == Network::meshcore && mc.submits == 0);
    CHECK(tap(Action::back) && c.overlay() == Overlay::none &&
          sh.status().screen == Screen::compose && sh.text() == "keep this editor" &&
          sh.draft_network() == Network::meshcore);
    run.tick(2);
    CHECK(mc.submits == 1 && mc.last == queued.id && mt.submits == 0 &&
          m.pending(Network::meshtastic) == 1);
    CHECK(tap(Action::control_center));
    choose(2);
    CHECK(tap(Action::select) && c.rotate(true) == ActionResult::accepted);
    mc.fault = true;
    run.tick(3);
    CHECK(!m.online() && !c.network_review_current() && !tap(Action::confirm) &&
          c.network_action_result() == NetworkActionResult::stale);
    CHECK(tap(Action::back) && sh.text() == "keep this editor" && m.pending() == 1);
    std::cout << "Network control integration: modal isolation, stale review, recovery, "
                 "independent mute/Saver, RX and queue scoping passed\n";
    return meshable_test::summary("network_controls");
}
