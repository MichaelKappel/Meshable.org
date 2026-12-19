#pragma once
// Meshable charge policy for the stock LILYGO T-LoRa Pager (BQ25896, CE tied
// low, 1500 mAh single-cell Li-Po with NTC).
//
// Why this exists: on power-on the BQ25896 charges at its 2048 mA default and
// its 40 s I2C watchdog later restores that default. Both exceed the 0.5C
// (750 mA) limit of the Pager cell. Meshable therefore programs a bounded
// policy, verifies it by readback and re-applies it if a charger reset is
// observed. Charging stays ENABLED: the board is designed to charge from USB
// and the vendor (LilyGoLib) and Meshtastic firmware both charge it.
//
// Values (TI SLUSC76C 9.5; LilyGoLib LilyGo_LoRa_Pager.cpp initPMU()):
//   REG07 watchdog off, termination on, 12 h safety timer kept (written first)
//   REG04 ICHG 640 mA (vendor recommends 704 mA; one step lower)
//   REG06 VREG 4208 mV, the TI default for a standard 4.2 V Li-Po. The vendor
//         uses 4288 mV; Meshable keeps 4.208 V until the cell datasheet
//         confirms a high-voltage chemistry.
//   REG03 CHG_CONFIG=1, OTG boost off, battery load off (written last)
// The JEITA thermistor window and thermal regulation remain hardware-owned.
#include "charger_probe.hpp"

#include <cstdint>

namespace meshable::pager_power {

inline constexpr std::uint8_t vreg_register = 0x06;
inline constexpr std::uint8_t timer_register = 0x07;

inline constexpr std::uint8_t charge_enable_bit = 0x10;             // REG03 CHG_CONFIG
inline constexpr std::uint8_t control_preserve_mask = 0x0f;         // SYS_MIN, MIN_VBAT_SEL
inline constexpr std::uint8_t watchdog_mask = 0x30;                 // REG07 WATCHDOG[5:4]
inline constexpr std::uint8_t termination_and_safety_timer = 0x88;  // EN_TERM | EN_TIMER

inline constexpr unsigned vreg_base_mv = 3840;
inline constexpr unsigned vreg_step_mv = 16;
inline constexpr unsigned charge_voltage_mv = 4208;
inline constexpr std::uint8_t vreg_code = (charge_voltage_mv - vreg_base_mv) / vreg_step_mv;
inline constexpr std::uint8_t vreg_preserve_mask = 0x03;  // BATLOWV, VRECHG
static_assert((charge_voltage_mv - vreg_base_mv) % vreg_step_mv == 0);
static_assert(vreg_code == 23, "4208 mV is the BQ25896 power-on default");
static_assert(charge_voltage_mv <= 4208, "never exceed a standard 4.2 V Li-Po cell");

constexpr std::uint8_t policy_control(std::uint8_t observed) noexcept {
    return static_cast<std::uint8_t>((observed & control_preserve_mask) | charge_enable_bit);
}
constexpr std::uint8_t policy_timer(std::uint8_t observed) noexcept {
    return static_cast<std::uint8_t>((observed & ~watchdog_mask) | termination_and_safety_timer);
}
constexpr std::uint8_t policy_vreg(std::uint8_t observed) noexcept {
    return static_cast<std::uint8_t>((vreg_code << 2U) | (observed & vreg_preserve_mask));
}
// Defense in depth for transports: the only charger writes Meshable may issue.
constexpr bool permitted_policy_write(std::uint8_t reg, std::uint8_t value) noexcept {
    switch (reg) {
        case control_register:
            return (value & 0xe0U) == 0;  // never OTG, battery load or WD_RST
        case current_register:
            return value == candidate_code;
        case vreg_register:
            return (value >> 2U) == vreg_code;
        case timer_register:
            return (value & watchdog_mask) == 0 &&
                   (value & termination_and_safety_timer) == termination_and_safety_timer;
        default:
            return false;
    }
}

enum class PolicyResult : std::uint8_t {
    applied,
    transport_fault,
    wrong_chip,
    control_mismatch,
    limit_mismatch,
    voltage_mismatch,
    timer_mismatch,
};

constexpr bool is_mismatch(PolicyResult r) noexcept {
    return r == PolicyResult::control_mismatch || r == PolicyResult::limit_mismatch ||
           r == PolicyResult::voltage_mismatch || r == PolicyResult::timer_mismatch;
}

constexpr const char* label(PolicyResult r) noexcept {
    switch (r) {
        case PolicyResult::applied:
            return "applied";
        case PolicyResult::transport_fault:
            return "charger not responding";
        case PolicyResult::wrong_chip:
            return "unexpected charger identity";
        case PolicyResult::control_mismatch:
            return "charge control changed";
        case PolicyResult::limit_mismatch:
            return "charge current changed";
        case PolicyResult::voltage_mismatch:
            return "charge voltage changed";
        case PolicyResult::timer_mismatch:
            return "watchdog or safety timer changed";
    }
    return "unknown";
}

class ChargePolicy final {
public:
    // Program and read back the whole policy. Safe to call again after a
    // charger reset: every write is idempotent and verified.
    PolicyResult apply(RegisterIo& io) noexcept {
        applied_ = false;
        std::uint8_t value{};
        if (!read(io, identity_register, value)) return PolicyResult::transport_fault;
        if (!expected_identity(value)) return PolicyResult::wrong_chip;

        // 1. Stop the watchdog first so nothing below can revert mid-sequence.
        if (!read(io, timer_register, value)) return PolicyResult::transport_fault;
        timer_ = policy_timer(value);
        if (!write_verify(io, timer_register, timer_)) return last_;
        // 2. Bound current and voltage before charging is (re)enabled.
        if (!write_verify(io, current_register, candidate_code)) return last_;
        if (!read(io, vreg_register, value)) return PolicyResult::transport_fault;
        vreg_ = policy_vreg(value);
        if (!write_verify(io, vreg_register, vreg_)) return last_;
        // 3. Enable charging; never OTG boost or battery load.
        if (!read(io, control_register, value)) return PolicyResult::transport_fault;
        control_ = policy_control(value);
        if (!write_verify(io, control_register, control_)) return last_;

        const auto result = verify(io);
        applied_ = result == PolicyResult::applied;
        return result;
    }

