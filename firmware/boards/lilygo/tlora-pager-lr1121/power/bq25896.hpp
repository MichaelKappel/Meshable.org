#pragma once
// TI BQ25896 charger: register map, status decoding and a cooperative
// read-only telemetry capture. Reference: TI SLUSC76C, section 9.5.
//
// This header never writes the charger. Configuration belongs to
// charge_policy.hpp; telemetry must stay usable even if policy fails.
#include "charger_probe.hpp"

#include <array>
#include <cstdint>
#include <optional>

namespace meshable::pager_power {

inline constexpr std::uint8_t status_register = 0x0b;  // REG0B, read-only
inline constexpr std::uint8_t fault_register = 0x0c;   // REG0C, read clears latched bits

// REG0B[7:5] VBUS_STAT.
enum class Input : std::uint8_t { none, usb_host, adapter, otg, other };
// REG0B[4:3] CHRG_STAT.
enum class Phase : std::uint8_t { not_charging, precharge, fast_charge, done };
// REG0C[5:4] CHRG_FAULT.
enum class ChargeFault : std::uint8_t { none, input, thermal_shutdown, safety_timer };
// REG0C[2:0] NTC_FAULT in buck (charging) mode.
enum class Thermistor : std::uint8_t { normal, warm, cool, cold, hot, other };

struct ChargerStatus {
    Input input{Input::none};
    Phase phase{Phase::not_charging};
    bool power_good{};
    bool watchdog_fault{};
    bool boost_fault{};
    bool battery_overvoltage{};
    ChargeFault charge_fault{ChargeFault::none};
    Thermistor thermistor{Thermistor::normal};

    // USB or adapter power is present (not our own OTG boost output).
    constexpr bool external_power() const noexcept {
        return input != Input::none && input != Input::otg;
    }
    constexpr bool charging() const noexcept {
        return phase == Phase::precharge || phase == Phase::fast_charge;
    }
    constexpr bool charge_complete() const noexcept { return phase == Phase::done; }
    constexpr bool faulted() const noexcept {
        return boost_fault || battery_overvoltage || charge_fault != ChargeFault::none ||
               thermistor == Thermistor::cold || thermistor == Thermistor::hot ||
               thermistor == Thermistor::other;
    }
};

constexpr Input decode_input(std::uint8_t status) noexcept {
    switch ((status >> 5U) & 0x07U) {
        case 0:
            return Input::none;
        case 1:
            return Input::usb_host;
        case 2:
            return Input::adapter;
        case 7:
            return Input::otg;
        default:
            return Input::other;
    }
}

constexpr Thermistor decode_thermistor(std::uint8_t fault) noexcept {
    switch (fault & 0x07U) {
        case 0:
            return Thermistor::normal;
        case 2:
            return Thermistor::warm;
        case 3:
            return Thermistor::cool;
        case 5:
            return Thermistor::cold;
        case 6:
            return Thermistor::hot;
        default:
            return Thermistor::other;
    }
}

constexpr ChargerStatus decode_status(std::uint8_t status, std::uint8_t fault) noexcept {
    ChargerStatus s{};
    s.input = decode_input(status);
    s.phase = static_cast<Phase>((status >> 3U) & 0x03U);
    s.power_good = (status & 0x04U) != 0;
    s.watchdog_fault = (fault & 0x80U) != 0;
    s.boost_fault = (fault & 0x40U) != 0;
    s.charge_fault = static_cast<ChargeFault>((fault >> 4U) & 0x03U);
    s.battery_overvoltage = (fault & 0x08U) != 0;
    s.thermistor = decode_thermistor(fault);
    return s;
}

enum class TelemetryError : std::uint8_t { none, io, unexpected_identity, sample_timeout };

struct TelemetryReading {
    TelemetryError error{TelemetryError::io};
    std::optional<ChargerStatus> status;
};

// One register read per step so a slow bus never blocks the UI loop for
// more than one transfer. The caller owns serialization and time limits.
class Telemetry final {
public:
    void reset() noexcept {
        used_ = 0;
        result_.reset();
    }
    bool step(RegisterIo& io) noexcept {
        if (result_) return true;
        if (!io.read(registers_[used_], values_[used_])) return finish({TelemetryError::io, {}});
        if (used_ == 0 && !expected_identity(values_[0]))
            return finish({TelemetryError::unexpected_identity, {}});
        if (++used_ != registers_.size()) return false;
        return finish({TelemetryError::none, decode_status(values_[1], values_[2])});
    }
    const std::optional<TelemetryReading>& result() const noexcept { return result_; }
    static constexpr std::size_t steps = 3;

private:
    bool finish(TelemetryReading reading) noexcept {
        result_ = reading;
        return true;
    }
    static constexpr std::array<std::uint8_t, steps> registers_{identity_register, status_register,
                                                                fault_register};
    std::array<std::uint8_t, steps> values_{};
    std::size_t used_{};
    std::optional<TelemetryReading> result_;
};

// Short, stable labels for the UI and diagnostics.
constexpr const char* label(Input input) noexcept {
    switch (input) {
        case Input::none:
            return "no input";
        case Input::usb_host:
            return "USB";
        case Input::adapter:
            return "USB adapter";
        case Input::otg:
            return "OTG output";
        case Input::other:
            return "external power";
    }
    return "external power";
}
constexpr const char* label(Phase phase) noexcept {
    switch (phase) {
        case Phase::not_charging:
            return "not charging";
        case Phase::precharge:
            return "pre-charging";
        case Phase::fast_charge:
            return "charging";
        case Phase::done:
            return "charged";
    }
    return "not charging";
}
constexpr const char* label(ChargeFault fault) noexcept {
    switch (fault) {
        case ChargeFault::none:
            return "none";
        case ChargeFault::input:
            return "input fault";
        case ChargeFault::thermal_shutdown:
            return "thermal shutdown";
        case ChargeFault::safety_timer:
            return "safety timer expired";
    }
    return "none";
}
constexpr const char* label(Thermistor t) noexcept {
    switch (t) {
        case Thermistor::normal:
            return "normal";
        case Thermistor::warm:
            return "warm";
        case Thermistor::cool:
            return "cool";
        case Thermistor::cold:
            return "too cold";
        case Thermistor::hot:
            return "too hot";
        case Thermistor::other:
            return "unknown";
    }
    return "unknown";
}

}  // namespace meshable::pager_power
