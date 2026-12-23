#pragma once
#include "app/presentation.hpp"
#include "display/gated_panel.hpp"
#include "storage/vfs_sd.hpp"
#include "storage/session_access.hpp"
#include "storage/storage_worker.hpp"
#include "storage/task_handoff.hpp"
#include "idf_storage_dispatch.hpp"
#include "input/key_events.hpp"
namespace meshable::native_probe {
class Adapter final : public dualmesh::IProtocol {
public:
    // Explicit synthetic admission: this adapter cannot emit RF.
    std::uint32_t tx_epoch() const noexcept override { return 1; }
    dualmesh::Error admit_tx(const dualmesh::Message&) noexcept override {
        return dualmesh::Error::none;
    }

    dualmesh::Network n_;
    bool active_{};

public:
    bool incoming{}, report_pending{}, track_next{};
    dualmesh::ProtocolReport saved_report{};
    dualmesh::Error next_submit{dualmesh::Error::none};
    explicit Adapter(dualmesh::Network n) : n_(n) {}
    dualmesh::Network network() const noexcept override { return n_; }
    bool start() noexcept override {
        active_ = true;
        return true;
    }
    bool stop() noexcept override {
        active_ = false;
        return true;
    }
    dualmesh::ServiceState service(dualmesh::DecodedMessage& d) noexcept override {
        if (!active_ || !incoming) return dualmesh::ServiceState::idle;
        incoming = false;
        d.sender.assign("native-probe");
        d.text.assign("synthetic");
        return dualmesh::ServiceState::received;
    }
    dualmesh::Error submit_tracked(const dualmesh::Message& m, dualmesh::SubmissionTag tag,
                                   dualmesh::SubmissionTracking& tracking) noexcept override {
        tracking = {};
        auto& key = tracking.key;
        const auto e = submit(m);
        key = 0;
        if (e == dualmesh::Error::none && track_next) {
            track_next = false;
            key = std::uint64_t(m.id) + 100;
            saved_report = {tag, key, dualmesh::ReportKind::response};
        }
        return e;
    }
    dualmesh::ServiceState service_with_report(dualmesh::DecodedMessage& d,
                                               dualmesh::ProtocolReport& report) noexcept override {
        if (!active_ || !report_pending) return service(d);
        report_pending = false;
        report = saved_report;
        return dualmesh::ServiceState::reported;
    }
    dualmesh::Error submit(const dualmesh::Message&) noexcept override {
        if (!active_) return dualmesh::Error::offline;
        auto e = next_submit;
        next_submit = dualmesh::Error::none;
        return e;
    }
};
class UnattachedPower final : public pager_power::RegisterIo, public pager_gauge::WordReader {
public:
    bool read(std::uint8_t, std::uint8_t&) noexcept override { return false; }
    bool write(std::uint8_t, std::uint8_t) noexcept override { return false; }
    bool read(std::uint8_t, std::uint8_t&, std::uint8_t&) noexcept override { return false; }
};
class Alert final : public pager_app::MessageAlert {
public:
    unsigned requests{}, services{};
    bool request(dualmesh::Network) noexcept override {
        ++requests;
        return true;
    }
    void service() noexcept override { ++services; }
    void set_muted(bool) noexcept override {}
};
// Detached synthetic display sink; no panel/rail/SPI SDK calls.
class ProbePanel final : public pager_display::PanelPort {
public:
    bool shown{};
    unsigned writes{};
    bool visible(bool on) noexcept override {
        shown = on;
        return true;
    }
    bool brightness(unsigned level) noexcept override { return level >= 25 && level <= 100; }
    pager_display::PixelWrite write(std::size_t y, std::size_t height,
                                    const pager_display::Pixel* pixels) noexcept override {
        using R = pager_display::PixelWrite;
        if (!pixels || !height || height > pager_display::strip_rows ||
            y >= pager_app::Frame::height || height > pager_app::Frame::height - y)
            return R::fault;
        ++writes;
        return R::complete;
    }
};
class ProbePanelClock final : public pager_display::PanelClock {
public:
    std::optional<std::uint64_t> micros() noexcept override { return now_++; }

private:
    std::uint64_t now_{};
};
template <class Tag>
inline bool display_admission_probe(const pager_app::Frame& frame) noexcept {
    static ProbePanel sink;
    static ProbePanelClock clock;
    static pager_bus::SpiGate gate;
    static pager_display::GatedPanel port(sink, gate, clock, 10);
    static pager_display::Presenter presenter(port);
    gate.radio_pending(true);
    if (frame.blank || !presenter.service(frame) || sink.writes || sink.shown) return false;
    gate.radio_pending(false);
    for (unsigned i = 0; i <= presenter.full_refresh_writes; ++i)
        if (!presenter.service(frame)) return false;
    return sink.shown && sink.writes == presenter.full_refresh_writes && !gate.busy() &&
           !gate.faulted();
}
// The complete graph is static: large workspace/inbox buffers must not consume
// the app_main stack. One-shot synthetic verification; no real peripherals.
template <class Sample>
inline bool run_with_clock(Sample sample) noexcept {
    using namespace dualmesh;
    using namespace pager_app;
    static Adapter mt(Network::meshtastic), mc(Network::meshcore);
    static MessagingService messages(mt, mc);
    static Inbox inbox;
    static UnattachedPower power;
    static pager_monitor::Monitor monitor(power, power);
    static Workspace workspace;
    static Shell shell(messages, inbox, monitor, &workspace);
    static Controller controls(shell);
    static Alert alert;
    static Runtime runtime(shell, controls, messages, inbox, alert);
    const auto initial = sample();
    if (!initial) return false;
    workspace.set_recording(true);
    if (!shell.open(Screen::networks) || shell.select(Network::meshcore) != Error::none)
        return false;
    if (controls.key(1, true, Action::toggle_saver) != ActionResult::accepted) return false;
    controls.key(1, false, Action::toggle_saver);
    controls.sleep();
    mc.incoming = true;
    mc.track_next = true;
    const auto queued = messages.enqueue(Network::meshcore, "peer", "synthetic");
    bool clock_ok = true;
    auto timed_tick = [&](std::optional<pager_monitor::Millis> value) {
        auto result = runtime.tick_checked(value, sample);
        clock_ok = clock_ok && result.local_clock_valid;
        return result;
    };
    const auto tick = timed_tick(initial);
    const auto presentation_time = sample();
    static Frame frame;
    if (!render_checked_frame(frame, shell, controls, presentation_time)) return false;
    const bool ok = queued.error == Error::none && tick.protocol == ServiceState::received &&
                    tick.receive_error == Error::none && tick.processed &&
                    tick.outcome.id == queued.id && tick.outcome.delivery == Delivery::submitted &&
                    frame.blank && controls.energy().messaging && controls.energy().message_sound &&
                    alert.requests == 1 && alert.services == 1 && workspace.history_size() == 1;
    mc.report_pending = true;
    const auto observation = timed_tick(sample());
    TerminalRecord observed{};
    const bool report_ok = observation.protocol == ServiceState::reported &&
                           !observation.processed && !controls.awake() && alert.requests == 1 &&
                           alert.services == 2 && workspace.history_size() == 1 &&
                           messages.pending() == 0 && messages.terminal_at(0, observed) &&
                           observed.id == queued.id && observed.kind == TerminalKind::submitted &&
                           observed.observation == ProtocolObservation::response;
    // Exercise the same UI path in the compile-only native graph. The wake
    // key is consumed; filtering and reply open an editor, not radio work.
    controls.key(2, true, Action::select);
    controls.key(2, false, Action::select);
    const bool browsed = shell.open(Screen::inbox) && shell.type('N') &&
                         shell.inbox_matches() == 1 && shell.enter_sender_scope() &&
                         shell.sender_scope() && shell.open_sender_history() &&
                         shell.history_from_inbox() && shell.history_matches_count() == 1 &&
                         shell.return_to_sender_inbox() && shell.leave_sender_scope() &&
                         shell.inbox_query() == "N" && shell.reply_inbox() &&
                         shell.draft_network() == Network::meshcore &&
                         shell.destination() == "native-probe" && messages.pending() == 0;
    // The same compile-only graph exercises the reviewed paused-draft path.
    auto tap = [&](Action action) {
        const auto result = controls.key(9, true, action);
        controls.key(9, false, action);
        return result;
    };
    const bool paused = tap(Action::back) == ActionResult::accepted && shell.draft_paused();
    if (!render_checked_frame(frame, shell, controls, sample())) return false;
    const bool display_ok = display_admission_probe<Sample>(frame);
    const bool resume_visible =
        !frame.blank && std::string_view(frame.lines[12].data()).find("Resume MeshCore draft") !=
                            std::string_view::npos;
    const bool draft =
        paused && resume_visible && tap(Action::resume_draft) == ActionResult::accepted &&
        shell.destination() == "native-probe" && shell.draft_network() == Network::meshcore &&
        tap(Action::discard) == ActionResult::accepted &&
        controls.overlay() == Overlay::draft_discard_review && controls.overlay_focus() == 0 &&
        tap(Action::select) == ActionResult::accepted &&
        shell.draft_network() == Network::meshcore &&
        tap(Action::discard) == ActionResult::accepted &&
        controls.rotate(true) == ActionResult::accepted &&
        tap(Action::confirm) == ActionResult::accepted && !shell.draft_network() &&
        messages.pending() == 0;
    const bool contact = shell.open(Screen::contacts) && shell.begin_contact_edit(0) &&
                         shell.toggle_contact_network() && shell.next_contact_field(true) &&
                         shell.type('p') && shell.next_contact_field(true) && shell.type('L') &&
                         controls.key(3, true, Action::confirm) == ActionResult::accepted &&
                         workspace.contact_size() == 1 &&
                         workspace.contact(0)->network == Network::meshcore &&
                         controls.contact_changes_pending() &&
                         !controls.workspace_save_requested() && messages.pending() == 0;
    controls.key(3, false, Action::confirm);
    const bool contact_history = shell.open(Screen::contacts) && shell.open_contact_history(0) &&
                                 shell.history_from_contact() &&
                                 shell.history_matches_count() == 0 &&
                                 shell.compose_history_contact() && shell.destination() == "p" &&
                                 shell.text().empty() && messages.pending() == 0;
    shell.discard();
    const bool contact_draft =
        workspace.save_draft(Network::meshcore, "p", "public draft") &&
        shell.open(Screen::contacts) && shell.open_contact_history(0) &&
        tap(Action::resume_draft) == ActionResult::accepted &&
        controls.conversation_draft_current() && controls.rotate(true) == ActionResult::accepted &&
        tap(Action::select) == ActionResult::accepted && shell.destination() == "p" &&
        shell.text() == "public draft" && messages.pending() == 0;
    shell.discard();
    workspace.clear_draft();
    // Saturation of presentation storage is not a gate for decoded RX alerts.
    for (std::size_t i = inbox.pending(); i < inbox_capacity; ++i)
        if (inbox.receive(Network::meshcore, "probe", "fill") != Error::none) return false;
    controls.sleep();
    mc.incoming = true;
    const auto overflow = timed_tick(sample());
    const bool independent = overflow.receive_error == Error::full &&
                             overflow.receive_archive == ArchiveResult::retained &&
                             overflow.receive_alert_accepted && inbox.rejected() == 1 &&
                             workspace.history_size() == 2 && alert.requests == 2 &&
                             !controls.awake();
    auto prefs = controls.settings().value();
    prefs.mute = true;
    if (!controls.settings().replace(prefs)) return false;
    mc.incoming = true;
    const auto muted = timed_tick(sample());
    const bool suppressed = muted.receive_error == Error::full && muted.receive_alert_suppressed &&
                            !muted.receive_alert_accepted && runtime.suppressed_alerts() == 1 &&
                            alert.requests == 2 && workspace.history_size() == 3 &&
                            !controls.awake();
    const auto rx_health = runtime.receive_health().row(Network::meshcore);
    const bool health_ok = rx_health.inbox_retained == 1 && rx_health.inbox_missed == 2 &&
                           rx_health.history_retained == 3 &&
                           rx_health.missed_history_retained == 2 &&
                           rx_health.alert_accepted == 2 && rx_health.alert_muted == 1 &&
                           runtime.receive_health().invalid_inputs() == 0 &&
                           runtime.receive_health().protocol_faults() == 0;
    const auto pending = messages.enqueue(Network::meshcore, "peer", "deferred candidate");
    mc.next_submit = Error::busy;
    const auto deferred = timed_tick(sample());
    const bool retained = pending.error == Error::none &&
                          deferred.transmit == PumpState::deferred && !deferred.processed &&
                          deferred.outcome.id == pending.id && messages.pending() == 1;
    mc.next_submit = Error::uncertain;
    const auto uncertain = timed_tick(sample());
    const bool no_replay = uncertain.processed &&
                           uncertain.outcome.delivery == Delivery::uncertain &&
                           uncertain.outcome.id == pending.id && messages.pending() == 0 &&
                           !messages.online() && timed_tick(sample()).transmit == PumpState::idle;
    const auto cancel = messages.enqueue(Network::meshtastic, "peer", "cancel only");
    Message selected{};
    const bool queue_view = cancel.error == Error::none && shell.open(Screen::outbox) &&
                            shell.read_outbox(selected) && selected.id == cancel.id &&
                            shell.review_outbox_cancel() && shell.confirm_outbox_cancel() &&
                            messages.pending() == 0 && !messages.online();
    const auto focus = controls.focus_index();
    pager_input::Events input(controls, pager_input::KeyMap{});
    // Since v203 one complete wheel detent wakes a blank screen without
    // navigating: the first step is consumed and focus is unchanged.
    const bool rotary = input.attach_encoder(0, true, 0, 10, true) &&
                        input.encoder_sample(1, 0) == ActionResult::consumed &&
                        input.encoder_sample(3, 0) == ActionResult::consumed &&
                        input.encoder_sample(2, 0) == ActionResult::consumed &&
                        input.encoder_sample(0, 0) == ActionResult::consumed && controls.awake() &&
                        controls.focus_index() == focus;
    controls.sleep();
    // Synthetic button samples exercise the portable path, not physical GPIO.
    const bool button =
        input.attach_button(0, 5, 10, true) &&
        input.button_sample(true, 1) == ActionResult::consumed && !controls.awake() &&
        input.button_sample(true, 6) == ActionResult::consumed && controls.awake() &&
        input.button_sample(false, 7) == ActionResult::consumed &&
        input.button_sample(false, 12) == ActionResult::consumed;
    // The actual compile-only graph checks metadata produced by the mandatory
    // screen-off Runtime ticks, then browses it using the controller key path.
    const auto results = controls.key(7, true, Action::character, 'r');
    controls.key(7, false, Action::character);
    TerminalRecord terminal{};
    const bool results_ok = results == ActionResult::accepted && shell.tx_result_count() == 3 &&
                            shell.read_tx_result(terminal) && terminal.id == cancel.id &&
                            terminal.kind == TerminalKind::cancelled &&
                            controls.rotate(true) == ActionResult::accepted &&
                            shell.read_tx_result(terminal) && terminal.id == pending.id &&
                            terminal.kind == TerminalKind::uncertain && terminal.deferrals == 1 &&
                            controls.rotate(true) == ActionResult::accepted &&
                            shell.read_tx_result(terminal) && terminal.id == queued.id &&
                            terminal.kind == TerminalKind::submitted &&
                            terminal.observation == ProtocolObservation::response &&
                            tap(Action::back) == ActionResult::accepted && messages.pending() == 0;
    const auto hold_key = [&]() {
        auto r = controls.key(7, true, Action::character, 'p');
        controls.key(7, false, Action::character);
        return r;
    };
    const bool hold_started = messages.activate(Network::meshcore) == Error::none &&
                              hold_key() == ActionResult::accepted && messages.tx_held();
    const auto held_message = messages.enqueue(Network::meshcore, "peer", "held candidate");
    controls.sleep();
    const auto held_tick = timed_tick(sample());
    const bool hold_continues = held_tick.transmit == PumpState::held && !held_tick.processed &&
                                messages.pending() == 1 && !controls.awake();
    const bool hold_resumed =
        tap(Action::select) == ActionResult::consumed && hold_key() == ActionResult::accepted &&
        controls.queue_resume_current() && controls.rotate(true) == ActionResult::accepted &&
        tap(Action::select) == ActionResult::accepted && !messages.tx_held();
    const auto after_hold = timed_tick(sample());
    const bool hold_ok = hold_started && held_message.error == Error::none && hold_continues &&
                         hold_resumed && after_hold.processed &&
                         after_hold.outcome.id == held_message.id && messages.pending() == 0;
    workspace.set_recording(false);
    const auto before_history = workspace.history_size();
    const bool history_edit =
        shell.open(Screen::inbox) && tap(Action::save_draft) == ActionResult::accepted &&
        controls.history_capture_current() && controls.rotate(true) == ActionResult::accepted &&
        tap(Action::select) == ActionResult::accepted &&
        workspace.history_size() == before_history + 1 && shell.open(Screen::history) &&
        tap(Action::discard) == ActionResult::accepted &&
        controls.rotate(true) == ActionResult::accepted &&
        tap(Action::confirm) == ActionResult::accepted &&
        workspace.history_size() == before_history && !workspace.recording() &&
        !controls.workspace_save_requested() && messages.pending() == 0;
    static pager_storage::StorageWorker storage(nullptr, nullptr);
    static pager_storage::TaskHandoff handoff(storage);
    native_storage::IdfStorageDispatch detached(storage, nullptr, nullptr);
    const bool dispatch_detached =
        !detached.attached() && !detached.outstanding() &&
        detached.service(controls).state == native_storage::IdfStorageDispatch::State::detached &&
        detached.wait_once(0) == native_storage::IdfStorageDispatch::Execution::detached &&
        !detached.retire(controls);
    const bool requested = controls.settings().request_save() && storage.capture(controls) &&
                           storage.authorize(controls);
    const auto ticket = storage.authorized_ticket();
    // Compile the exact notification/return boundary without native task creation.
    const bool offered = requested && ticket && handoff.offer(*ticket) && handoff.outstanding() &&
                         !handoff.returned() && !handoff.collect() &&
                         !handoff.execute(*ticket + 1) && handoff.execute(*ticket) &&
                         !handoff.execute(*ticket) && handoff.returned();
    const auto returned = handoff.collect();
    const auto completion = storage.publish(controls);
    const bool storage_detached = offered && returned && returned->ticket == *ticket &&
                                  returned->executed && !handoff.outstanding() && completion &&
                                  completion->published && !completion->verified &&
                                  controls.settings().status() == SettingsStatus::failed;
    return report_ok && display_ok && dispatch_detached && storage_detached && button &&
           messages.shutdown() == Error::none && ok && browsed && draft && contact &&
           contact_history && contact_draft && independent && suppressed && retained && no_replay &&
           queue_view && results_ok && hold_ok && health_ok && history_edit && clock_ok && rotary;
}
inline bool run_once() noexcept {
    std::uint64_t now = 0;
    return run_with_clock([&]() -> std::optional<std::uint64_t> { return now++; });
}
}  // namespace meshable::native_probe
