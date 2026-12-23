#include "../boards/lilygo/tlora-pager-lr1121/app/shell.hpp"
#include "../boards/lilygo/tlora-pager-lr1121/app/controller.hpp"
#include "../boards/lilygo/tlora-pager-lr1121/app/runtime.hpp"
#include "../boards/lilygo/tlora-pager-lr1121/app/frame.hpp"
#include "../boards/lilygo/tlora-pager-lr1121/app/alert_queue.hpp"
#include <cstdlib>
#include <iostream>
#include <string>
#include "check.hpp"
using namespace dualmesh;
using namespace meshable;
using namespace pager_app;
class Adapter final : public IProtocol {
public:
    // Explicit synthetic admission: this adapter cannot emit RF.
    std::uint32_t tx_epoch() const noexcept override { return epoch; }
    std::uint32_t epoch{1};
    bool drift_on_submit{};
    Error admit_tx(const Message&) noexcept override { return Error::none; }

    Network n_;

public:
    bool running{}, fail_stop{};
    unsigned submissions{};
    Error next_submit{Error::none};
    bool incoming{}, malformed{};
    unsigned service_calls{};
    explicit Adapter(Network n) : n_(n) {}
    Network network() const noexcept override { return n_; }
    bool start() noexcept override {
        running = true;
        return true;
    }
    bool stop() noexcept override {
        if (fail_stop) return false;
        running = false;
        return true;
    }
    ServiceState service(DecodedMessage& d) noexcept override {
        ++service_calls;
        if (!incoming) return ServiceState::idle;
        incoming = false;
        if (!malformed) d.sender.assign("p");
        d.text.assign("during TX deferral");
        return ServiceState::received;
    }
    bool track{};
    ProtocolReport saved{};
    bool report_pending{};
    Error submit_tracked(const Message& m, SubmissionTag tag,
                         SubmissionTracking& tracking) noexcept override {
        tracking = {};
        auto& key = tracking.key;
        const auto e = submit(m);
        key = e == Error::none && track ? 42 : 0;
        if (key) saved = {tag, key, ReportKind::response};
        return e;
    }
    ServiceState service_with_report(DecodedMessage& d, ProtocolReport& r) noexcept override {
        if (!report_pending) return service(d);
        report_pending = false;
        r = saved;
        return ServiceState::reported;
    }
    Error submit(const Message&) noexcept override {
        ++submissions;
        if (drift_on_submit) ++epoch;
        if (next_submit != Error::none) {
            auto e = next_submit;
            next_submit = Error::none;
            return e;
        }
        return running ? Error::none : Error::offline;
    }
};
class Port final : public pager_power::RegisterIo, public pager_gauge::WordReader {
public:
    unsigned reads{};
    bool read(std::uint8_t reg, std::uint8_t& value) noexcept override {
        ++reads;
        value = reg == 0x14 ? 2 : reg == 4 ? 10 : 0;
        return true;
    }
    bool write(std::uint8_t, std::uint8_t) noexcept override { return false; }
    bool read(std::uint8_t reg, std::uint8_t& lo, std::uint8_t& hi) noexcept override {
        ++reads;
        unsigned value = 0;
        switch (reg) {
            case 0x0a:
                value = 8;
                break;
            case 0x3a:
                value = 32;
                break;
            case 8:
                value = 3900;
                break;
            case 6:
                value = 2981;
                break;
            case 0x10:
                value = 750;
                break;
            case 0x12:
                value = 1500;
                break;
            case 0x2c:
                value = 50;
                break;
            case 0x3c:
                value = 1500;
                break;
        }
        lo = value & 255;
        hi = value >> 8;
        return true;
    }
};
class Alert final : public MessageAlert {
public:
    unsigned count{}, services{};
    bool fail{};
    Network last{};
    void service() noexcept override { ++services; }
    void set_muted(bool) noexcept override {}
    bool request(Network n) noexcept override {
        ++count;
        last = n;
        return !fail;
    }
};
class Tone final : public TonePort {
public:
    unsigned starts{}, polls{}, timer_starts{};
    bool start_fail{}, cancel_fail{};
    ToneState state{ToneState::playing};
    Network last{};
    bool start(Network n) noexcept override {
        ++starts;
        last = n;
        return !start_fail;
    }
    bool start_timer() noexcept override {
        ++timer_starts;
        return !start_fail;
    }
    ToneState poll() noexcept override {
        ++polls;
        return state;
    }
    bool cancel() noexcept override { return !cancel_fail; }
};
int main() {
    // A report is serviced while sleeping and held, but is neither RX nor an alert.
    {
        Adapter a(Network::meshtastic), b(Network::meshcore);
        MessagingService m(a, b);
        Inbox in;
        Port p;
        pager_monitor::Monitor mon(p, p);
        Shell sh(m, in, mon);
        Controller ctl(sh);
        Alert sound;
        Runtime run(sh, ctl, m, in, sound);
        b.track = true;
        CHECK(m.activate(Network::meshcore) == Error::none);
        auto id = m.enqueue(Network::meshcore, "peer", "test").id;
        CHECK(run.tick(0).outcome.id == id && sh.open(Screen::tx_results));
        CHECK(std::string_view(make_frame(sh, ctl, 0).lines[5].data()) ==
              "Awaiting adapter report");
        ctl.sleep();
        m.hold_tx();
        b.report_pending = true;
        auto t = run.tick(1);
        CHECK(t.protocol == ServiceState::reported && !t.processed && sound.count == 0 &&
              sound.services == 2 && !ctl.awake() && m.pending() == 0);
        b.incoming = true;
        t = run.tick(2);
        CHECK(t.protocol == ServiceState::received && t.receive_alert_accepted &&
              sound.count == 1 && sound.services == 3);
        CHECK(ctl.key(1, true, Action::select) == ActionResult::consumed);
        ctl.key(1, false, Action::select);
        CHECK(std::string_view(make_frame(sh, ctl, 2).lines[4].data()) ==
                  "Adapter accepted; delivery unknown" &&
              std::string_view(make_frame(sh, ctl, 2).lines[5].data()) ==
                  "Adapter response; not delivery proof");
    }
    // End-to-end logical hold: RX, alert, power and Saver are independent.
    {
        Adapter a(Network::meshtastic), b(Network::meshcore);
        MessagingService m(a, b);
        Inbox in;
        Port p;
        pager_monitor::Monitor mon(p, p);
        Shell sh(m, in, mon);
        Controller ctl(sh);
        Alert sound;
        Runtime run(sh, ctl, m, in, sound);
        auto press = [&](Action action, char c = 0) {
            auto result = ctl.key(1, true, action, c);
            ctl.key(1, false, action, c);
            return result;
        };
        CHECK(sh.open(Screen::outbox) && m.activate(Network::meshtastic) == Error::none);
        CHECK(press(Action::character, 'P') == ActionResult::accepted && m.tx_held());
        CHECK(std::string_view(make_frame(sh, ctl, 0).lines[0].data()).find("TX HOLD") !=
              std::string_view::npos);
        auto x = m.enqueue(Network::meshtastic, "p", "held MT"),
             y = m.enqueue(Network::meshcore, "p", "held MC");
        CHECK(x.error == Error::none && y.error == Error::none);
        CHECK(press(Action::toggle_saver) == ActionResult::accepted);
        ctl.sleep();
        a.incoming = true;
        auto t = run.tick(1);
        CHECK(t.transmit == PumpState::held && !t.processed &&
              t.protocol == ServiceState::received && t.receive_alert_accepted &&
              sound.count == 1 && sound.services == 1 && p.reads == 1 && a.submissions == 0 &&
              !ctl.awake());
        CHECK(press(Action::character, 'p') == ActionResult::consumed && m.tx_held() &&
              ctl.overlay() == Overlay::none);
        CHECK(press(Action::character, 'p') == ActionResult::accepted &&
              ctl.overlay() == Overlay::queue_resume_review && ctl.queue_resume_current());
        CHECK(std::string_view(make_frame(sh, ctl, 1).lines[9].data()) == "Keep held (safe)");
        CHECK(press(Action::confirm) == ActionResult::rejected && m.tx_held());
        CHECK(press(Action::select) == ActionResult::accepted && m.tx_held() &&
              ctl.overlay() == Overlay::none);
        CHECK(press(Action::character, 'p') == ActionResult::accepted &&
              ctl.rotate(true) == ActionResult::accepted);
        CHECK(m.cancel(x.id) && !ctl.queue_resume_current() &&
              press(Action::select) == ActionResult::rejected && m.tx_held());
        CHECK(press(Action::character, 'p') == ActionResult::accepted &&
              ctl.rotate(true) == ActionResult::accepted);
        CHECK(m.activate(Network::meshcore) == Error::none && !ctl.queue_resume_current() &&
              press(Action::select) == ActionResult::rejected && m.tx_held());
        CHECK(press(Action::character, 'p') == ActionResult::accepted &&
              ctl.rotate(true) == ActionResult::accepted);
        ctl.input_fault();
        CHECK(ctl.overlay() == Overlay::none && m.tx_held());
        CHECK(ctl.recover_input(true));
        CHECK(press(Action::character, 'p') == ActionResult::accepted &&
              ctl.rotate(true) == ActionResult::accepted);
        ctl.sleep();
        CHECK(ctl.overlay() == Overlay::none && m.tx_held());
        CHECK(press(Action::select) == ActionResult::consumed && m.tx_held());
        CHECK(press(Action::character, 'p') == ActionResult::accepted &&
              ctl.rotate(true) == ActionResult::accepted);
        CHECK(press(Action::select) == ActionResult::accepted && !m.tx_held() &&
              b.submissions == 0);
        t = run.tick(2);
        CHECK(t.processed && t.outcome.id == y.id && b.submissions == 1 && a.submissions == 0 &&
              m.pending() == 0);
        CHECK(m.shutdown() == Error::none);
    }

    // Grant change on either adapter invalidates the visible resume review;
    // post-submit loss retires that exact ID while RX and alerts still run.
    {
        Adapter a(Network::meshtastic), b(Network::meshcore);
        MessagingService m(a, b);
        Inbox in;
        Port p;
        pager_monitor::Monitor mon(p, p);
        Shell sh(m, in, mon);
        Controller ctl(sh);
        Alert sound;
        Runtime run(sh, ctl, m, in, sound);
        auto press = [&](Action action, char c = 0) {
            auto r = ctl.key(1, true, action, c);
            ctl.key(1, false, action, c);
            return r;
        };
        CHECK(sh.open(Screen::outbox) && m.activate(Network::meshcore) == Error::none);
        CHECK(press(Action::character, 'p') == ActionResult::accepted);
        const auto x = m.enqueue(Network::meshcore, "p", "pending");
        CHECK(x.error == Error::none);
        CHECK(press(Action::character, 'p') == ActionResult::accepted &&
              ctl.queue_resume_current());
        ++a.epoch;
        CHECK(!ctl.queue_resume_current());
        CHECK(std::string_view(make_frame(sh, ctl, 0).lines[3].data()) ==
              "Queue, network or TX grant changed");
        CHECK(ctl.rotate(true) == ActionResult::accepted &&
              press(Action::select) == ActionResult::rejected && m.tx_held());
        CHECK(press(Action::character, 'p') == ActionResult::accepted &&
              ctl.rotate(true) == ActionResult::accepted &&
              press(Action::select) == ActionResult::accepted);
        b.drift_on_submit = true;
        b.incoming = true;
        ctl.sleep();
        const auto result = run.tick(1);
        CHECK(result.processed && result.outcome.id == x.id &&
              result.outcome.delivery == Delivery::uncertain &&
              result.receive_error == Error::none && result.receive_alert_accepted);
        CHECK(!m.online() && !ctl.awake() && in.pending() == 1 && sound.count == 1 &&
              sound.services == 1 && b.submissions == 1 && m.pending() == 0);
        CHECK(run.tick(2).transmit == PumpState::idle && b.submissions == 1 && sound.services == 2);
    }

    // Reception health is a runtime-owned, network-qualified observation, not RF or durability
    // evidence.
    {
        Adapter a(Network::meshtastic), b(Network::meshcore);
        MessagingService m(a, b);
        Inbox in;
        Port p;
        pager_monitor::Monitor mon(p, p);
        Workspace w;
        Shell sh(m, in, mon, &w);
        Controller ctl(sh);
        Alert sound;
        Runtime run(sh, ctl, m, in, sound);
        auto press = [&](Action action) {
            auto r = ctl.key(1, true, action);
            ctl.key(1, false, action);
            return r;
        };
        CHECK(run.receive(Network::meshtastic, "p", "off").archive == ArchiveResult::disabled);
        w.set_recording(true);
        CHECK(sh.open(Screen::networks) && m.activate(Network::meshcore) == Error::none);
        ctl.sleep();
        b.incoming = true;
        CHECK(run.tick(1).protocol == ServiceState::received && !ctl.awake());
        for (std::size_t i = in.pending(); i < inbox_capacity; ++i)
            CHECK(in.receive(Network::meshtastic, "p", "direct setup") == Error::none);
        sound.fail = true;
        auto full = run.receive(Network::meshcore, "p", "full");
        CHECK(full.error == Error::full && full.archive == ArchiveResult::retained &&
              !full.alert_accepted);
        CHECK(run.receive(Network::meshcore, "", "invalid").error == Error::invalid);
        CHECK(run.receive(static_cast<Network>(255), "p", "invalid network").error ==
              Error::invalid);
        w.set_recording(false);
        CHECK(run.receive(Network::meshtastic, "p", "full").archive == ArchiveResult::disabled);
        b.malformed = true;
        b.incoming = true;
        CHECK(run.tick(2).protocol == ServiceState::fault && !m.online());
        auto mt = run.receive_health().row(Network::meshtastic),
             mc = run.receive_health().row(Network::meshcore);
        CHECK(mt.inbox_retained == 1 && mt.inbox_missed == 1 && mt.history_disabled == 2 &&
              mt.alert_accepted == 1 && mt.alert_rejected == 1);
        CHECK(mc.inbox_retained == 1 && mc.inbox_missed == 1 && mc.history_retained == 2 &&
              mc.missed_history_retained == 1 && mc.alert_accepted == 1 && mc.alert_rejected == 1);
        CHECK(run.receive_health().invalid_inputs() == 2 &&
              run.receive_health().protocol_faults() == 1 && !run.receive_health().saturated());
        CHECK(sh.open(Screen::diagnostics));
        CHECK(press(Action::select) == ActionResult::consumed &&
              sh.diagnostic_page() == DiagnosticPage::summary);
        CHECK(press(Action::select) == ActionResult::accepted &&
              sh.diagnostic_page() == DiagnosticPage::meshtastic);
        auto f = make_frame(sh, ctl, 2, 0, 0, 0, &run.receive_health());
        CHECK(std::string_view(f.lines[3].data()) == "Inbox retained: 1 | Missed: 1");
        CHECK(ctl.rotate(true) == ActionResult::accepted &&
              sh.diagnostic_page() == DiagnosticPage::meshcore);
        f = make_frame(sh, ctl, 2, 0, 0, 0, &run.receive_health());
        CHECK(std::string_view(f.lines[4].data()) == "RAM history: 2 | Of missed: 1");
        CHECK(std::string_view(make_frame(sh, ctl, 2).lines[3].data()) ==
              "Runtime observations unavailable");
        CHECK(press(Action::back) == ActionResult::accepted && sh.status().screen == Screen::home);
        CHECK(sh.open(Screen::diagnostics) && sh.diagnostic_page() == DiagnosticPage::summary);
        // New runtime does not fabricate history from the inbox or workspace.
        Runtime fresh(sh, ctl, m, in, sound);
        CHECK(fresh.receive_health().row(Network::meshcore).inbox_retained == 0);
        Shell no_workspace(m, in, mon);
        Controller other(no_workspace);
        Runtime r(no_workspace, other, m, in, sound);
        CHECK(r.receive(Network::meshcore, "p", "unavailable").archive ==
              ArchiveResult::unavailable);
        CHECK(r.receive_health().row(Network::meshcore).history_unavailable == 1);
    }

    // Every accepted request belongs to exactly one pending, active or terminal bucket.
    {
        Tone port;
        AlertQueue q(port);
        CHECK(q.request(Network::meshtastic) && q.request_timer());
        q.service();
        port.state = ToneState::finished;
        q.service();
        q.service();
        CHECK(q.request(Network::meshcore));
        q.set_muted(true);
        q.set_muted(true);
        q.service();
        auto a = *q.lifecycle();
        CHECK(a.accepted == 3 && a.finished == 1 && a.cancelled == 1 && a.muted_discarded == 1 &&
              !a.active && !a.pending);
        q.set_muted(false);
        port.start_fail = true;
        CHECK(q.request_timer());
        q.service();
        port.start_fail = false;
        CHECK(q.request(Network::meshcore));
        q.service();
        port.state = ToneState::failed;
        q.service();
        CHECK(q.request(Network::meshtastic));
        q.service();
        CHECK(q.request_timer() && q.request(Network::meshcore));
        port.state = ToneState::uncertain;
        q.service();
        a = *q.lifecycle();
        CHECK(a.accepted == 8 && a.finished == 1 && a.cancelled == 1 && a.muted_discarded == 1 &&
              a.failed == 2 && a.uncertain == 1 && a.fault_discarded == 2 && a.blocked &&
              !a.active && !a.pending);
        CHECK(!q.request_timer());
        q.set_muted(true);
        q.service();
        CHECK(q.lifecycle()->accepted == 8 && q.lifecycle()->fault_discarded == 2);
        Tone other;
        AlertQueue cancel(other);
        CHECK(cancel.request(Network::meshcore));
        cancel.service();
        other.cancel_fail = true;
        cancel.set_muted(true);
        cancel.service();
        CHECK(cancel.lifecycle()->uncertain == 1 && cancel.lifecycle()->cancelled == 0 &&
              cancel.lifecycle()->blocked);
    }
    Adapter mt(Network::meshtastic), mc(Network::meshcore);
    MessagingService messages(mt, mc);
    Inbox inbox;
    Port port;
    pager_monitor::Monitor monitor(port, port);
    Workspace workspace;
    workspace.set_recording(true);
    Shell shell(messages, inbox, monitor, &workspace);
    Controller controls(shell);
    Alert alert;
    Runtime runtime(shell, controls, messages, inbox, alert);
    auto tap = [&](Action a) {
        auto result = controls.key(1, true, a);
        controls.key(1, false, a);
        return result;
    };
    CHECK(runtime.tick(0).power == pager_monitor::Poll::sampling && port.reads == 1);
    CHECK(controls.rotate(false) == ActionResult::accepted &&
          controls.focus_index() == home_items - 1);
    CHECK(tap(Action::select) == ActionResult::accepted &&
          controls.energy().mode == EnergyMode::saver);
    CHECK(tap(Action::select) == ActionResult::accepted &&
          controls.energy().mode == EnergyMode::normal);
    CHECK(controls.energy().mode == EnergyMode::normal && controls.energy().screen &&
          controls.energy().keyboard_light && controls.energy().optional_work);
    CHECK(shell.open(Screen::networks) && shell.select(Network::meshtastic) == Error::none);
    CHECK(tap(Action::toggle_saver) == ActionResult::accepted);
    runtime.tick(0);
    CHECK(controls.energy().mode == EnergyMode::saver && !controls.energy().keyboard_light &&
          !controls.energy().optional_work);
    CHECK(
        std::string_view(make_frame(shell, controls, 0).lines[0].data()).find("ENERGY SAVER ON") !=
        std::string_view::npos);
    runtime.tick(14999);
    CHECK(controls.awake());
    runtime.tick(15000);
    CHECK(!controls.awake());
    CHECK(make_frame(shell, controls, 15000).blank);
    for (auto n : {Network::meshtastic, Network::meshcore}) {
        CHECK(shell.select(n) == Error::none);
        for (auto mode : {EnergyMode::saver, EnergyMode::normal}) {
            if (controls.energy().mode != mode) {
                CHECK(tap(Action::select) == ActionResult::consumed);
                CHECK(tap(Action::toggle_saver) == ActionResult::accepted);
                controls.sleep();
            }
            CHECK(!controls.awake() && controls.energy().messaging &&
                  controls.energy().message_sound);
            const auto queued = messages.enqueue(n, "peer", "queued");
            CHECK(queued.error == Error::none);
            const auto received = runtime.receive(n, "peer", "received");
            CHECK(received.error == Error::none && received.alert_accepted && alert.last == n);
            auto tick = runtime.tick(16000);
            CHECK(tick.processed && tick.outcome.id == queued.id &&
                  tick.outcome.delivery == Delivery::submitted);
            CHECK(!controls.awake() && messages.active_network() == n);
        }
    }
    CHECK(alert.count == 4 && inbox.pending() == 4 && alert.services >= 7 &&
          workspace.history_size() == 4);
    alert.fail = true;
    CHECK(runtime.receive(Network::meshcore, "peer", "retained").error == Error::none &&
          runtime.alert_failures() == 1 && inbox.pending() == 5);
    CHECK(runtime.receive(Network::meshcore, "", "bad").error == Error::invalid &&
          alert.count == 5);
    for (std::size_t i = inbox.pending(); i < inbox_capacity; ++i)
        CHECK(runtime.receive(Network::meshcore, "p", "q").error == Error::none);
    const auto full = runtime.receive(Network::meshcore, "p", "full");
    CHECK(full.error == Error::full && !full.alert_accepted &&
          full.archive == ArchiveResult::rejected && alert.count == inbox_capacity + 1 &&
          workspace.history_size() == history_capacity && workspace.dropped() == 1 &&
          inbox.rejected() == 1);
    // Archive and alert can still succeed independently while inbox is saturated.
    workspace.clear_history();
    alert.fail = false;
    const auto retained = runtime.receive(Network::meshcore, "p", "archived despite full inbox");
    CHECK(retained.error == Error::full && retained.alert_accepted &&
          retained.archive == ArchiveResult::retained && workspace.history_size() == 1 &&
          inbox.rejected() == 2 && !controls.awake());
    workspace.set_recording(false);
    const auto disabled = runtime.receive(Network::meshcore, "p", "no archive");
    CHECK(disabled.error == Error::full && disabled.alert_accepted &&
          disabled.archive == ArchiveResult::disabled && workspace.history_size() == 1 &&
          inbox.rejected() == 3);
    CHECK(runtime.receive_health().row(Network::meshcore).history_rejected == 1);
    const auto bad = runtime.receive(Network::meshcore, "", "bad");
    CHECK(bad.error == Error::invalid && bad.archive == ArchiveResult::not_attempted &&
          !bad.alert_accepted && inbox.rejected() == 3);
    workspace.set_recording(true);
    for (std::size_t i = workspace.history_size(); i < history_capacity; ++i)
        CHECK(workspace.add_history(HistoryKind::received, Network::meshcore, "p", "fill"));
    CHECK(tap(Action::toggle_saver) == ActionResult::consumed &&
          controls.awake());  // wake is not toggle
    CHECK(std::string_view(make_frame(shell, controls, 16000).lines[1].data()).find("Miss:3") !=
          std::string_view::npos);
    CHECK(shell.open(Screen::diagnostics));
    CHECK(std::string_view(make_frame(shell, controls, 16000).lines[6].data()) ==
          "RX not retained in inbox: 3");
    const auto before = controls.energy().mode;
    CHECK(tap(Action::toggle_saver) == ActionResult::accepted && controls.energy().mode != before);
    CHECK(tap(Action::toggle_saver) == ActionResult::accepted &&
          controls.energy().mode == EnergyMode::normal);
    runtime.tick(17000);
    runtime.tick(76999);
    CHECK(controls.awake());
    runtime.tick(77000);
    CHECK(!controls.awake());
    CHECK(shell.compose(Network::meshcore) && shell.set_destination(std::string(80, 'D')) &&
          shell.set_text(std::string(160, 'M')) && shell.review());
    CHECK(tap(Action::confirm) == ActionResult::consumed &&
          shell.status().screen == Screen::review && messages.pending() == 0);
    const auto frame = make_frame(shell, controls, 77000);
    CHECK(!frame.blank && std::string_view(frame.lines[4].data()).size() == 60 &&
          std::string_view(frame.lines[5].data()).size() == 20 &&
          std::string_view(frame.lines[9].data()).size() == 40);
    CHECK(tap(Action::toggle_saver) == ActionResult::accepted &&
          shell.status().screen == Screen::review);
    CHECK(tap(Action::screen_off) == ActionResult::accepted && !controls.awake());
    CHECK(tap(Action::confirm) == ActionResult::consumed && messages.pending() == 0);
    CHECK(tap(Action::confirm) == ActionResult::accepted && messages.pending() == 1);
    runtime.tick(78000);
    runtime.tick(77999);
    CHECK(controls.energy_clock_fault());
    runtime.tick(UINT64_MAX);
    CHECK(controls.awake());
    Frame sanitized{};
    sanitized.put(0,
                  "a\x1b"
                  "b");
    CHECK(std::string_view(sanitized.lines[0].data()) == "a?b");
    CHECK(messages.shutdown() == Error::none);
    // Alert scheduler receives and services requests with the screen off; it does
    // not alter the inbox on queue overflow or audio backend failure.
    Tone tone;
    AlertQueue sounds(tone);
    Runtime audio_runtime(shell, controls, messages, inbox, sounds);
    IncomingMessage old{};
    while (inbox.pop(old)) {
    }
    controls.sleep();
    for (std::size_t i = 0; i < AlertQueue::capacity; ++i)
        CHECK(audio_runtime.receive(i % 2 ? Network::meshcore : Network::meshtastic, "p", "a")
                  .alert_accepted);
    auto overflow = audio_runtime.receive(Network::meshcore, "p", "retained");
    CHECK(overflow.error == Error::none && !overflow.alert_accepted &&
          audio_runtime.alert_failures() == 1);
    CHECK(inbox.pending() == AlertQueue::capacity + 1);
    audio_runtime.tick(78000);
    CHECK(sounds.active() && tone.starts == 1 && tone.last == Network::meshtastic &&
          !controls.awake());
    audio_runtime.tick(78001);
    CHECK(tone.polls == 1 && tone.starts == 1);
    tone.state = ToneState::finished;
    audio_runtime.tick(78002);
    CHECK(!sounds.active());
    audio_runtime.tick(78003);
    CHECK(sounds.active() && tone.last == Network::meshcore);
    tone.state = ToneState::failed;
    audio_runtime.tick(78004);
    CHECK(sounds.failures() == 1 && !sounds.active());
    tone.start_fail = true;
    audio_runtime.tick(78005);
    CHECK(sounds.failures() == 2 && !sounds.active());
    CHECK(inbox.pending() == AlertQueue::capacity + 1 && workspace.dropped() > 0);
    CHECK(messages.activate(Network::meshcore) == Error::none);
    auto delayed = messages.enqueue(Network::meshcore, "peer", "deferred");
    mc.next_submit = Error::busy;
    mc.incoming = true;
    const auto calls = mc.service_calls, notifications = alert.count, service = alert.services;
    const auto deferred = runtime.tick(78006);
    CHECK(deferred.transmit == PumpState::deferred && !deferred.processed &&
          deferred.outcome.id == delayed.id && deferred.protocol == ServiceState::received);
    CHECK(messages.pending() == 1 && mc.service_calls == calls + 1 &&
          alert.count == notifications + 1 && alert.services == service + 1 && !controls.awake());
    mc.next_submit = Error::uncertain;
    mc.fail_stop = true;
    const auto unknown = runtime.tick(78007);
    CHECK(unknown.processed && unknown.transmit == PumpState::completed &&
          unknown.outcome.delivery == Delivery::uncertain && messages.release_pending() &&
          messages.pending() == 0);
    const auto attempts = mc.submissions;
    CHECK(runtime.tick(78008).transmit == PumpState::idle && mc.submissions == attempts);
    CHECK(tap(Action::select) == ActionResult::consumed && shell.open(Screen::diagnostics));
    CHECK(std::string_view(make_frame(shell, controls, 78008).lines[9].data())
              .find("uncertain; not retried") != std::string_view::npos);
    mc.fail_stop = false;
    CHECK(messages.shutdown() == Error::none);
    // Countdown is an explicit local event, not a fabricated network message.
    {
        Countdown timer;
        CHECK(timer.minutes() == 1 && timer.choose(false) && timer.minutes() == 60 &&
              timer.choose(true));
        CHECK(timer.request_start() && !timer.choose(true) && !timer.request_start());
        timer.observe(100);
        CHECK(timer.state() == CountdownState::running && timer.seconds_remaining() == 60);
        timer.observe(60099);
        CHECK(timer.seconds_remaining() == 1 && timer.alert() == CountdownAlert::none);
        timer.observe(60100);
        CHECK(timer.state() == CountdownState::expired && timer.alert() == CountdownAlert::pending);
        CHECK(!timer.finish_alert(CountdownAlert::none) &&
              timer.finish_alert(CountdownAlert::rejected));
        timer.observe(90000);
        CHECK(timer.alert() == CountdownAlert::rejected &&
              !timer.finish_alert(CountdownAlert::accepted));
        CHECK(timer.cancel_or_acknowledge() && timer.request_start() &&
              timer.cancel_or_acknowledge());
        timer.observe(100000);
        CHECK(timer.state() == CountdownState::ready);
        timer.observe(99999);
        CHECK(timer.state() == CountdownState::clock_fault && !timer.request_start());
    }
    {
        Countdown timer;
        CHECK(timer.request_start());
        timer.observe(UINT64_MAX - 59999);
        CHECK(timer.state() == CountdownState::clock_fault);
    }
    {
        Countdown timer;
        CHECK(timer.request_start());
        timer.observe(UINT64_MAX - 60000);
        timer.observe(UINT64_MAX);
        CHECK(timer.state() == CountdownState::expired);
    }
    {
        Adapter a(Network::meshtastic), b(Network::meshcore);
        MessagingService m(a, b);
        Inbox in;
        Port p;
        pager_monitor::Monitor mon(p, p);
        Shell sh(m, in, mon);
        Controller c(sh);
        Tone t;
        AlertQueue q(t);
        Runtime r(sh, c, m, in, q);
        auto press = [&](Action ac) {
            auto v = c.key(1, true, ac);
            c.key(1, false, ac);
            return v;
        };
        CHECK(c.rotate(false) == ActionResult::accepted &&
              c.rotate(false) == ActionResult::accepted &&
              press(Action::select) == ActionResult::accepted &&
              sh.status().screen == Screen::countdown);
        CHECK(press(Action::select) == ActionResult::accepted &&
              c.countdown().state() == CountdownState::starting);
        CHECK(press(Action::toggle_saver) == ActionResult::accepted &&
              m.activate(Network::meshcore) == Error::none);
        r.tick(100);
        CHECK(c.countdown().state() == CountdownState::running);
        CHECK(press(Action::back) == ActionResult::accepted);
        c.sleep();
        b.incoming = true;
        auto pending = m.enqueue(Network::meshcore, "peer", "message");
        CHECK(pending.error == Error::none);
        auto at = r.tick(60100);
        CHECK(at.timer_alert == CountdownAlert::accepted && at.protocol == ServiceState::received &&
              at.processed && in.pending() == 1 && !c.awake() && t.starts == 1 &&
              t.timer_starts == 0 && q.pending() == 1);
        t.state = ToneState::finished;
        r.tick(60101);
        r.tick(60102);
        CHECK(t.timer_starts == 1 && t.starts == 1 &&
              c.countdown().alert() == CountdownAlert::accepted);
        r.tick(60103);
        CHECK(r.tick(80000).timer_alert == CountdownAlert::none && t.timer_starts == 1);
        CHECK(press(Action::select) == ActionResult::consumed && sh.open(Screen::countdown));
        CHECK(std::string_view(make_frame(sh, c, 80000).lines[4].data()) == "TIMER EXPIRED");
        CHECK(press(Action::confirm) == ActionResult::accepted &&
              press(Action::select) == ActionResult::accepted);
        r.tick(80000);
        auto prefs = c.settings().value();
        prefs.mute = true;
        CHECK(c.settings().replace(prefs));
        c.sleep();
        CHECK(r.tick(140000).timer_alert == CountdownAlert::suppressed && t.timer_starts == 1 &&
              !c.awake());
        prefs.mute = false;
        CHECK(c.settings().replace(prefs));
        CHECK(r.tick(140001).timer_alert == CountdownAlert::none && t.timer_starts == 1);
        CHECK(press(Action::select) == ActionResult::consumed &&
              press(Action::confirm) == ActionResult::accepted &&
              press(Action::select) == ActionResult::accepted);
        r.tick(140001);
        for (std::size_t i = 0; i < AlertQueue::capacity; ++i)
            CHECK(q.request(Network::meshcore));
        CHECK(r.tick(200001).timer_alert == CountdownAlert::rejected && t.timer_starts == 1);
        CHECK(r.tick(200002).timer_alert == CountdownAlert::none);
    }
    // Missing local time must never become a fake timestamp, expiry or battery
    // sample. Independently owned synthetic protocol and audio keep servicing.
    {
        Adapter a(Network::meshtastic), b(Network::meshcore);
        MessagingService m(a, b);
        Inbox in;
        Port p;
        pager_monitor::Monitor mon(p, p);
        Shell sh(m, in, mon);
        Controller c(sh);
        Tone t;
        AlertQueue q(t);
        Runtime r(sh, c, m, in, q);
        CHECK(m.activate(Network::meshcore) == Error::none && sh.open(Screen::countdown));
        CHECK(c.key(1, true, Action::select) == ActionResult::accepted);
        c.key(1, false, Action::select);
        CHECK(r.tick(100).local_clock_valid && c.countdown().state() == CountdownState::running);
        for (unsigned i = 1; i < pager_monitor::capture_steps; ++i)
            CHECK(r.tick(100).local_clock_valid);
        const auto reads = p.reads;
        CHECK(reads == pager_monitor::capture_steps && sh.battery(100).battery.has_value());
        c.sleep();
        b.incoming = true;
        auto queued = m.enqueue(Network::meshcore, "peer", "synthetic clock fault");
        const auto missing = r.tick(std::nullopt);
        CHECK(!missing.local_clock_valid && missing.power == pager_monitor::Poll::clock_error &&
              missing.timer_alert == CountdownAlert::none &&
              missing.protocol == ServiceState::received && missing.processed &&
              missing.outcome.id == queued.id && in.pending() == 1 && t.starts == 1 &&
              t.timer_starts == 0);
        CHECK(p.reads == reads && !c.awake() && c.energy_clock_fault() &&
              c.countdown().state() == CountdownState::clock_fault);
        CHECK(!sh.battery(60000).battery &&
              sh.battery(60000).gauge_state == pager_monitor::State::clock_error);
        t.state = ToneState::finished;
        CHECK(!r.tick(60100).local_clock_valid && p.reads == reads && t.polls == 1 &&
              t.timer_starts == 0);
        CHECK(c.countdown().alert() == CountdownAlert::none && !c.awake());
    }
    {
        Adapter a(Network::meshtastic), b(Network::meshcore);
        MessagingService m(a, b);
        Inbox in;
        Port p;
        pager_monitor::Monitor mon(p, p);
        Shell sh(m, in, mon);
        Controller c(sh);
        Alert q;
        Runtime r(sh, c, m, in, q);
        CHECK(!r.tick(std::nullopt).local_clock_valid && p.reads == 0 &&
              c.countdown().state() == CountdownState::clock_fault);
        CHECK(!r.tick(100).local_clock_valid && p.reads == 0 && q.services == 2);
    }
    // A later timestamp observed by presentation also invalidates the common
    // local clock before ticking countdown on a backward runtime sample.
    {
        Adapter a(Network::meshtastic), b(Network::meshcore);
        MessagingService m(a, b);
        Inbox in;
        Port p;
        pager_monitor::Monitor mon(p, p);
        Shell sh(m, in, mon);
        Controller c(sh);
        Alert q;
        Runtime r(sh, c, m, in, q);
        CHECK(r.tick(100).local_clock_valid);
        sh.battery(200);
        const auto reads = p.reads;
        CHECK(!r.tick(199).local_clock_valid && p.reads == reads && c.energy_clock_fault() &&
              c.countdown().state() == CountdownState::clock_fault);
    }
    // While a complete power capture is pending, each tick services RX and
    // audio and performs at most one read, including with display off/Saver.
    {
        Adapter a(Network::meshtastic), b(Network::meshcore);
        MessagingService m(a, b);
        Inbox in;
        Port p;
        pager_monitor::Monitor mon(p, p);
        Shell sh(m, in, mon);
        Controller c(sh);
        Alert q;
        Runtime r(sh, c, m, in, q);
        CHECK(m.activate(Network::meshcore) == Error::none);
        CHECK(c.key(1, true, Action::toggle_saver) == ActionResult::accepted);
        c.key(1, false, Action::toggle_saver);
        c.sleep();
        for (unsigned i = 0; i < pager_monitor::capture_steps; ++i) {
            b.incoming = true;
            auto tick = r.tick(i);
            CHECK(tick.protocol == ServiceState::received && tick.receive_error == Error::none &&
                  tick.receive_alert_accepted && q.services == i + 1 && p.reads == i + 1 &&
                  !c.awake());
            CHECK(tick.power == (i == pager_monitor::capture_steps - 1
                                     ? pager_monitor::Poll::sampled
                                     : pager_monitor::Poll::sampling));
            CHECK(sh.battery(i).battery.has_value() == (i == pager_monitor::capture_steps - 1));
        }
        CHECK(in.pending() == pager_monitor::capture_steps &&
              q.count == pager_monitor::capture_steps &&
              b.service_calls == pager_monitor::capture_steps);
    }
    // Observe the clock immediately before and after optional I/O.
    {
        Adapter a(Network::meshtastic), b(Network::meshcore);
        MessagingService m(a, b);
        Inbox in;
        Port p;
        pager_monitor::Monitor mon(p, p);
        Shell sh(m, in, mon);
        Controller c(sh);
        Alert q;
        Runtime r(sh, c, m, in, q);
        CHECK(m.activate(Network::meshcore) == Error::none);
        b.incoming = true;
        unsigned observations = 0;
        auto late = r.tick_checked(10, [&]() -> std::optional<pager_monitor::Millis> {
            ++observations;
            if (q.services != 1) std::abort();
            return observations == 1 ? 10 : 1010;
        });
        CHECK(late.local_clock_valid && late.power == pager_monitor::Poll::timed_out &&
              observations == 2 && p.reads == 1 && in.pending() == 1 && !sh.battery(1010).battery);
        b.incoming = true;
        auto missing =
            r.tick_checked(1011, []() -> std::optional<pager_monitor::Millis> { return {}; });
        CHECK(!missing.local_clock_valid && missing.power == pager_monitor::Poll::clock_error &&
              p.reads == 1 && in.pending() == 2 && q.services == 2 && c.energy_clock_fault());
        CHECK(!r.tick(1012).local_clock_valid && p.reads == 1);
    }
    for (unsigned mode = 0; mode < 2; ++mode) {
        Adapter a(Network::meshtastic), b(Network::meshcore);
        MessagingService m(a, b);
        Inbox in;
        Port p;
        pager_monitor::Monitor mon(p, p);
        Shell sh(m, in, mon);
        Controller c(sh);
        Alert q;
        Runtime r(sh, c, m, in, q);
        unsigned observations = 0;
        const auto fault = r.tick_checked(100, [&]() -> std::optional<pager_monitor::Millis> {
            ++observations;
            if (observations == 1) return mode == 0 ? 100 : 99;
            return {};
        });
        CHECK(!fault.local_clock_valid && fault.power == pager_monitor::Poll::clock_error &&
              c.energy_clock_fault());
        CHECK(p.reads == (mode == 0 ? 1U : 0U) && observations == (mode == 0 ? 2U : 1U) &&
              q.services == 1);
        CHECK(!sh.battery(101).battery && !r.tick(101).local_clock_valid &&
              p.reads == (mode == 0 ? 1U : 0U));
    }
    // A full inbox can reclaim read capacity without freezing RX, modifying
    // independently recorded history, or erasing the rejected-RX counter.
    {
        Adapter a(Network::meshtastic), b(Network::meshcore);
        MessagingService m(a, b);
        Inbox in;
        Port p;
        pager_monitor::Monitor mon(p, p);
        Workspace w;
        w.set_recording(true);
        Shell sh(m, in, mon, &w);
        Controller c(sh);
        Alert q;
        Runtime r(sh, c, m, in, q);
        auto press = [&](Action ac) {
            auto v = c.key(1, true, ac);
            c.key(1, false, ac);
            return v;
        };
        for (std::size_t i = 0; i < inbox_capacity; ++i)
            CHECK(in.receive(Network::meshcore, "p", "old") == Error::none);
        IncomingMessage msg{};
        CHECK(in.at(0, msg) && in.set_unread(msg.local_id, false) && in.at(2, msg) &&
              in.set_unread(msg.local_id, false));
        CHECK(m.activate(Network::meshcore) == Error::none && sh.open(Screen::inbox) &&
              press(Action::discard) == ActionResult::accepted && c.inbox_cleanup_count() == 2 &&
              c.rotate(true) == ActionResult::accepted);
        b.incoming = true;
        auto full = r.tick(10);
        CHECK(full.protocol == ServiceState::received && full.receive_error == Error::full &&
              full.receive_alert_accepted && full.receive_archive == ArchiveResult::retained &&
              w.history_size() == 1 && in.rejected() == 1 && c.inbox_cleanup_current());
        const auto revision = w.revision();
        CHECK(press(Action::select) == ActionResult::accepted && in.pending() == 14 &&
              in.rejected() == 1 && w.matches_revision(revision));
        b.incoming = true;
        auto accepted = r.tick(11);
        CHECK(accepted.protocol == ServiceState::received &&
              accepted.receive_error == Error::none && accepted.receive_alert_accepted &&
              in.pending() == 15 && in.unread(Network::meshcore) == 15 && w.history_size() == 2 &&
              q.count == 2 && q.services == 2);
    }
    std::cout << "Energy/display/alert runtime and countdown contract passed\n";
    return meshable_test::summary("energy_runtime");
}
