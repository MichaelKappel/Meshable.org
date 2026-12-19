#pragma once
// BQ27220 capacity provisioning for the Pager's 1500 mAh cell.
//
// The gauge is RAM-backed and boots with a 3000 mAh ROM default, so its
// state of charge drifts far from the real battery (observed on the Pager as
// coarse drops and false jumps to 100 %). This sets Design Capacity and Full
// Charge Capacity exactly as the vendor does (LilyGoLib
// configureGaugeCapacityIfNeeded / SensorLib GaugeBQ27220::setNewCapacity),
// following TI SLUUBD4A "Data Memory Access":
//   unseal -> full access -> ENTER_CFG_UPDATE -> write blocks with checksum
//   -> EXIT_CFG_UPDATE_REINIT -> re-seal if it was sealed -> read back.
// A gauge that already reports the target capacity is never written.
// Every path that entered configuration mode also attempts to leave it.
#include "fuel_gauge.hpp"

#include <cstddef>
#include <cstdint>

namespace meshable::pager_gauge {

// Control() subcommands and default keys (SLUUBD4A 2.x / 4.x).
inline constexpr std::uint16_t unseal_key_1 = 0x0414, unseal_key_2 = 0x3672;
inline constexpr std::uint16_t full_access_key = 0xffff;
inline constexpr std::uint16_t enter_cfg_update = 0x0090;
inline constexpr std::uint16_t exit_cfg_update_reinit = 0x0091;
inline constexpr std::uint16_t seal = 0x0030;
// Data memory addresses (Gas Gauging: Design).
inline constexpr std::uint16_t dm_full_charge_capacity = 0x929d;
inline constexpr std::uint16_t dm_design_capacity = 0x929f;
// MAC registers.
inline constexpr std::uint8_t mac_address = 0x3e, mac_data = 0x40, mac_sum = 0x60, mac_len = 0x61;
inline constexpr std::uint16_t cfg_update_bit = 0x0400;  // OperationStatus() bit 10

enum class Security : std::uint8_t { reserved = 0, full_access = 1, unsealed = 2, sealed = 3 };
constexpr Security security(std::uint16_t operation) noexcept {
    return static_cast<Security>((operation >> 1U) & 0x03U);
}

// Data memory block checksum: complement of the 8-bit sum of address and data.
constexpr std::uint8_t dm_checksum(std::uint16_t address, std::uint16_t value) noexcept {
    const unsigned sum = (address & 0xffU) + (address >> 8U) + (value >> 8U) + (value & 0xffU);
    return static_cast<std::uint8_t>(0xffU - (sum & 0xffU));
}

class GaugeBus {
public:
    virtual ~GaugeBus() = default;
    // Standard command: two bytes, little endian.
    virtual bool read_word(std::uint8_t command, std::uint16_t& out) noexcept = 0;
    // Write `count` bytes starting at register `reg` in one transaction.
    virtual bool write(std::uint8_t reg, const std::uint8_t* data, std::size_t count) noexcept = 0;
    virtual void delay_ms(unsigned ms) noexcept = 0;
};

enum class CapacityResult : std::uint8_t {
    already_configured,
    configured,
    transport_fault,
    access_denied,
    enter_timeout,
    exit_timeout,
    verify_failed,
};

constexpr bool capacity_ok(CapacityResult r) noexcept {
    return r == CapacityResult::already_configured || r == CapacityResult::configured;
}

constexpr const char* label(CapacityResult r) noexcept {
    switch (r) {
        case CapacityResult::already_configured:
            return "already set";
        case CapacityResult::configured:
            return "set this boot";
        case CapacityResult::transport_fault:
            return "gauge not responding";
        case CapacityResult::access_denied:
            return "gauge locked";
        case CapacityResult::enter_timeout:
            return "config mode refused";
        case CapacityResult::exit_timeout:
            return "config mode stuck";
        case CapacityResult::verify_failed:
            return "readback mismatch";
    }
    return "unknown";
}

struct CapacityPlan {
    std::uint16_t design_mah{pager_capacity_mah};
    std::uint16_t full_charge_mah{pager_capacity_mah};
    unsigned poll_ms{100};
    unsigned enter_polls{15};  // 1.5 s, as the vendor driver
    unsigned exit_polls{30};   // 3.0 s, as the vendor driver
};

class CapacityProvisioner final {
public:
    explicit CapacityProvisioner(GaugeBus& bus, CapacityPlan plan = {}) noexcept
        : bus_(bus), plan_(plan) {}

