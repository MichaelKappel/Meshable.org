#pragma once
#include "controller.hpp"
#include <optional>
namespace meshable::pager_app {
// Nonblocking alert sink contract: true = accepted request, not audible proof.
class MessageAlert {
public:
    virtual ~MessageAlert() = default;
    virtual bool request(dualmesh::Network network) noexcept = 0;
    virtual bool request_timer() noexcept { return false; }  // separate local event
    virtual void set_muted(
        bool muted) noexcept = 0;  // suppress queued/new alerts; cancel active on service
    virtual void service() noexcept = 0;
    virtual std::optional<AlertLifecycle> lifecycle() const noexcept { return {}; }
};
struct TickResult {
    pager_monitor::Poll power;
    bool processed;
    dualmesh::Outcome outcome;
    dualmesh::ServiceState protocol{dualmesh::ServiceState::idle};
    dualmesh::Error receive_error{dualmesh::Error::none};
    ArchiveResult receive_archive{ArchiveResult::not_attempted};
    bool receive_alert_accepted{};
    bool receive_alert_suppressed{};
    dualmesh::PumpState transmit{dualmesh::PumpState::idle};
    CountdownAlert timer_alert{CountdownAlert::none};
    bool local_clock_valid{true};
};
// error is inbox admission, not a combined delivery/persistence result.
struct ReceiveResult {
    dualmesh::Error error;
    bool alert_accepted;
    ArchiveResult archive{ArchiveResult::not_attempted};
    bool alert_suppressed{};
};
class Runtime final {
public:
    Runtime(Shell& shell, Controller& controls, dualmesh::MessagingService& messages,
            dualmesh::Inbox& inbox, MessageAlert& alert) noexcept
        : shell_(shell), controls_(controls), messages_(messages), inbox_(inbox), alert_(alert) {}
    // No screen/mode gate for power monitoring or queue pumping. A future physical
    // adapter must continuously service RX and protocol timers in the same loop.
    // This clock is local presentation/power/countdown time, not RF authority.
    // Protocol adapters must independently validate their own timing and stop
    // physical emissions on uncertainty. Missing local time is not an invented 0.
    // Synthetic virtual-time path. Native callers use fresh observations.
    TickResult tick(std::optional<pager_monitor::Millis> now) noexcept {
        return tick_checked(now, [now]() noexcept { return now; });
    }
    template <class Sample>
    TickResult tick_checked(std::optional<pager_monitor::Millis> now, Sample&& sample) noexcept {
        TickResult result{pager_monitor::Poll::clock_error, false, {}};
        const bool observed = now && !controls_.energy_clock_fault() && shell_.observe_time(*now);
        if (observed) controls_.tick(*now);
        result.local_clock_valid = observed && !controls_.energy_clock_fault();
        // A backward observation by either local consumer invalidates the shared
        // local clock domain; no subsequent sample implicitly recovers it.
        if (!result.local_clock_valid) {
            controls_.invalidate_clock();
            shell_.invalidate_clock();
            result.power = pager_monitor::Poll::clock_error;
        }
        alert_.set_muted(!controls_.energy().message_sound);
        dualmesh::Network source{};
        dualmesh::DecodedMessage decoded{};
        result.protocol = messages_.service_active(source, decoded);
        if (result.protocol == dualmesh::ServiceState::received) {
            const auto rx =
                receive(source, decoded.sender.view(), decoded.text.view(), decoded.origin);
            result.receive_error = rx.error;
            result.receive_archive = rx.archive;
            result.receive_alert_accepted = rx.alert_accepted;
            result.receive_alert_suppressed = rx.alert_suppressed;
        }
        if (result.protocol == dualmesh::ServiceState::fault) health_.protocol_fault();
        if (result.protocol != dualmesh::ServiceState::fault) {
            result.transmit = messages_.pump_step(result.outcome);
            result.processed = result.transmit == dualmesh::PumpState::completed;
        }
        if (controls_.countdown().alert() == CountdownAlert::pending) {
            result.timer_alert = !controls_.energy().message_sound ? CountdownAlert::suppressed
                                 : alert_.request_timer()          ? CountdownAlert::accepted
                                                                   : CountdownAlert::rejected;
            (void)controls_.finish_countdown_alert(result.timer_alert);
        }
        alert_.service();
        // Mandatory services precede a fresh pre-I/O clock observation.
        // A completion observation gates publication, not cancellation.
        if (result.local_clock_valid) {
            const auto before = sample();
            if (before && shell_.observe_time(*before))
                result.power = shell_.poll_checked(*before, sample);
            if (result.power == pager_monitor::Poll::clock_error) {
                controls_.invalidate_clock();
                shell_.invalidate_clock();
                result.local_clock_valid = false;
            }
        }
        return result;
    }
    // Already-decoded input only; caller owns protocol authenticity and RX routing.
    ReceiveResult receive(
        dualmesh::Network network, std::string_view sender, std::string_view text,
        dualmesh::IngressOrigin origin = dualmesh::IngressOrigin::unverified) noexcept {
        const auto error = inbox_.receive(network, sender, text, origin);
        // Invalid decoded input must never enter archive or audio. Capacity
        // failures must not suppress independent opt-in archive and alerts.
        if (error != dualmesh::Error::none && error != dualmesh::Error::full &&
            error != dualmesh::Error::exhausted) {
            health_.observe(network, error, ArchiveResult::not_attempted, false, false);
            return {error, false};
        }
        const auto archive = shell_.archive_received(network, sender, text, origin);
        const bool muted = !controls_.energy().message_sound;
        alert_.set_muted(muted);
        if (muted) {
            if (suppressed_ != UINT32_MAX) ++suppressed_;
            health_.observe(network, error, archive, false, true);
            return {error, false, archive, true};
        }
        const bool accepted = alert_.request(network);
        if (!accepted && alert_failures_ != UINT32_MAX) ++alert_failures_;
        health_.observe(network, error, archive, accepted, false);
        return {error, accepted, archive};
    }
    std::optional<AlertLifecycle> alert_lifecycle() const noexcept { return alert_.lifecycle(); }
    const ReceiveHealth& receive_health() const noexcept { return health_; }
    std::uint32_t alert_failures() const noexcept { return alert_failures_; }
    std::uint32_t suppressed_alerts() const noexcept { return suppressed_; }

private:
    ReceiveHealth health_{};
    Shell& shell_;
    Controller& controls_;
    dualmesh::MessagingService& messages_;
    dualmesh::Inbox& inbox_;
    MessageAlert& alert_;
    std::uint32_t alert_failures_{}, suppressed_{};
};
}  // namespace meshable::pager_app
