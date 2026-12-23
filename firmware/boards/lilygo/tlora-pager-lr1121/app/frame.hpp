#pragma once
#include "controller.hpp"
#include "../power/charge_policy.hpp"
#include <array>
#include <cstdio>
#include <utility>
namespace meshable::pager_app {
inline const char* baseline_check_text(BaselineCheck result) noexcept {
    switch (result) {
        case BaselineCheck::matched:
            return "Baseline matched; RAM kept; save separately";
        case BaselineCheck::changed:
            return "Disk changed; writes locked; RAM kept";
        case BaselineCheck::no_baseline:
            return "No trusted baseline; writes locked";
        case BaselineCheck::invalid:
            return "Invalid baseline; writes locked";
        case BaselineCheck::unsupported:
            return "Unsupported schema; writes locked";
        case BaselineCheck::stale:
            return "Recheck stale; writes locked";
        default:
            return "Baseline unavailable; writes locked";
    }
}

// Fixed 480x222 logical canvas: 60 columns at 8 pixels, 13 rows at 16 pixels.
// Not a font or display driver. No heap allocation, all untrusted bytes sanitized.
struct Frame {
    static constexpr std::size_t cols = 60, rows = 13, width = 480, height = 222;
    std::array<std::array<char, cols + 1>, rows> lines{};
    std::array<bool, rows> focused{};  // controller-owned; never inferred from user text
    bool blank{};
    unsigned brightness{75};
    // Reuse owner-held scratch without retaining previous screen text or focus.
    // Ordinary RAM clearing, not a cryptographic erasure guarantee.
    void clear() noexcept {
        for (auto& row : lines)
            row.fill(0);
        focused.fill(false);
        blank = false;
        brightness = 75;
    }
    void put(std::size_t row, std::string_view text, bool focus = false) noexcept {
        if (row >= rows) return;
        auto& line = lines[row];
        line.fill(0);
        focused[row] = focus;
        for (std::size_t i = 0; i < text.size() && i < cols; ++i) {
            const auto c = static_cast<unsigned char>(text[i]);
            line[i] = c >= 32 && c <= 126 ? static_cast<char>(c) : '?';
        }
    }
    // Prefer an ASCII space boundary only when all remaining bytes can still
    // fit in the available rows. Preserve spaces and hard-split long tokens;
    // sanitization remains in put(), and user text never controls focus.
    // Return false for oversized input rather than silently claiming completeness.
    bool wrap(std::size_t row, std::size_t limit, std::string_view text) noexcept {
        if (row >= rows) return text.empty();
        if (limit > rows - row) limit = rows - row;
        const bool fits = text.size() <= limit * cols;
        while (limit && !text.empty()) {
            auto take = text.size() < cols ? text.size() : cols;
            if (fits && text.size() > cols && limit > 1) {
                const auto capacity = (limit - 1) * cols;
                const auto minimum = text.size() > capacity ? text.size() - capacity : 1;
                // Break after the space, keeping every byte in order.
                for (auto i = take; i >= minimum; --i) {
                    if (text[i - 1] == ' ') {
                        take = i;
                        break;
                    }
                }
            }
            put(row++, text.substr(0, take));
            text.remove_prefix(take);
            --limit;
        }
        return fits;
    }
};
inline const char* frame_network(dualmesh::Network n) noexcept {
    return n == dualmesh::Network::meshcore ? "MeshCore" : "Meshtastic";
}
inline const char* frame_delivery(dualmesh::Delivery d) noexcept {
    using dualmesh::Delivery;
    switch (d) {
        case Delivery::queued:
            return "queued";
        case Delivery::submitted:
            return "submitted; not delivered";
        case Delivery::failed:
            return "rejected";
        case Delivery::deferred:
            return "deferred; not accepted";
        case Delivery::uncertain:
            return "uncertain; not retried";
    }
    return "unknown";
}
// Battery field for the status row: "72%", "~72%" for a voltage estimate,
// plus the USB state whenever the charger reports external power:
// CHG (charging), FULL (charge complete), USB (powered, not charging) or
// CHG! (charger fault; details on the Power screen).
inline void battery_badge(char (&out)[16], const pager_monitor::View& power) noexcept {
    const auto level = power.level();
    const auto charger = power.charger_display();
    const char* suffix = "";
    if (charger && charger->external_power())
        suffix = charger->faulted()           ? " CHG!"
                 : charger->charging()        ? " CHG"
                 : charger->charge_complete() ? " FULL"
                                              : " USB";
    if (level)
        std::snprintf(out, sizeof out, "%s%u%%%s", level->estimated() ? "~" : "",
                      static_cast<unsigned>(level->percent), suffix);
    else
        std::snprintf(out, sizeof out, "unknown%s", suffix);
}

// One-word power state for a header row, most urgent first.
inline const char* power_header(const pager_monitor::View& power) noexcept {
    if (power.battery && power.battery->overtemperature()) return "BATTERY TEMP!";
    if (power.battery && power.battery->shutdown_requested()) return "BATTERY CRITICAL";
    const auto charger = power.charger_display();
    if (!charger) return "POWER ?";
    if (!charger->external_power()) return "ON BATTERY";
    if (charger->faulted()) return "CHARGE FAULT";
    if (charger->charging()) return "CHARGING";
    if (charger->charge_complete()) return "CHARGED";
    return "USB POWER";
}

// Power screen rows 5..8: gauge profile, charger input/phase, faults, policy.
inline void render_power_details(Frame& frame, const pager_monitor::View& power) noexcept {
    char line[61]{};
    if (power.battery) {
        const auto& b = *power.battery;
        if (b.capacity_matches(pager_gauge::pager_capacity_mah))
            std::snprintf(line, sizeof line, "Gauge: %u mAh cell profile | %u%% SOC",
                          static_cast<unsigned>(b.design_mah), static_cast<unsigned>(b.percent));
        else
            std::snprintf(line, sizeof line, "Gauge: %u mAh default | using voltage estimate",
                          static_cast<unsigned>(b.design_mah));
        frame.put(5, line);
    }
    const auto charger = power.charger_display();
    if (charger) {
        if (charger->external_power())
            std::snprintf(line, sizeof line, "Charger: %s | %s%s",
                          pager_power::label(charger->input), pager_power::label(charger->phase),
                          charger->power_good ? "" : " | weak input");
        else
            std::snprintf(line, sizeof line, "Charger: on battery | %s",
                          pager_power::label(charger->phase));
        frame.put(6, line);
        if (charger->charge_fault != pager_power::ChargeFault::none)
            std::snprintf(line, sizeof line, "Charger fault: %s",
                          pager_power::label(charger->charge_fault));
        else if (charger->battery_overvoltage)
            std::snprintf(line, sizeof line, "Charger fault: battery overvoltage");
        else if (charger->thermistor != pager_power::Thermistor::normal)
            std::snprintf(line, sizeof line, "Battery temperature: %s",
                          pager_power::label(charger->thermistor));
        else
            std::snprintf(line, sizeof line, "Charger faults: none");
        frame.put(7, line);
    } else {
        frame.put(6, power.charger_state == pager_monitor::State::sampling
                         ? "Sampling charger..."
                         : "Charger not responding");
    }
    std::snprintf(line, sizeof line, "Charge limit %u mA, %u.%03u V (Meshable policy)",
                  pager_power::candidate_limit_ma, pager_power::charge_voltage_mv / 1000,
                  pager_power::charge_voltage_mv % 1000);
    frame.put(8, line);
}

// Single presentation owner; caller retains the output buffer. No shared global scratch.
// What every part of a frame is drawn from (v0.1.240: render_frame split into
// one function per review overlay group and per screen). `line` is the shared
// scratch line, as before. A part returns true when the frame is complete;
// false lets render_frame add the shared hint lines.
struct FrameInputs {
    Frame& frame;
    Shell& shell;
    const Controller& controls;
    std::optional<pager_monitor::Millis> now;
    std::uint32_t alert_failures, tone_failures, suppressed_alerts;
    const ReceiveHealth* health;
    std::optional<AlertLifecycle> alerts;
    EnergyIntent energy;
    decltype(std::declval<Shell&>().status()) status;
    pager_monitor::View power;
    char (&line)[61];
    NetworkActionResult network_result;
    const char* result;
};
// Screen: home
inline bool render_home(FrameInputs& in) noexcept {
    auto& frame = in.frame;
    auto& shell = in.shell;
    const auto& controls = in.controls;
    const auto& energy = in.energy;
    const auto& status = in.status;
    auto& line = in.line;
    const char* const items[] = {
        "Networks",
        "Compose Meshtastic",
        "Compose MeshCore",
        "Inbox",
        "Power",
        "Diagnostics",
        "Settings",
        "SD workspace",
        controls.countdown().state() == CountdownState::expired ? "Timer: EXPIRED"
        : controls.countdown().state() == CountdownState::running ||
                controls.countdown().state() == CountdownState::starting
            ? "Timer: active"
        : controls.countdown().state() == CountdownState::clock_fault ? "Timer: clock fault"
                                                                      : "Countdown timer",
        energy.mode == EnergyMode::saver ? "Energy Saver: ON (select to disable)"
                                         : "Energy Saver: OFF (select to enable)"};
    for (std::size_t i = 0; i < home_items; ++i) {
        if (i == 3)
            std::snprintf(line, sizeof(line), "%c Inbox | Unread MT:%zu MC:%zu",
                          controls.focus_index() == i ? '>' : ' ', status.mt_unread,
                          status.mc_unread);
        else
            std::snprintf(line, sizeof(line), "%c %s", controls.focus_index() == i ? '>' : ' ',
                          items[i]);
        if (shell.draft_paused() && (i == 1 || i == 2 || i == 7))
            std::snprintf(line, sizeof(line), "%c %s (resume draft first)",
                          controls.focus_index() == i ? '>' : ' ', items[i]);
        frame.put(2 + i, line, controls.focus_index() == i);
    }
    if (shell.draft_paused()) {
        std::snprintf(line, sizeof(line), "%c Resume %s draft (RAM)",
                      controls.focus_index() == home_items ? '>' : ' ',
                      frame_network(*shell.draft_network()));
        frame.put(12, line, controls.focus_index() == home_items);
    }
    return false;
}

// Screen: countdown
inline bool render_countdown(FrameInputs& in) noexcept {
    auto& frame = in.frame;
    const auto& controls = in.controls;
    auto& line = in.line;
    const auto& timer = controls.countdown();
    frame.put(2, "Countdown | RAM only | Not a safety alarm");
    switch (timer.state()) {
        case CountdownState::ready:
            std::snprintf(line, sizeof(line), "> %u minute%s", timer.minutes(),
                          timer.minutes() == 1 ? "" : "s");
            frame.put(4, line, true);
            frame.put(6, "Wheel: duration | Select: start");
            break;
        case CountdownState::starting:
        case CountdownState::running: {
            const auto seconds = timer.seconds_remaining();
            std::snprintf(line, sizeof(line), "%s %llu:%02llu remaining",
                          timer.state() == CountdownState::starting ? "Starting" : "Running",
                          static_cast<unsigned long long>(seconds / 60),
                          static_cast<unsigned long long>(seconds % 60));
            frame.put(4, line);
            frame.put(6, "Confirm: cancel | Back: keep running");
            break;
        }
        case CountdownState::expired:
            frame.put(4, "TIMER EXPIRED");
            frame.put(5, timer.alert() == CountdownAlert::accepted
                             ? "Sound request accepted; not audible proof"
                         : timer.alert() == CountdownAlert::suppressed
                             ? "Sound suppressed (mute / volume zero)"
                         : timer.alert() == CountdownAlert::rejected
                             ? "Sound request rejected; no retry"
                             : "Sound request pending");
            frame.put(6, "Confirm: acknowledge | No repeat");
            frame.put(7, "Already queued sound may still play");
            break;
        case CountdownState::clock_fault:
            frame.put(4, "Clock fault: timer unavailable");
            frame.put(6, "No alarm inferred from uncertain time");
            break;
    }
    frame.put(8, "Screen off / Saver do not stop the timer");
    frame.put(9, "Mute independent | No restart recovery");
    return false;
}

// Screen: networks
inline bool render_networks(FrameInputs& in) noexcept {
    auto& frame = in.frame;
    const auto& controls = in.controls;
    auto& line = in.line;
    const char* const result = in.result;
    constexpr const char* items[] = {"Meshtastic", "MeshCore", "Offline / Recover", "Queued outbox",
                                     "Control Center"};
    for (std::size_t i = 0; i < network_items; ++i) {
        std::snprintf(line, sizeof(line), "%c %s", controls.focus_index() == i ? '>' : ' ',
                      items[i]);
        frame.put(3 + i, line, controls.focus_index() == i);
    }
    frame.put(8, "Select opens review; one active network only");
    frame.put(9, result);
    return false;
}

// Screen: compose, review
inline bool render_compose_review(FrameInputs& in) noexcept {
    auto& frame = in.frame;
    auto& shell = in.shell;
    const auto& status = in.status;
    auto& line = in.line;
    std::snprintf(line, sizeof(line), "%s | %s | Wire limit unknown",
                  status.screen == Screen::review ? "Review before queueing" : "Compose",
                  shell.draft_network() ? frame_network(*shell.draft_network()) : "Unknown");
    frame.put(2, line);
    const bool destination_focus =
        shell.field() == Field::destination && status.screen == Screen::compose;
    const bool body_focus = shell.field() == Field::body && status.screen == Screen::compose;
    std::snprintf(line, sizeof(line), "%s%s (%zu/%zu bytes RAM)", destination_focus ? "> " : "",
                  shell.recipient_locked() ? "Locked recipient" : "Destination",
                  shell.destination().size(), dualmesh::max_address);
    frame.put(3, line, destination_focus);
    frame.wrap(4, 2, shell.destination());
    std::snprintf(line, sizeof(line), "%sMessage (%zu/%zu bytes RAM)", body_focus ? "> " : "",
                  shell.text().size(), dualmesh::max_text);
    frame.put(6, line, body_focus);
    frame.wrap(7, 3, shell.text());
    frame.put(10, dualmesh::reserved_fixture_label(shell.destination())
                      ? "Diagnostic label; choose a real destination"
                  : status.screen == Screen::review
                      ? (status.tx_held ? "Confirm queues held message; Back edits"
                                        : "Confirm queues only; Back edits")
                      : (shell.recipient_locked() ? "Select reviews | Recipient fixed"
                                                  : "Select changes field / reviews"));
    frame.put(11, status.screen == Screen::review
                      ? "Discard: review removal | Save draft shortcut"
                      : "Back: pause | Discard: review | Save draft shortcut");
    if (shell.draft_return()) frame.put(12, "Queue/discard returns to source view");
    return false;
}

// Screen: outbox
inline bool render_outbox(FrameInputs& in) noexcept {
    auto& frame = in.frame;
    auto& shell = in.shell;
    const auto& status = in.status;
    auto& line = in.line;
    dualmesh::Message msg{};
    const auto count = shell.outbox_count();
    if (shell.view_network())
        std::snprintf(line, sizeof(line), "Outbox %s | %zu/%zu | RAM",
                      frame_network(*shell.view_network()), shell.outbox_position(), count);
    else
        std::snprintf(line, sizeof(line), "Queued outbox | %zu/%zu | RAM only",
                      shell.outbox_position(), count);
    frame.put(2, line);
    if (shell.read_outbox(msg)) {
        std::snprintf(line, sizeof(line), "#%lu %s | Not submitted",
                      static_cast<unsigned long>(msg.id), frame_network(msg.network));
        frame.put(3, line);
        frame.wrap(4, 2, msg.destination.view());
        frame.wrap(6, 3, msg.text.view());
        frame.put(9, shell.outbox_cancel_armed()
                         ? (status.tx_held ? "Cancel review: queue held; no new submission"
                                           : "Cancel review: queue only; TX may proceed")
                         : "Select reviews cancellation; wheel browses");
        frame.put(10, shell.outbox_cancel_armed() ? "Confirm cancels exact ID | Back keeps"
                      : shell.draft_network()     ? "Draft exists; edit unavailable"
                                                  : "Dismiss: review move to draft");
    } else {
        frame.put(4, count ? "Selected item gone; rotate to select" : "No queued messages");
        frame.put(10, "Back: networks");
    }
    return false;
}

// Screen: tx_results
inline bool render_tx_results(FrameInputs& in) noexcept {
    auto& frame = in.frame;
    auto& shell = in.shell;
    auto& line = in.line;
    dualmesh::TerminalRecord t{};
    if (shell.view_network())
        std::snprintf(line, sizeof(line), "TX results %s | %zu/%zu | RAM",
                      frame_network(*shell.view_network()), shell.tx_result_position(),
                      shell.tx_result_count());
    else
        std::snprintf(line, sizeof(line), "TX results | %zu/%zu | RAM only",
                      shell.tx_result_position(), shell.tx_result_count());
    frame.put(2, line);
    if (shell.read_tx_result(t)) {
        std::snprintf(line, sizeof(line), "#%lu %s", static_cast<unsigned long>(t.id),
                      frame_network(t.network));
        frame.put(3, line);
        using K = dualmesh::TerminalKind;
        switch (t.kind) {
            case K::submitted:
                frame.put(4, "Adapter accepted; delivery unknown");
                break;
            case K::failed:
                frame.put(4, "Attempt failed; not retried");
                break;
            case K::uncertain:
                frame.put(4, "Acceptance uncertain; no replay");
                frame.put(5, "Check destination before sending again");
                break;
            case K::cancelled:
                frame.put(4, "Removed from local queue");
                break;
            case K::returned_to_draft:
                frame.put(4, "Returned to RAM editor; old ID retired");
                break;
        }
        std::snprintf(line, sizeof(line), "Busy deferrals: %lu",
                      static_cast<unsigned long>(t.deferrals));
        frame.put(6, line);
        if (t.kind == K::submitted) {
            using O = dualmesh::ProtocolObservation;
            const bool fixture = t.origin == dualmesh::ReportOrigin::public_mt_fixture;
            switch (t.observation) {
                case O::untracked:
                    break;
                case O::awaiting:
                    frame.put(5, fixture ? "Awaiting public MT fixture routing"
                                         : "Awaiting adapter report");
                    break;
                case O::response:
                    frame.put(5, fixture ? "Public MT fixture response; no delivery"
                                         : "Adapter response; not delivery proof");
                    break;
                case O::negative:
                    frame.put(5, fixture ? "Public MT fixture negative response"
                                         : "Adapter reported negative response");
                    break;
                case O::timeout:
                    frame.put(5, fixture ? "Public MT fixture timeout; no replay"
                                         : "Adapter reported timeout; no replay");
                    break;
                case O::session_ended:
                    frame.put(5, fixture ? "Public MT fixture tracking ended; no replay"
                                         : "Report tracking ended; no replay");
                    break;
            }
        }
        if (t.kind == K::failed) {
            using E = dualmesh::Error;
            const char* reason = "Unknown rejection";
            switch (t.error) {
                case E::invalid:
                    reason = "Invalid or stale authorization";
                    break;
                case E::offline:
                    reason = "Adapter offline";
                    break;
                case E::full:
                    reason = "Adapter capacity";
                    break;
                case E::transport:
                    reason = "Transport rejected";
                    break;
                case E::exhausted:
                    reason = "Adapter exhausted";
                    break;
                default:
                    break;
            }
            frame.put(5, reason);
        }
    } else
        frame.put(4, shell.tx_result_count() ? "Selected result aged out; rotate to browse"
                                             : "No terminal results this session");
    std::snprintf(
        line, sizeof(line),
        shell.view_network() ? "Older results omitted (all): %lu" : "Older results omitted: %lu",
        static_cast<unsigned long>(shell.tx_results_evicted()));
    frame.put(8, line);
    frame.put(9, "No destination or body retained here");
    frame.put(11, "Control Center: view network filter");
    frame.put(10, "Wheel: browse | Back: queued outbox");
    frame.put(12, "Read only; no ACK or resend action");
    return true;
}

// Screen: inbox
inline bool render_inbox(FrameInputs& in) noexcept {
    auto& frame = in.frame;
    auto& shell = in.shell;
    const auto& status = in.status;
    auto& line = in.line;
    dualmesh::IncomingMessage msg{};
    std::snprintf(line, sizeof(line), "%s | %zu/%zu matches | Type to filter",
                  shell.sender_scope() ? "Sender view" : "Inbox", shell.inbox_position(),
                  shell.inbox_matches());
    frame.put(2, line);
    std::snprintf(line, sizeof(line), "%s | Find: %.*s",
                  shell.view_network() ? frame_network(*shell.view_network()) : "All",
                  int(shell.inbox_query().size()), shell.inbox_query().data());
    frame.put(3, line);
    if (shell.read(msg)) {
        std::snprintf(line, sizeof(line), "%s | %s", frame_network(msg.network),
                      dualmesh::ingress_label(msg.origin, msg.sender.view()));
        frame.put(4, line);
        frame.wrap(5, 2, msg.sender.view());
        frame.wrap(7, 3, msg.text.view());
        frame.put(10, !dualmesh::replyable_origin(msg.origin, msg.sender.view())
                          ? "Diagnostic only | No reply | Dismiss: actions"
                      : shell.draft_paused() ? "Draft paused | Reply unavailable | Dismiss: actions"
                      : shell.sender_scope()
                          ? "Back: inbox | Select reply | Dismiss: actions"
                          : "Confirm: sender view | Select reply | Dismiss: actions");
        if (shell.can_open_sender_history())
            frame.put(10, dualmesh::replyable_origin(msg.origin, msg.sender.view())
                              ? "Confirm: history | Select: reply | Back: inbox"
                              : "Confirm: history | No reply | Back: inbox");
        std::snprintf(line, sizeof(line), "%s | Unread MT:%zu MC:%zu (RAM)%s",
                      msg.unread ? "Unread" : "Read", status.mt_unread, status.mc_unread,
                      shell.inbox_unread_only() ? " | Filter ON" : "");
        frame.put(11, line);
        if (shell.review_history_capture())
            frame.put(12, "Save draft key: review copy to RAM history");
        const auto label = shell.contact_label(msg.network, msg.sender.view(), msg.origin);
        if (!label.empty()) {
            std::snprintf(line, sizeof(line), "%s %zu/%zu | Local: %.*s",
                          shell.sender_scope() ? "Sender" : "Inbox", shell.inbox_position(),
                          shell.inbox_matches(), int(label.size()), label.data());
            frame.put(2, line);
        }
    } else {
        frame.put(4, status.inbox_pending ? "No selected match; turn wheel or edit filter"
                                          : "Inbox empty");
        if (shell.inbox_unread_only()) frame.put(11, "Unread filter ON | Dismiss: show all option");
        if (auto network = shell.sender_scope_network()) {
            std::snprintf(
                line, sizeof(line), "%s | %s", frame_network(*network),
                dualmesh::ingress_label(shell.sender_scope_origin(), shell.sender_scope_peer()));
            frame.put(5, line);
            frame.wrap(6, 2, shell.sender_scope_peer());
            frame.put(10, "Back: inbox | Type or erase to change filter");
        }
    }
    return false;
}

// Screen: power
inline bool render_power(FrameInputs& in) noexcept {
    auto& frame = in.frame;
    const auto& power = in.power;
    auto& line = in.line;
    frame.put(2, "Power monitor");
    if (power.battery) {
        const auto& b = *power.battery;
        std::snprintf(line, sizeof(line), "%u mV | %ld mA", unsigned(b.millivolts),
                      static_cast<long>(b.milliamps));
        frame.put(3, line);
        std::snprintf(line, sizeof(line), "%u / %u mAh", unsigned(b.remaining_mah),
                      unsigned(b.full_mah));
        frame.put(4, line);
    } else
        frame.put(3, power.transport_unavailable ? "Power transport unavailable; battery unknown"
                     : power.gauge_state == pager_monitor::State::sampling
                         ? "Sampling battery..."
                         : "Gauge unavailable or expired");
    render_power_details(frame, power);
    return false;
}

// Screen: settings
inline bool render_settings(FrameInputs& in) noexcept {
    auto& frame = in.frame;
    const auto& controls = in.controls;
    auto& line = in.line;
    const auto& prefs = controls.settings().value();
    frame.put(2, "Device settings | select to change");
    const auto mark = [&](unsigned i) { return controls.focus_index() == i ? '>' : ' '; };
    std::snprintf(line, sizeof(line), "%c Brightness: %u%%", mark(0), unsigned(prefs.brightness));
    frame.put(3, line, controls.focus_index() == 0);
    std::snprintf(line, sizeof(line), "%c Alert volume: %u%%", mark(1), unsigned(prefs.volume));
    frame.put(4, line, controls.focus_index() == 1);
    std::snprintf(line, sizeof(line), "%c Keyboard light: %s", mark(2),
                  prefs.keyboard_light ? "ON" : "OFF");
    frame.put(5, line, controls.focus_index() == 2);
    std::snprintf(line, sizeof(line), "%c Explicit mute: %s", mark(3), prefs.mute ? "ON" : "OFF");
    frame.put(6, line, controls.focus_index() == 3);
    std::snprintf(line, sizeof(line), "%c Save settings to SD", mark(4));
    frame.put(7, line, controls.focus_index() == 4);
    std::snprintf(line, sizeof(line), "%c Reload settings from SD", mark(5));
    frame.put(8, line, controls.focus_index() == 5);
    std::snprintf(line, sizeof(line), "%c Recheck saved baseline (keep RAM)", mark(6));
    frame.put(9, line, controls.focus_index() == 6);
    const char* state = "Not saved";
    switch (controls.settings().status()) {
        case SettingsStatus::loaded:
            state = "Loaded";
            break;
        case SettingsStatus::dirty:
            state = "Unsaved changes";
            break;
        case SettingsStatus::load_requested:
            state = "Reload requested; awaiting SD";
            break;
        case SettingsStatus::reload_canceled:
            state = "Reload canceled; live values retained";
            break;
        case SettingsStatus::recovered:
            state = "Recovered older SD record; repair required";
            break;
        case SettingsStatus::save_requested:
            state = "Save requested; awaiting storage";
            break;
        case SettingsStatus::saved:
            state = "Saved and read back";
            break;
        case SettingsStatus::unavailable:
            state = "Storage unavailable";
            break;
        case SettingsStatus::unsupported:
            state = "Unsupported settings schema; writes locked";
            break;
        case SettingsStatus::missing:
            state = "No saved SD settings";
            break;
        case SettingsStatus::invalid:
            state = "Invalid stored settings";
            break;
        case SettingsStatus::failed:
            state = "Save failed; live values retained";
            break;
        case SettingsStatus::baseline_requested:
            state = "Recheck requested; no RAM replacement";
            break;
        case SettingsStatus::baseline_checked:
            state = baseline_check_text(controls.settings().baseline_check());
            break;
        default:
            break;
    }
    frame.put(10,
              controls.storage_retired() ? "Storage session retired; inspect and restart" : state);
    frame.put(11, controls.storage_retired() ? "Live settings remain in RAM"
                  : controls.settings().changes_pending()
                      ? "RAM changes; explicit SD save required"
                      : "Back: return | Saver independent of mute");
    return false;
}

// Screen: workspace
inline bool render_workspace(FrameInputs& in) noexcept {
    auto& frame = in.frame;
    auto& shell = in.shell;
    const auto& controls = in.controls;
    auto& line = in.line;
    const auto* w = shell.workspace();
    frame.put(2, controls.workspace_reload_available()
                     ? "SD workspace | plaintext | R: reload clean RAM"
                     : "SD workspace | plaintext; keep card private");
    if (!w) {
        frame.put(3, "Workspace unavailable");
        return false;
    }
    const char* items[] = {
        "Message history",
        "Contacts",
        "Open saved draft",
        w->recording() ? "Archive ON (select to disable)" : "Archive OFF (select to enable)",
        "Save workspace to SD",
        controls.initialization_offered() ? "Initialize SD (erase warning)"
                                          : "Initialize SD unavailable",
        "Recheck saved baseline (keep RAM)",
        "Browse disk shelf (public test)"};
    for (std::size_t i = 0; i < controls.workspace_item_count(); ++i) {
        if (i == 3 && w->history_size() == history_capacity)
            std::snprintf(line, sizeof(line), "%c Archive %s | FULL %zu/%zu | Lost %lu",
                          controls.focus_index() == i ? '>' : ' ', w->recording() ? "ON" : "OFF",
                          w->history_size(), history_capacity,
                          static_cast<unsigned long>(w->dropped()));
        else
            std::snprintf(line, sizeof(line), "%c %s", controls.focus_index() == i ? '>' : ' ',
                          items[i]);
        frame.put(3 + i, line, controls.focus_index() == i);
    }
    const char* state = "SD unavailable";
    switch (controls.workspace_status()) {
        case WorkspaceStatus::missing:
            state = "No saved workspace";
            break;
        case WorkspaceStatus::loaded:
            state = "Loaded from SD";
            break;
        case WorkspaceStatus::recovered:
            state = "Recovered; writes locked";
            break;
        case WorkspaceStatus::invalid:
            state = "Invalid; writes locked";
            break;
        case WorkspaceStatus::requested:
            state = "Save requested";
            break;
        case WorkspaceStatus::saved:
            state = "Last save read back";
            break;
        case WorkspaceStatus::unsupported:
            state = "Unsupported workspace schema; writes locked";
            break;
        case WorkspaceStatus::failed:
            state = "Save failed; RAM retained";
            break;
        case WorkspaceStatus::reload_requested:
            state = "Reload pending; navigation cancels";
            break;
        case WorkspaceStatus::reload_canceled:
            state = "Reload canceled; RAM retained";
            break;
        case WorkspaceStatus::reload_missing:
            state = "No saved workspace; RAM retained";
            break;
        case WorkspaceStatus::reload_failed:
            state = "Reload failed; RAM retained";
            break;
        case WorkspaceStatus::baseline_requested:
            state = "Recheck requested; no RAM replacement";
            break;
        case WorkspaceStatus::baseline_checked:
            state = baseline_check_text(controls.workspace_baseline_check());
            break;
        default:
            break;
    }
    const auto status_row = controls.archive_available() ? 11u : 10u;
    if (const auto request = controls.archive_request();
        request && controls.archive_request_current(*request))
        state = request->seal ? "History seal pending; after dispatch no undo"
                              : "Disk shelf capture pending; navigate to cancel";
    if (controls.focus_index() == 7 && controls.last_archive_seal() &&
        (!controls.archive_request() ||
         !controls.archive_request_current(*controls.archive_request()))) {
        const auto& outcome = *controls.last_archive_seal();
        std::snprintf(line, sizeof(line), "Last seal: %s%s", archive_seal_text(outcome.result),
                      outcome.current ? "" : " (old request)");
        frame.put(status_row, line);
    } else
        frame.put(status_row, controls.storage_retired()
                                  ? "Storage session retired; inspect and restart"
                                  : state);
    std::snprintf(line, sizeof(line), "History %zu/%zu | Contacts %zu/%zu | Draft %s",
                  w->history_size(), history_capacity, w->contact_size(), contact_capacity,
                  w->draft() ? "yes" : "no");
    frame.put(status_row + 1, controls.storage_retired() ? "RAM retained; disk outcome uncertain"
                              : controls.workspace_changes_pending()
                                  ? "RAM changes; explicit SD save required"
                                  : line);
    return false;
}

// Screen: sd_initialize
inline bool render_sd_initialize(FrameInputs& in) noexcept {
    auto& frame = in.frame;
    const auto& controls = in.controls;
    const auto& status = in.status;
    frame.put(2, "Initialize SD | ERASES ALL CARD DATA");
    frame.put(3, "Back up files first. Back cancels.");
    if (!controls.initialization_armed()) {
        frame.put(5, "Review canceled; return to workspace");
        return false;
    }
    if (status.active || status.release_pending) {
        frame.put(5, "Network active or release uncertain");
        frame.put(6, "Cancel; choose offline maintenance explicitly");
        return false;
    }
    frame.put(5, "Type ERASE SD then Confirm");
    frame.put(6, controls.initialization_phrase());
    frame.put(8, controls.initialization_requested()
                     ? "Request pending; physical formatter not enabled"
                     : "Requires verified exclusive media access");
    return false;
}

// Screen: archive_shelf
inline bool render_archive_shelf(FrameInputs& in) noexcept {
    auto& frame = in.frame;
    auto& shell = in.shell;
    auto& line = in.line;
    frame.put(2, "Disk shelf snapshot | read-only, public test");
    const auto* a = shell.archive_view();
    if (!a) {
        frame.put(3, "Snapshot closed; reopen offline");
        return false;
    }
    std::snprintf(line, sizeof(line), "%s | %u/%u matches | %u entries",
                  a->scoped()    ? "Exact scope"
                  : a->network() ? frame_network(*a->network())
                                 : "All",
                  a->position(), a->matches(), a->entries());
    frame.put(3, line);
    std::snprintf(line, sizeof(line), "Find: %.*s", int(a->query().size()), a->query().data());
    frame.put(4, line);
    if (const auto* row = a->selected()) {
        const auto& e = row->message;
        std::snprintf(line, sizeof(line), "%u:%u %s | %s", row->segment + 1, row->entry + 1,
                      frame_network(e.network),
                      e.kind == HistoryKind::queued
                          ? "Queued (not delivered)"
                          : dualmesh::ingress_label(history_origin(e.kind), e.peer.view()));
        frame.put(5, line);
        frame.wrap(6, 2, e.peer.view());
        frame.wrap(8, 3, e.body.view());
    } else
        frame.put(5, "No matching entries");
    frame.put(11, a->scoped() ? "Wheel / Type | Back: leave scope"
                              : "Wheel / Type | Select: network | Confirm: scope");
    frame.put(12, "No reply or delete | Back: close snapshot");
    return false;
}

// Screen: history
inline bool render_history(FrameInputs& in) noexcept {
    auto& frame = in.frame;
    auto& shell = in.shell;
    auto& line = in.line;
    const auto* w = shell.workspace();
    const auto* entry = shell.read_history();
    frame.put(2, shell.history_from_contact() ? "Contact history | retained, not delivery proof"
                 : shell.history_from_inbox() ? "Sender history | retained, not delivery proof"
                 : shell.history_scope()      ? "History | sender/network scope (unverified)"
                                              : "History | archived, not live inbox/outbox");
    if (w && w->history_size() == history_capacity)
        std::snprintf(line, sizeof(line), "FULL | Lost %lu | %s | Find: %.*s",
                      static_cast<unsigned long>(w->dropped()),
                      shell.view_network() ? frame_network(*shell.view_network()) : "All",
                      int(shell.history_query().size()), shell.history_query().data());
    else
        std::snprintf(line, sizeof(line), "%s | Find: %.*s",
                      shell.view_network() ? frame_network(*shell.view_network()) : "All",
                      int(shell.history_query().size()), shell.history_query().data());
    frame.put(3, line);
    if (!entry) {
        frame.put(4, "No selected match; type or turn wheel");
        if (shell.history_scope()) {
            std::snprintf(
                line, sizeof(line), "%s | %s", frame_network(*shell.history_scope_network()),
                dualmesh::ingress_label(shell.history_scope_origin(), shell.history_scope_peer()));
            frame.put(5, line);
            frame.wrap(6, 2, shell.history_scope_peer());
        }
        frame.put(10, shell.history_from_contact() && !shell.history_contact_current()
                          ? "Contact changed; Back to contacts"
                      : shell.can_compose_history_scope() ? "Confirm: new draft | Back: return"
                                                          : "");
        if (shell.matching_conversation_draft())
            frame.put(12, "Resume: review matching saved draft");
        frame.put(11, shell.history_scope() || shell.view_network() ? "No clear-all in this view"
                      : shell.history_from_inbox()
                          ? "Back: sender inbox | No clear-all in this view"
                          : "Back: exit scope/view | Dismiss: review clear all");
        return false;
    }
    std::snprintf(line, sizeof(line), "%zu/%zu | %s | %s", shell.history_position(),
                  shell.history_matches_count(), frame_network(entry->network),
                  entry->kind == HistoryKind::queued ? "Queued (not delivered)"
                  : entry->kind == HistoryKind::received &&
                          !dualmesh::reserved_fixture_label(entry->peer.view())
                      ? "RX"
                      : dualmesh::ingress_label(history_origin(entry->kind), entry->peer.view()));
    frame.put(4, line);
    frame.wrap(5, 2, entry->peer.view());
    frame.wrap(7, 3, entry->body.view());
    std::snprintf(line, sizeof(line), "Wheel / Type filter | Confirm scope | Losses: %lu",
                  static_cast<unsigned long>(w->dropped()));
    frame.put(10, line);
    if (shell.history_from_contact())
        frame.put(10, shell.history_contact_current() ? "Confirm: new draft | Back: contacts"
                                                      : "Contact changed; Back to contacts");
    else if (shell.can_compose_history_scope())
        frame.put(10, "Confirm: new draft | Back: return");
    else if (shell.history_from_inbox())
        frame.put(10, "Wheel / Type filter | Back: sender inbox");
    if (shell.matching_conversation_draft())
        frame.put(10, "Confirm: new | Resume: saved draft | Back");
    const bool replyable =
        entry->kind == HistoryKind::received &&
        dualmesh::replyable_origin(history_origin(entry->kind), entry->peer.view());
    frame.put(11, (shell.history_scope() || shell.view_network())
                      ? (replyable ? "Discard: one | Select: reply | No clear-all"
                                   : "Discard: one | No reply | No clear-all")
                      : (replyable ? "Discard: one | Dismiss: all | Select: reply"
                                   : "Discard: one | Dismiss: all | No reply"));
    const auto label =
        shell.contact_label(entry->network, entry->peer.view(), history_origin(entry->kind));
    if (!label.empty()) {
        std::snprintf(line, sizeof(line), "Local label (unverified): %.*s", int(label.size()),
                      label.data());
        frame.put(12, line);
    }
    return false;
}

// Screen: contacts
inline bool render_contacts(FrameInputs& in) noexcept {
    auto& frame = in.frame;
    auto& shell = in.shell;
    const auto& controls = in.controls;
    auto& line = in.line;
    const auto* w = shell.workspace();
    const auto index = shell.contact_index_at(controls.focus_index());
    const auto* c = w && index ? w->contact(*index) : nullptr;
    frame.put(2, "Contacts | network-qualified");
    if (controls.workspace_changes_pending())
        frame.put(9, "RAM changes; explicit SD save required");
    std::snprintf(line, sizeof(line), "%s | Find: %.*s",
                  shell.view_network() ? frame_network(*shell.view_network()) : "All",
                  int(shell.contact_query().size()), shell.contact_query().data());
    frame.put(11, line);
    if (!c) {
        frame.put(3, !shell.contact_view_current() ? "Contacts changed; turn wheel to refresh"
                     : w && index && *index == w->contact_size() ? "Add contact | Select to edit"
                                                                 : "No selected contact");
        return false;
    }
    std::snprintf(line, sizeof(line), "%zu/%zu | %s", controls.focus_index() + 1,
                  shell.contact_matches_count(), frame_network(c->network));
    frame.put(3, line);
    frame.wrap(4, 2, c->label.view());
    frame.wrap(7, 2, c->peer.view());
    frame.put(10, "Select compose | Confirm actions | Dismiss remove");
    return false;
}

// Screen: draft_replace
inline bool render_draft_replace(FrameInputs& in) noexcept {
    auto& frame = in.frame;
    auto& shell = in.shell;
    const auto& controls = in.controls;
    frame.put(2, "Replace existing saved draft? | RAM then SD save");
    if (const auto* w = shell.workspace(); w && w->draft()) {
        const auto& d = *w->draft();
        frame.put(3, frame_network(d.network));
        frame.wrap(4, 2, d.peer.view());
        frame.put(6, "Old body preview (not complete):");
        frame.put(7, d.body.view());
    }
    frame.put(8, "Cancel (keep both drafts)", controls.focus_index() == 0);
    frame.put(9,
              shell.draft_replace_current() ? "Replace and request SD save"
                                            : "Data changed; cancel and reopen",
              controls.focus_index() == 1);
    frame.put(10, "No queueing; old disk slots may retain content");
    return false;
}

// Screen: workspace_remove
inline bool render_workspace_remove(FrameInputs& in) noexcept {
    auto& frame = in.frame;
    auto& shell = in.shell;
    const auto& controls = in.controls;
    auto& line = in.line;
    frame.put(2, "Remove local RAM data | Not secure erase");
    if (shell.remove_kind() == RemoveKind::contact) {
        const auto& c = shell.remove_contact();
        frame.put(3, frame_network(c.network));
        frame.wrap(4, 2, c.label.view());
        frame.wrap(6, 2, c.peer.view());
    } else if (shell.remove_kind() == RemoveKind::draft)
        frame.put(3, "Remove saved draft from RAM only");
    else if (shell.remove_kind() == RemoveKind::history_entry) {
        frame.put(2, "Remove ONE reviewed history entry | RAM only");
        if (const auto* e = shell.remove_history_entry()) {
            std::snprintf(line, sizeof(line), "%s | %s", frame_network(e->network),
                          e->kind == HistoryKind::queued
                              ? "Queued; not delivered"
                              : dualmesh::ingress_label(history_origin(e->kind), e->peer.view()));
            frame.put(3, line);
            frame.wrap(4, 2, e->peer.view());
            frame.wrap(6, 3, e->body.view());
        }
        frame.put(9, "Cancel (safe)", controls.focus_index() == 0);
        frame.put(
            10, shell.remove_current() ? "Remove one from RAM" : "Data changed; cancel and reopen",
            controls.focus_index() == 1);
        frame.put(11, "Explicit SD save needed; old slots may retain data");
        frame.put(12, "Other copies unaffected; not secure erase");
        return false;
    } else {
        std::snprintf(line, sizeof(line), "Clear ALL %zu archived entries (not just matches)",
                      shell.remove_count());
        frame.put(3, line);
    }
    frame.put(8, "Cancel (safe)", controls.focus_index() == 0);
    frame.put(9, shell.remove_current() ? "Remove from RAM" : "Data changed; cancel and reopen",
              controls.focus_index() == 1);
    frame.put(10, "Explicit SD save needed; old slots may retain data");
    return false;
}

// Screen: contact_edit
inline bool render_contact_edit(FrameInputs& in) noexcept {
    auto& frame = in.frame;
    auto& shell = in.shell;
    const auto& c = shell.editing_contact();
    const auto f = shell.contact_field();
    frame.put(2, shell.capturing_contact()  ? "Add sender label | identity unverified"
                 : shell.renaming_contact() ? "Rename local label | identity unverified"
                                            : "Add contact | identity unverified");
    frame.put(3, frame_network(c.network), f == ContactField::network);
    frame.put(4, "Address", f == ContactField::peer);
    frame.wrap(5, 2, c.peer.view());
    frame.put(7, "Label", f == ContactField::label);
    frame.wrap(8, 2, c.label.view());
    switch (shell.contact_error()) {
        case ContactEditError::none:
            break;
        case ContactEditError::incomplete:
            frame.put(9, "Address and label required");
            break;
        case ContactEditError::duplicate:
            frame.put(9, "Contact exists; Back and rename instead");
            break;
        case ContactEditError::changed:
            frame.put(9, "Contact changed; Back and reopen");
            break;
        case ContactEditError::full:
            frame.put(9, "Contacts full; nothing added");
            break;
        case ContactEditError::invalid:
            frame.put(9, "Invalid contact; nothing changed");
            break;
    }
    frame.put(10, (shell.renaming_contact() || shell.capturing_contact())
                      ? "Confirm applies RAM | Back cancels"
                      : "Wheel: field | Select: network | Confirm: RAM | Back: cancel");
    return false;
}

// Screen: diagnostics
inline bool render_diagnostics(FrameInputs& in) noexcept {
    auto& frame = in.frame;
    auto& shell = in.shell;
    const auto& controls = in.controls;
    const auto alert_failures = in.alert_failures;
    const auto tone_failures = in.tone_failures;
    const auto suppressed_alerts = in.suppressed_alerts;
    const auto* health = in.health;
    const auto& alerts = in.alerts;
    const auto& status = in.status;
    auto& line = in.line;
    if (shell.diagnostic_page() == DiagnosticPage::alerts) {
        frame.put(2, "Alert queue | runtime RAM counts");
        if (!alerts) {
            frame.put(3, "Alert lifecycle unavailable");
            frame.put(12, "Wheel/Select: page | Back: home");
            return true;
        }
        const auto a = *alerts;
        std::snprintf(line, sizeof(line), "Accepted: %lu | Pending: %zu", (unsigned long)a.accepted,
                      a.pending);
        frame.put(3, line);
        frame.put(4, a.blocked  ? "Audio release uncertain; queue blocked"
                     : a.active ? "Tone session active"
                                : "No active tone session");
        std::snprintf(line, sizeof(line), "Port reported finished: %lu", (unsigned long)a.finished);
        frame.put(5, line);
        std::snprintf(line, sizeof(line), "Port reported failure: %lu", (unsigned long)a.failed);
        frame.put(6, line);
        std::snprintf(line, sizeof(line), "Cancelled; release confirmed: %lu",
                      (unsigned long)a.cancelled);
        frame.put(7, line);
        std::snprintf(line, sizeof(line), "Queued discarded by mute: %lu",
                      (unsigned long)a.muted_discarded);
        frame.put(8, line);
        std::snprintf(line, sizeof(line), "Queued discarded by fault: %lu",
                      (unsigned long)a.fault_discarded);
        frame.put(9, line);
        std::snprintf(line, sizeof(line), "Active release uncertain: %lu",
                      (unsigned long)a.uncertain);
        frame.put(10, line);
        frame.put(11, a.saturated ? "Counter limit reached; totals incomplete"
                                  : "RX + timer requests; not audible proof");
        frame.put(12, "Wheel/Select: page | Back: home");
        return true;
    }
    if (shell.diagnostic_page() != DiagnosticPage::summary) {
        const auto n = shell.diagnostic_page() == DiagnosticPage::meshtastic
                           ? dualmesh::Network::meshtastic
                           : dualmesh::Network::meshcore;
        std::snprintf(line, sizeof(line), "%s RX | runtime RAM counts", frame_network(n));
        frame.put(2, line);
        if (!health) {
            frame.put(3, "Runtime observations unavailable");
            frame.put(12, "Wheel/Select: page | Back: home");
            return true;
        }
        const auto r = health->row(n);
        std::snprintf(line, sizeof(line), "Inbox retained: %lu | Missed: %lu",
                      (unsigned long)r.inbox_retained, (unsigned long)r.inbox_missed);
        frame.put(3, line);
        std::snprintf(line, sizeof(line), "RAM history: %lu | Of missed: %lu",
                      (unsigned long)r.history_retained, (unsigned long)r.missed_history_retained);
        frame.put(4, line);
        std::snprintf(line, sizeof(line), "History off: %lu | Unavailable: %lu",
                      (unsigned long)r.history_disabled, (unsigned long)r.history_unavailable);
        frame.put(5, line);
        std::snprintf(line, sizeof(line), "History rejected: %lu",
                      (unsigned long)r.history_rejected);
        frame.put(6, line);
        std::snprintf(line, sizeof(line), "Alert request accepted: %lu",
                      (unsigned long)r.alert_accepted);
        frame.put(7, line);
        std::snprintf(line, sizeof(line), "Alert rejected: %lu | Muted: %lu",
                      (unsigned long)r.alert_rejected, (unsigned long)r.alert_muted);
        frame.put(8, line);
        std::snprintf(line, sizeof(line), "Invalid decoded inputs (all): %lu",
                      (unsigned long)health->invalid_inputs());
        frame.put(9, line);
        std::snprintf(line, sizeof(line), "All protocol faults: %lu",
                      (unsigned long)health->protocol_faults());
        frame.put(10, line);
        frame.put(11, health->saturated() ? "Counter limit reached; totals incomplete"
                                          : "Not RF loss, durable save or audible proof");
        frame.put(12, "Wheel/Select: page | Back: home");
        return true;
    }
    frame.put(2, "Diagnostics | physical support unverified");
    std::snprintf(line, sizeof(line), "Alert requests rejected: %lu",
                  static_cast<unsigned long>(alert_failures));
    frame.put(3, line);
    std::snprintf(line, sizeof(line), "Tone failures: %lu",
                  static_cast<unsigned long>(tone_failures));
    frame.put(5, line);
    frame.put(4, controls.energy_clock_fault() ? "Energy clock fault" : "Energy clock OK");
    std::snprintf(line, sizeof(line), "RX not retained in inbox: %lu",
                  static_cast<unsigned long>(status.inbox_rejected));
    frame.put(6, line);
    if (const auto* w = shell.workspace()) {
        std::snprintf(line, sizeof(line), "Archive recording rejects: %lu",
                      static_cast<unsigned long>(w->dropped()));
        frame.put(7, line);
    }
    std::snprintf(line, sizeof(line), "RX alerts suppressed: %lu",
                  static_cast<unsigned long>(suppressed_alerts));
    frame.put(8, line);
    if (status.last_tx_attempt) {
        const auto& tx = *status.last_tx_attempt;
        std::snprintf(line, sizeof(line), "Last TX #%lu: %s", static_cast<unsigned long>(tx.id),
                      frame_delivery(tx.delivery));
        frame.put(9, line);
    }
    if (status.last_tx_attempt && status.last_tx_attempt->delivery == dualmesh::Delivery::uncertain)
        frame.put(10, "Check destination before sending again");
    frame.put(12, "Wheel/Select: RX details | Back: home");
    return true;
}

inline bool render_settings_reload_review(FrameInputs& in) noexcept {
    auto& frame = in.frame;
    const auto& controls = in.controls;
    auto& line = in.line;
    frame.put(2, "Replace unsaved settings from SD?");
    frame.put(3, controls.settings_reload_review_current()
                     ? "Current RAM preferences will be replaced"
                     : "Preferences or context changed; reopen review");
    const auto& p = controls.settings().value();
    std::snprintf(line, sizeof(line), "Brightness %u%% | Volume %u%%", unsigned(p.brightness),
                  unsigned(p.volume));
    frame.put(4, line);
    std::snprintf(line, sizeof(line), "Mute %s | Saver %s | Key light %s", p.mute ? "ON" : "OFF",
                  p.saver ? "ON" : "OFF", p.keyboard_light ? "ON" : "OFF");
    frame.put(5, line);
    frame.put(6, "Saved values may change alert and power intent");
    frame.put(9, "Keep RAM (safe)", controls.overlay_focus() == 0);
    frame.put(10, "Reload saved preferences", controls.overlay_focus() == 1);
    frame.put(12, "Read only; navigation or sleep cancels");
    return true;
}

inline bool render_queue_resume_review(FrameInputs& in) noexcept {
    auto& frame = in.frame;
    const auto& controls = in.controls;
    const auto& status = in.status;
    auto& line = in.line;
    frame.put(2, "Resume outgoing queue on both networks?");
    frame.put(3, controls.queue_resume_current() ? "Review current queue and network"
                                                 : "Queue, network or TX grant changed");
    std::snprintf(line, sizeof(line), "Queued MT:%zu MC:%zu | RAM only", status.meshtastic_pending,
                  status.meshcore_pending);
    frame.put(4, line);
    std::snprintf(line, sizeof(line), "Active: %s",
                  status.active ? frame_network(*status.active) : "Offline");
    frame.put(5, line);
    frame.put(6, "Active queue may submit on the next tick");
    frame.put(7, "Other queue may submit when its network is active");
    frame.put(9, "Keep held (safe)", controls.overlay_focus() == 0);
    frame.put(10, "Resume both queues", controls.overlay_focus() == 1);
    frame.put(12, "No resend of retired IDs; no delivery promise");
    return true;
}

inline bool render_contact_actions(FrameInputs& in) noexcept {
    auto& frame = in.frame;
    const auto& controls = in.controls;
    frame.put(2, "Contact actions | local, unverified");
    if (controls.contact_action_current()) {
        const auto& c = *controls.contact_action();
        frame.put(3, frame_network(c.network));
        frame.wrap(4, 2, c.label.view());
        frame.wrap(6, 2, c.peer.view());
    } else
        frame.put(3, "Contact changed; cancel and reopen");
    frame.put(9, "Cancel (safe)", controls.overlay_focus() == 0);
    frame.put(10, "Open retained conversation", controls.overlay_focus() == 1);
    frame.put(11, "Rename local label", controls.overlay_focus() == 2);
    frame.put(12, "No network action or disk write");
    return true;
}

inline bool render_conversation_draft_review(FrameInputs& in) noexcept {
    auto& frame = in.frame;
    auto& shell = in.shell;
    const auto& controls = in.controls;
    frame.put(2, "Open saved draft for this conversation?");
    if (controls.conversation_draft_current()) {
        const auto* d = shell.matching_conversation_draft();
        frame.put(3, frame_network(d->network));
        frame.wrap(4, 2, d->peer.view());
        frame.wrap(6, 3, d->body.view());
    } else
        frame.put(3, "Saved draft changed; cancel and reopen");
    frame.put(9, "Cancel (safe)", controls.overlay_focus() == 0);
    frame.put(10, "Open saved draft", controls.overlay_focus() == 1);
    frame.put(11, "Editor only; no send or disk write");
    return true;
}

inline bool render_draft_discard_review(FrameInputs& in) noexcept {
    auto& frame = in.frame;
    auto& shell = in.shell;
    const auto& controls = in.controls;
    frame.put(2, "Discard unsent RAM draft?");
    if (controls.draft_discard_current()) {
        frame.put(3, frame_network(*shell.draft_network()));
        frame.wrap(4, 2, shell.destination());
        frame.wrap(6, 3, shell.text());
    } else
        frame.put(3, "Draft changed; cancel and review again");
    frame.put(9, "Keep draft (safe)", controls.overlay_focus() == 0);
    frame.put(10, "Discard RAM draft", controls.overlay_focus() == 1);
    frame.put(11, "Saved copy and queued messages unaffected");
    return true;
}

inline bool render_outbox_edit_review(FrameInputs& in) noexcept {
    auto& frame = in.frame;
    auto& shell = in.shell;
    const auto& controls = in.controls;
    auto& line = in.line;
    frame.put(2, "Return queued message to draft?");
    dualmesh::Message msg{};
    if (controls.outbox_edit_current() && shell.read_outbox(msg)) {
        std::snprintf(line, sizeof(line), "#%lu %s | Not submitted",
                      static_cast<unsigned long>(msg.id), frame_network(msg.network));
        frame.put(3, line);
        frame.wrap(4, 2, msg.destination.view());
        frame.wrap(6, 3, msg.text.view());
    } else
        frame.put(3, "Queue changed; cancel and reopen");
    frame.put(9, "Keep queued (safe)", controls.overlay_focus() == 0);
    frame.put(10, "Move to RAM draft", controls.overlay_focus() == 1);
    frame.put(11, "TX may proceed until applied; cannot retract");
    frame.put(12, "Review again before queueing a new ID");
    return true;
}

inline bool render_inbox_cleanup_review(FrameInputs& in) noexcept {
    auto& frame = in.frame;
    auto& shell = in.shell;
    const auto& controls = in.controls;
    auto& line = in.line;
    frame.put(2, "Review cleanup | already-read RAM only");
    std::snprintf(line, sizeof(line), "%zu read matches in current view",
                  controls.inbox_cleanup_count());
    frame.put(3, line);
    frame.put(4, controls.inbox_cleanup_current() ? "Unread arrivals remain; no archive changes"
                                                  : "Read set changed; cancel and reopen");
    std::snprintf(line, sizeof(line), "%s | Find: %.*s",
                  shell.view_network() ? frame_network(*shell.view_network()) : "All",
                  int(shell.inbox_query().size()), shell.inbox_query().data());
    frame.put(5, line);
    if (auto network = shell.sender_scope_network()) {
        std::snprintf(
            line, sizeof(line), "Sender scope: %s | %s", frame_network(*network),
            dualmesh::ingress_label(shell.sender_scope_origin(), shell.sender_scope_peer()));
        frame.put(6, line);
        frame.wrap(7, 2, shell.sender_scope_peer());
    } else
        frame.put(6, shell.view_network() ? "Only selected network in current query"
                                          : "All networks in current query");
    frame.put(9, "Keep all (safe)", controls.overlay_focus() == 0);
    frame.put(10, "Remove reviewed read matches", controls.overlay_focus() == 1);
    frame.put(11, "No network receipt or automatic archive erase");
    frame.put(12, "Back cancels | Select applies reviewed choice");
    return true;
}

inline bool render_history_capture_review(FrameInputs& in) noexcept {
    auto& frame = in.frame;
    auto& shell = in.shell;
    const auto& controls = in.controls;
    auto& line = in.line;
    frame.put(2, "Copy selected inbox message to RAM history?");
    dualmesh::IncomingMessage msg{};
    const bool current = controls.history_capture_current() && shell.read(msg);
    if (current) {
        std::snprintf(line, sizeof(line), "%s | %s", frame_network(msg.network),
                      dualmesh::ingress_label(msg.origin, msg.sender.view()));
        frame.put(3, line);
        frame.wrap(4, 2, msg.sender.view());
        frame.wrap(6, 3, msg.text.view());
    } else
        frame.put(3, "Selection or history changed; cancel");
    frame.put(9, "Keep inbox only (safe)", controls.overlay_focus() == 0);
    frame.put(10, current ? "Copy to RAM history (may duplicate)" : "Copy unavailable",
              controls.overlay_focus() == 1);
    frame.put(11, "Explicit SD save needed; unread unchanged");
    return true;
}

inline bool render_inbox_review(FrameInputs& in) noexcept {
    auto& frame = in.frame;
    auto& shell = in.shell;
    const auto& controls = in.controls;
    auto& line = in.line;
    const bool capture = controls.inbox_capture_offered();
    frame.put(
        2, capture ? "Inbox actions | RAM only | Body preview" : "Inbox actions | local RAM only");
    dualmesh::IncomingMessage msg{};
    const bool current = controls.inbox_review_current();
    const bool selected = current && shell.read(msg);
    if (selected) {
        std::snprintf(line, sizeof(line), "%s | %s", frame_network(msg.network),
                      dualmesh::ingress_label(msg.origin, msg.sender.view()));
        frame.put(3, line);
        frame.wrap(4, 2, msg.sender.view());
        frame.wrap(6, capture ? 2 : 3, capture ? msg.text.view().substr(0, 120) : msg.text.view());
    } else
        frame.put(3, current ? "No selected unread message; show all to exit filter"
                             : "Selection changed; cancel and reopen");
    const std::size_t first = capture ? 8 : 9;
    frame.put(first, "Keep (safe)", controls.overlay_focus() == 0);
    frame.put(first + 1,
              selected ? (controls.inbox_review_unread() ? "Mark read (local only)"
                                                         : "Mark unread (local only)")
                       : "Mark unavailable",
              controls.overlay_focus() == 1);
    frame.put(first + 2,
              selected ? "Remove from inbox | Archive copies unaffected" : "Remove unavailable",
              controls.overlay_focus() == 2);
    frame.put(first + 3,
              current ? (shell.inbox_unread_only() ? "Show all messages" : "Show unread only")
                      : "Filter unavailable",
              controls.overlay_focus() == 3);
    if (capture)
        frame.put(12,
                  current && shell.can_capture_contact() ? "Add local contact (label only)"
                                                         : "Add contact unavailable",
                  controls.overlay_focus() == 4);
    return true;
}

inline bool render_archive_seal_review(FrameInputs& in) noexcept {
    auto& frame = in.frame;
    const auto& controls = in.controls;
    auto& line = in.line;
    frame.put(2, "Seal history | plaintext diagnostic export");
    std::snprintf(line, sizeof(line), "Copy %zu history entries; no contacts or drafts",
                  controls.archive_review_count());
    frame.put(3, line);
    frame.put(4, controls.archive_review_current() ? "Offline only; no automatic clear or save"
                                                   : "Stale review; cancel and review again");
    frame.put(5, "Eight fixed slots; no eviction or overwrite");
    frame.put(6, "After dispatch, cancellation cannot undo writes");
    frame.put(8, "Cancel (safe)", controls.overlay_focus() == 0);
    frame.put(9, "Seal captured history", controls.overlay_focus() == 1);
    frame.put(10, "Wheel: choice | Select: apply/cancel | Back: cancel");
    return true;
}

inline bool render_network_review(FrameInputs& in) noexcept {
    auto& frame = in.frame;
    const auto& controls = in.controls;
    const auto& status = in.status;
    auto& line = in.line;
    const auto& review = *controls.network_review();
    frame.put(2, "Network transition review | One active network");
    std::snprintf(line, sizeof(line), "Target: %s",
                  review.target ? frame_network(*review.target) : "Offline / recover release");
    frame.put(3, line);
    frame.put(4, controls.network_review_current() ? "Queued items stay on original networks"
                                                   : "Stale review; cannot apply");
    frame.put(5, "Switch pauses previous network reception");
    frame.put(6, status.tx_held ? "TX HOLD remains; queue will not submit"
                                : "Target queue may submit on subsequent ticks");
    frame.put(7, "No automatic bridging or delivery promise");
    frame.put(8, "Cancel (safe)", controls.overlay_focus() == 0);
    frame.put(9, "Apply network action", controls.overlay_focus() == 1);
    frame.put(10, "Wheel: choice | Select: apply/cancel | Back: cancel");
    return true;
}

inline bool render_controls(FrameInputs& in) noexcept {
    auto& frame = in.frame;
    auto& shell = in.shell;
    const auto& controls = in.controls;
    const auto alert_failures = in.alert_failures;
    const auto tone_failures = in.tone_failures;
    const auto& energy = in.energy;
    auto& line = in.line;
    const char* const result = in.result;
    frame.put(2, "Control Center | Logical controls only");
    const char* items[] = {energy.mode == EnergyMode::saver ? "Energy Saver: ON (toggle)"
                                                            : "Energy Saver: OFF (toggle)",
                           controls.settings().value().mute ? "Explicit mute: ON (toggle)"
                                                            : "Explicit mute: OFF (toggle)",
                           "Review Meshtastic",
                           "Review MeshCore",
                           "Review Offline / Recover",
                           "Screen off (RX/timers continue)",
                           "Close (return to previous screen)"};
    for (std::size_t i = 0; i < 7; ++i) {
        std::snprintf(line, sizeof(line), "%c %s", controls.overlay_focus() == i ? '>' : ' ',
                      items[i]);
        frame.put(3 + i, line, controls.overlay_focus() == i);
    }
    if (shell.can_cycle_view_network()) {
        std::snprintf(line, sizeof(line), "%c View network: %s (cycle only)",
                      controls.overlay_focus() == 7 ? '>' : ' ',
                      shell.view_network() ? frame_network(*shell.view_network()) : "All");
        frame.put(10, line, controls.overlay_focus() == 7);
        frame.put(11, "View filter only; active radio unchanged");
    } else {
        frame.put(10, result);
        frame.put(11, "Saver and mute independent | Back: close");
    }
    if (alert_failures || tone_failures) frame.put(12, "Audio failures recorded; see Diagnostics");
    return true;
}
// Review overlays drawn over every screen; true when one was drawn.
inline bool render_overlay(FrameInputs& in) noexcept {
    switch (in.controls.overlay()) {
        case Overlay::settings_reload_review:
            return render_settings_reload_review(in);
        case Overlay::queue_resume_review:
            return render_queue_resume_review(in);
        case Overlay::contact_actions:
            return render_contact_actions(in);
        case Overlay::conversation_draft_review:
            return render_conversation_draft_review(in);
        case Overlay::draft_discard_review:
            return render_draft_discard_review(in);
        case Overlay::outbox_edit_review:
            return render_outbox_edit_review(in);
        case Overlay::inbox_cleanup_review:
            return render_inbox_cleanup_review(in);
        case Overlay::history_capture_review:
            return render_history_capture_review(in);
        case Overlay::inbox_review:
            return render_inbox_review(in);
        case Overlay::archive_seal_review:
            return render_archive_seal_review(in);
        case Overlay::network_review:
            return render_network_review(in);
        case Overlay::controls:
            return render_controls(in);
        case Overlay::none:
            break;
    }
    return false;
}

inline bool render_screen(FrameInputs& in) noexcept {
    switch (in.status.screen) {
        case Screen::home:
            return render_home(in);
        case Screen::countdown:
            return render_countdown(in);
        case Screen::networks:
            return render_networks(in);
        case Screen::compose:
        case Screen::review:
            return render_compose_review(in);
        case Screen::outbox:
            return render_outbox(in);
        case Screen::tx_results:
            return render_tx_results(in);
        case Screen::inbox:
            return render_inbox(in);
        case Screen::power:
            return render_power(in);
        case Screen::settings:
            return render_settings(in);
        case Screen::workspace:
            return render_workspace(in);
        case Screen::sd_initialize:
            return render_sd_initialize(in);
        case Screen::archive_shelf:
            return render_archive_shelf(in);
        case Screen::history:
            return render_history(in);
        case Screen::contacts:
            return render_contacts(in);
        case Screen::draft_replace:
            return render_draft_replace(in);
        case Screen::workspace_remove:
            return render_workspace_remove(in);
        case Screen::contact_edit:
            return render_contact_edit(in);
        case Screen::diagnostics:
            return render_diagnostics(in);
    }
    return false;
}
inline void render_frame(Frame& frame, Shell& shell, const Controller& controls,
                         std::optional<pager_monitor::Millis> now, std::uint32_t alert_failures = 0,
                         std::uint32_t tone_failures = 0, std::uint32_t suppressed_alerts = 0,
                         const ReceiveHealth* health = nullptr,
                         std::optional<AlertLifecycle> alerts = {}) noexcept {
    frame.clear();
    auto energy = controls.energy();
    frame.blank = !energy.screen;
    frame.brightness = controls.settings().value().brightness;
    if (frame.blank) return;
    const auto status = shell.status();
    const auto power = now ? shell.battery(*now) : pager_monitor::View{};
    char line[61]{};
    std::snprintf(line, sizeof(line), "meshable. | %s | %s%s",
                  energy.mode == EnergyMode::saver ? "ENERGY SAVER ON" : "Energy Saver OFF",
                  status.release_pending ? "RADIO BLOCKED"
                  : status.active        ? frame_network(*status.active)
                                         : "Offline",
                  status.tx_held ? " | TX HOLD" : "");
    frame.put(0, line);
    char battery[16]{};
    battery_badge(battery, power);
    std::snprintf(line, sizeof(line), "Battery %s | MT:%zu MC:%zu In:%zu%s", battery,
                  status.meshtastic_pending, status.meshcore_pending, status.inbox_pending,
                  controls.settings().value().mute ? " | MUTE"
                  : energy.message_sound           ? ""
                                                   : " | VOL 0");
    if (status.inbox_rejected) {
        std::snprintf(line, sizeof(line), "Bat %s MT:%zu MC:%zu In:%zu Miss:%lu%s", battery,
                      status.meshtastic_pending, status.meshcore_pending, status.inbox_pending,
                      static_cast<unsigned long>(status.inbox_rejected),
                      controls.settings().value().mute ? " MUTE"
                      : energy.message_sound           ? ""
                                                       : " VOL 0");
    }
    frame.put(1, line);
    const auto network_result = controls.network_action_result();
    const char* result =
        network_result == NetworkActionResult::applied     ? "Network action applied (not RF proof)"
        : network_result == NetworkActionResult::cancelled ? "Network review cancelled"
        : network_result == NetworkActionResult::stale     ? "Network changed; review again"
        : network_result == NetworkActionResult::blocked ? "Network action blocked; inspect status"
                                                         : "";
    FrameInputs in{
        frame,  shell,  controls, now,    alert_failures, tone_failures, suppressed_alerts,
        health, alerts, energy,   status, power,          line,          network_result,
        result};
    if (render_overlay(in) || render_screen(in)) return;

    if (status.screen == Screen::archive_shelf ||
        (status.screen == Screen::home && shell.draft_paused()))
        return;
    if (status.screen == Screen::workspace && controls.archive_available()) {
        if (controls.focus_index() == 7)
            frame.put(12, "Select: browse | Confirm: review history export");
        if (controls.focus_index() == 2)
            frame.put(12, controls.workspace_changes_pending()
                              ? "Dismiss: review draft removal | RAM changes unsaved"
                              : "Dismiss: review removal of saved draft");
        return;
    }
    if (status.screen == Screen::workspace && controls.focus_index() == 2 &&
        !controls.workspace_changes_pending())
        frame.put(11, "Dismiss: review removal of saved draft");
    else if (status.screen != Screen::home && status.screen != Screen::history &&
             status.screen != Screen::contacts && status.screen != Screen::settings &&
             status.screen != Screen::workspace && status.screen != Screen::inbox &&
             status.screen != Screen::compose && status.screen != Screen::review)
        frame.put(11, "Saver shortcut: toggle | Screen off: shortcut");
    if (status.screen == Screen::outbox) {
        if (shell.outbox_cancel_armed())
            frame.put(11, "Cannot retract submitted or uncertain messages");
        else {
            const auto d = shell.outbox_deferrals();
            if (d && *d) {
                std::snprintf(line, sizeof(line), "Busy deferrals: %lu | R: results | P: %s",
                              static_cast<unsigned long>(*d), status.tx_held ? "resume" : "hold");
                frame.put(11, line);
            } else
                frame.put(11, status.tx_held ? status.active
                                                   ? "P: review resume | R: results"
                                                   : "Activate network to resume | R: results"
                                             : "P: hold TX | R: results");
        }
        // Historical, global attempt: never imply it describes the selected queue item.
        if (status.last_tx_attempt) {
            const auto& tx = *status.last_tx_attempt;
            std::snprintf(line, sizeof(line), "Last attempt #%lu: %s",
                          static_cast<unsigned long>(tx.id), frame_delivery(tx.delivery));
            frame.put(12, line);
        } else
            frame.put(12, "Last attempt: none this session");
    } else if (status.screen == Screen::inbox && shell.review_inbox_cleanup())
        frame.put(12, "Discard: review cleanup of read matches");
    else if (status.screen == Screen::workspace && controls.focus_index() == 2 &&
             controls.workspace_changes_pending())
        frame.put(12, "Dismiss: review removal of saved draft");
    else if (!frame.lines[12][0])
        frame.put(12, "Messaging + message alerts independent of display");
    return;
}
// Host convenience wrapper; embedded service paths render into existing storage.
inline Frame make_frame(Shell& shell, const Controller& controls, pager_monitor::Millis now,
                        std::uint32_t alert_failures = 0, std::uint32_t tone_failures = 0,
                        std::uint32_t suppressed_alerts = 0, const ReceiveHealth* health = nullptr,
                        std::optional<AlertLifecycle> alerts = {}) noexcept {
    Frame frame{};
    render_frame(frame, shell, controls, now, alert_failures, tone_failures, suppressed_alerts,
                 health, alerts);
    return frame;
}
}  // namespace meshable::pager_app
