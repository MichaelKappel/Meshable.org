#pragma once
// Cooperative battery and charger telemetry for the UI.
//
// One I2C transfer per poll step, a 1 s cadence and 5 s freshness. The
// monitor only observes: it never writes the charger or gauge, and its
// results are not charge permission or electrical protection (those belong
// to charge_policy.hpp and the hardware). A failed or partial sample is
// reported as unknown; it is not a reason to stop the device.
#include "battery_level.hpp"
#include "bq25896.hpp"
#include "fuel_gauge.hpp"

#include <cstdint>
#include <optional>

namespace meshable::pager_monitor {

using Millis = std::uint64_t;
inline constexpr Millis poll_interval_ms = 1000;
inline constexpr Millis freshness_ms = 5000;
// Maximum observed start-to-step interval; not a physical I/O deadline.
inline constexpr Millis capture_window_ms = 1000;
// I2C transfers in one complete charger + gauge sample (one per poll step).
inline constexpr unsigned capture_steps =
    static_cast<unsigned>(pager_power::Telemetry::steps + pager_gauge::Capture::steps);

enum class State { unpolled, sampling, fresh, failed, stale, clock_error };
enum class Flow { into_battery, out_of_battery, zero };
enum class Poll { sampled, sampling, timed_out, not_due, clock_error, unavailable };

struct View {
    State gauge_state{State::unpolled}, charger_state{State::unpolled};
    std::optional<pager_gauge::Snapshot> battery;
    std::optional<pager_power::ChargerStatus> charger;
    // Display only: the previous completed values while a refresh is running,
    // so the status row does not flicker once per second.
    std::optional<pager_battery::Level> refreshing_level;
    std::optional<pager_power::ChargerStatus> refreshing_charger;
    std::optional<pager_gauge::Error> gauge_error;
    std::optional<pager_power::TelemetryError> charger_error;
    bool transport_unavailable{};

    // Gauge current direction only; USB presence comes from the charger.
    std::optional<Flow> flow() const noexcept {
        if (!battery) return {};
        return battery->milliamps > 0   ? Flow::into_battery
               : battery->milliamps < 0 ? Flow::out_of_battery
                                        : Flow::zero;
    }
    std::optional<pager_battery::Level> level() const noexcept {
        if (battery) return pager_battery::level(*battery);
        return refreshing_level;
    }
    std::optional<pager_power::ChargerStatus> charger_display() const noexcept {
        return charger ? charger : refreshing_charger;
    }
};

class Monitor {
public:
    Monitor(pager_power::RegisterIo& charger, pager_gauge::WordReader& gauge) noexcept
        : charger_(charger), gauge_(gauge) {}
    Monitor(const Monitor&) = delete;
    Monitor& operator=(const Monitor&) = delete;

    bool observe_time(Millis now) noexcept { return accept_time(now); }

    // Synthetic callers may supply a single virtual instant; real callers must
    // use poll_checked with a fresh completion observation after each read.
    Poll poll(Millis now) noexcept {
        return poll_checked(now, [now]() noexcept -> std::optional<Millis> { return now; });
    }

    template <class Sample>
    Poll poll_checked(Millis now, Sample&& completion) noexcept {
        if (!accept_time(now)) return Poll::clock_error;
        if (!transport_current()) return Poll::unavailable;
        transport_unavailable_ = false;
        if (!capturing_) {
            if (last_ && now - *last_ < poll_interval_ms) return Poll::not_due;
            last_ = now;
            capturing_ = true;
            charger_capture_.reset();
            gauge_capture_.reset();
        }
        if (now - *last_ >= capture_window_ms) return timeout();
        bool complete = false;
        if (!charger_capture_.result())
            (void)charger_capture_.step(charger_);
        else
            complete = gauge_capture_.step(gauge_);
        // Stage data until the caller-supplied completion observation.
        // A blocking SDK call is not cancelled; a late result is discarded.
        const auto finished = completion();
        if (!finished || !accept_time(*finished)) {
            invalidate_clock();
            return Poll::clock_error;
        }
        if (!transport_current()) return Poll::unavailable;
        if (*finished - *last_ >= capture_window_ms) return timeout();
        if (!complete) return Poll::sampling;
        charger_result_ = *charger_capture_.result();
        gauge_result_ = *gauge_capture_.result();
        if (gauge_result_.sample) previous_level_ = pager_battery::level(*gauge_result_.sample);
        completed_start_ = last_;
        capturing_ = false;
        return Poll::sampled;
    }

    // No fabricated timestamp or stale battery value after a lost clock.
    void invalidate_clock() noexcept {
        clock_fault_ = true;
        capturing_ = false;
    }

    View view(Millis now) noexcept {
        View v;
        if (!accept_time(now)) {
            v.gauge_state = v.charger_state = State::clock_error;
            return v;
        }
        if (!transport_current() || transport_unavailable_) {
            v.transport_unavailable = true;
            v.gauge_state = v.charger_state = State::failed;
            v.gauge_error = pager_gauge::Error::io;
            v.charger_error = pager_power::TelemetryError::io;
            return v;
        }
        if (!last_) return v;
        if (now - *last_ >= freshness_ms) {
            v.gauge_state = v.charger_state = State::stale;
            return v;
        }
        if (capturing_) {
            v.gauge_state = v.charger_state =
                now - *last_ >= capture_window_ms ? State::stale : State::sampling;
            if (v.gauge_state == State::sampling && completed_start_ &&
                now - *completed_start_ < freshness_ms) {
                if (gauge_result_.sample) v.refreshing_level = previous_level_;
                v.refreshing_charger = charger_result_.status;
            }
            return v;
        }
        v.gauge_state = gauge_result_.sample ? State::fresh : State::failed;
        v.battery = gauge_result_.sample;
        if (!v.battery) v.gauge_error = gauge_result_.error;
        v.charger_state = charger_result_.status ? State::fresh : State::failed;
        v.charger = charger_result_.status;
        if (!v.charger) v.charger_error = charger_result_.error;
        return v;
    }

private:
    bool transport_current() noexcept {
        if (charger_.observation_current() && gauge_.observation_current()) return true;
        // Drop all partial/cached results; a future fresh capture is required.
        transport_unavailable_ = true;
        capturing_ = false;
        last_.reset();
        charger_result_ = {pager_power::TelemetryError::io, {}};
        gauge_result_ = {pager_gauge::Error::io, {}};
        previous_level_.reset();
        return false;
    }
    Poll timeout() noexcept {
        capturing_ = false;
        charger_result_ = {pager_power::TelemetryError::sample_timeout, {}};
        gauge_result_ = {pager_gauge::Error::sample_timeout, {}};
        return Poll::timed_out;
    }
    bool accept_time(Millis now) noexcept {
        if (last_call_ && now < *last_call_) clock_fault_ = true;
        if (clock_fault_) return false;  // recreate after clock reset
        last_call_ = now;
        return true;
    }

    pager_power::RegisterIo& charger_;
    pager_gauge::WordReader& gauge_;
    std::optional<Millis> last_, last_call_, completed_start_;
    pager_power::TelemetryReading charger_result_{pager_power::TelemetryError::io, {}};
    pager_gauge::Reading gauge_result_{pager_gauge::Error::not_ready, {}};
    std::optional<pager_battery::Level> previous_level_;
    pager_power::Telemetry charger_capture_;
    pager_gauge::Capture gauge_capture_;
    bool capturing_{}, clock_fault_{}, transport_unavailable_{};
};

}  // namespace meshable::pager_monitor
