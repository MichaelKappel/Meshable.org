#pragma once
#include <Wire.h>
#include "../power/power_monitor.hpp"
#include <array>
#include <cstdint>

namespace meshable::pager_bus {
// Candidate transport for exact board; not started by the compile-only sketch.
// Single caller, exclusive bus owner; no implicit bus begin or pin changes.
inline constexpr std::uint8_t charger_address = 0x6b, gauge_address = 0x55;
inline constexpr int documented_sda = 3, documented_scl = 2;
inline constexpr unsigned candidate_hz = 100000, candidate_timeout_ms = 20;
class PowerBus final : public pager_power::RegisterIo, public pager_gauge::WordReader {
public:
    explicit PowerBus(TwoWire& wire) noexcept : wire_(wire) {}
    PowerBus(const PowerBus&) = delete;
    PowerBus& operator=(const PowerBus&) = delete;
    // No real bus start here. The future reviewed board owner must initialize
    // Wire, set timeout, and guarantee exclusivity before attaching this port.
    // The diagnostic never attaches it. Attach is not physical safety approval.
    void attach() noexcept { attached_ = true; }
    void detach() noexcept { attached_ = false; }
    bool attached() const noexcept { return attached_; }
    bool read(std::uint8_t reg, std::uint8_t& value) noexcept override {
        if (reg != pager_power::identity_register && reg != pager_power::control_register &&
            reg != pager_power::current_register)
            return false;
        std::array<std::uint8_t, 2> bytes{};
        if (!read_bytes(charger_address, reg, 1, bytes)) return false;
        value = bytes[0];
        return true;
    }
    // Explicitly deny all data writes. Only address-pointer transactions below.
    bool write(std::uint8_t, std::uint8_t) noexcept override { return false; }
    bool read(std::uint8_t cmd, std::uint8_t& low, std::uint8_t& high) noexcept override {
        using namespace pager_gauge;
        switch (cmd) {
            case battery_status:
            case operation_status:
            case voltage:
            case current:
            case temperature:
            case remaining:
            case full:
            case time_empty:
            case time_full:
            case soc:
                break;
            default:
                return false;
        }
        std::array<std::uint8_t, 2> bytes{};
        if (!read_bytes(gauge_address, cmd, 2, bytes)) return false;
        low = bytes[0];
        high = bytes[1];
        return true;
    }

private:
    bool read_bytes(std::uint8_t address, std::uint8_t reg, std::size_t count,
                    std::array<std::uint8_t, 2>& bytes) noexcept {
        if (!attached_ || fault_ || count == 0 || count > bytes.size()) return false;
        wire_.beginTransmission(address);
        // On an unexpected buffer failure do not transmit a partial command.
        // Latch fault; owner must reset/recreate bus and port before reuse.
        if (wire_.write(reg) != 1 || wire_.endTransmission(false) != 0) {
            fault_ = true;
            return false;
        }
        if (wire_.requestFrom(address, count, true) != count ||
            wire_.available() != static_cast<int>(count)) {
            fault_ = true;
            return false;
        }
        for (std::size_t i = 0; i < count; ++i) {
            const int byte = wire_.read();
            if (byte < 0 || byte > 255) {
                fault_ = true;
                return false;
            }
            bytes[i] = static_cast<std::uint8_t>(byte);
        }
        return true;
    }
    TwoWire& wire_;
    bool attached_{}, fault_{};
};
}  // namespace meshable::pager_bus