    CapacityResult run() noexcept {
        std::uint16_t design{};
        if (!bus_.read_word(design_capacity, design)) return CapacityResult::transport_fault;
        if (design == plan_.design_mah) return CapacityResult::already_configured;

        std::uint16_t operation{};
        if (!bus_.read_word(operation_status, operation)) return CapacityResult::transport_fault;
        // An interrupted earlier session leaves the gauge frozen; finish it first.
        if (operation & cfg_update_bit) {
            if (leave(false, CapacityResult::configured) != CapacityResult::configured)
                return CapacityResult::exit_timeout;
            if (!bus_.read_word(operation_status, operation))
                return CapacityResult::transport_fault;
        }
        const bool was_sealed = security(operation) == Security::sealed;

        if (was_sealed && (!control(unseal_key_1) || !control(unseal_key_2)))
            return CapacityResult::transport_fault;
        if (security(operation) != Security::full_access &&
            (!control(full_access_key) || !control(full_access_key)))
            return reseal(was_sealed, CapacityResult::transport_fault);
        if (!bus_.read_word(operation_status, operation))
            return reseal(was_sealed, CapacityResult::transport_fault);
        if (security(operation) != Security::full_access)
            return reseal(was_sealed, CapacityResult::access_denied);

        if (!control(enter_cfg_update)) return leave(was_sealed, CapacityResult::transport_fault);
        if (!wait_cfg_update(true, plan_.enter_polls))
            return leave(was_sealed, CapacityResult::enter_timeout);

        const bool written = write_dm(dm_design_capacity, plan_.design_mah) &&
                             write_dm(dm_full_charge_capacity, plan_.full_charge_mah);
        const auto exit = leave(
            was_sealed, written ? CapacityResult::configured : CapacityResult::transport_fault);
        if (exit != CapacityResult::configured) return exit;

        if (!bus_.read_word(design_capacity, design)) return CapacityResult::transport_fault;
        return design == plan_.design_mah ? CapacityResult::configured
                                          : CapacityResult::verify_failed;
    }

private:
    bool control(std::uint16_t subcommand) noexcept {
        const std::uint8_t bytes[]{static_cast<std::uint8_t>(subcommand & 0xffU),
                                   static_cast<std::uint8_t>(subcommand >> 8U)};
        const bool ok = bus_.write(0x00, bytes, 2);
        bus_.delay_ms(10);
        return ok;
    }
    bool write_byte(std::uint8_t reg, std::uint8_t value) noexcept {
        const bool ok = bus_.write(reg, &value, 1);
        bus_.delay_ms(10);
        return ok;
    }
    // Vendor-proven sequence: address low/high, big-endian value, checksum, length.
    bool write_dm(std::uint16_t address, std::uint16_t value) noexcept {
        const std::uint8_t data[]{static_cast<std::uint8_t>(value >> 8U),
                                  static_cast<std::uint8_t>(value & 0xffU)};
        if (!write_byte(mac_address, static_cast<std::uint8_t>(address & 0xffU))) return false;
        if (!write_byte(static_cast<std::uint8_t>(mac_address + 1),
                        static_cast<std::uint8_t>(address >> 8U)))
            return false;
        if (!bus_.write(mac_data, data, sizeof data)) return false;
        if (!write_byte(mac_sum, dm_checksum(address, value))) return false;
        return write_byte(mac_len, 6);
    }
    bool wait_cfg_update(bool wanted, unsigned polls) noexcept {
        for (unsigned i = 0; i < polls; ++i) {
            std::uint16_t operation{};
            if (bus_.read_word(operation_status, operation) &&
                ((operation & cfg_update_bit) != 0) == wanted)
                return true;
            bus_.delay_ms(plan_.poll_ms);
        }
        return false;
    }
    // Leave configuration mode (best effort even after a failed write), then reseal.
    CapacityResult leave(bool was_sealed, CapacityResult outcome) noexcept {
        const bool sent = control(exit_cfg_update_reinit);
        const bool left = wait_cfg_update(false, plan_.exit_polls);
        if (!sent || !left) outcome = CapacityResult::exit_timeout;
        return reseal(was_sealed, outcome);
    }
    CapacityResult reseal(bool was_sealed, CapacityResult outcome) noexcept {
        if (was_sealed && !control(seal) && capacity_ok(outcome))
            return CapacityResult::transport_fault;
        return outcome;
    }

    GaugeBus& bus_;
    CapacityPlan plan_;
};

}  // namespace meshable::pager_gauge