    // Read-only comparison with the last applied values.
    PolicyResult verify(RegisterIo& io) noexcept {
        std::uint8_t value{};
        if (!read(io, identity_register, value)) return PolicyResult::transport_fault;
        if (!expected_identity(value)) return PolicyResult::wrong_chip;
        if (!read(io, control_register, value)) return PolicyResult::transport_fault;
        if (value != control_) return PolicyResult::control_mismatch;
        if (!read(io, current_register, value)) return PolicyResult::transport_fault;
        if (value != candidate_code) return PolicyResult::limit_mismatch;
        if (!read(io, vreg_register, value)) return PolicyResult::transport_fault;
        if (value != vreg_) return PolicyResult::voltage_mismatch;
        if (!read(io, timer_register, value)) return PolicyResult::transport_fault;
        if (value != timer_) return PolicyResult::timer_mismatch;
        return PolicyResult::applied;
    }

    bool applied() const noexcept { return applied_; }
    std::uint8_t control() const noexcept { return control_; }
    std::uint8_t timer() const noexcept { return timer_; }
    std::uint8_t vreg() const noexcept { return vreg_; }

private:
    static bool read(RegisterIo& io, std::uint8_t reg, std::uint8_t& value) noexcept {
        return io.observation_current() && io.read(reg, value) && io.observation_current();
    }
    bool write_verify(RegisterIo& io, std::uint8_t reg, std::uint8_t value) noexcept {
        std::uint8_t readback{};
        if (!io.observation_current() || !io.write(reg, value) || !read(io, reg, readback)) {
            last_ = PolicyResult::transport_fault;
            return false;
        }
        if (readback == value) return true;
        last_ = reg == control_register   ? PolicyResult::control_mismatch
                : reg == current_register ? PolicyResult::limit_mismatch
                : reg == vreg_register    ? PolicyResult::voltage_mismatch
                                          : PolicyResult::timer_mismatch;
        return false;
    }

    bool applied_{};
    std::uint8_t control_{}, timer_{}, vreg_{};
    PolicyResult last_{PolicyResult::transport_fault};
};

}  // namespace meshable::pager_power
