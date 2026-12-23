#pragma once
#include "driver/i2c_master.h"
#include <cstdint>
#include <optional>
namespace meshable::pager_bus {
// External serialized owner: a nonzero epoch certifies the exact synchronous
// handle, verified preparation and exclusive dispatcher access. All handles on
// this shared bus must report the same epoch. Capture every transient loss of
// preparation (including loss/restoration); report unknown after reset/overflow.
// No electrical owner or bus initialization is implemented here.
class PreparedI2cOwner {
public:
    virtual ~PreparedI2cOwner() = default;
    virtual std::optional<std::uint64_t> continuity_epoch(i2c_master_dev_handle_t) noexcept = 0;
    // Inhibit unsafe bus reuse; must not automatically reset/power cycle or
    // affect independently owned radio/audio service. Idempotent across clients.
    virtual void latch_recovery() noexcept = 0;
};
// Single-use logical custody for an exact one- or two-device observation graph.
// Owner and handles outlive the graph. No asynchronous SDK callbacks allowed.
class PreparedI2cSession final {
public:
    PreparedI2cSession() = default;
    PreparedI2cSession(const PreparedI2cSession&) = delete;
    PreparedI2cSession& operator=(const PreparedI2cSession&) = delete;
    bool bind(PreparedI2cOwner& owner, i2c_master_dev_handle_t first,
              i2c_master_dev_handle_t second = nullptr) noexcept {
        if (owner_ || !first || first == second) return false;
        const auto epoch = owner.continuity_epoch(first);
        if (!epoch || !*epoch || (second && owner.continuity_epoch(second) != epoch)) return false;
        owner_ = &owner;
        first_ = first;
        second_ = second;
        epoch_ = *epoch;
        return current();
    }
    bool current() noexcept {
        if (!owner_ || fault_ || retired_) return false;
        const auto first = owner_->continuity_epoch(first_);
        if (!first || *first != epoch_ || (second_ && owner_->continuity_epoch(second_) != first))
            return fail();
        return true;
    }
    bool read(i2c_master_dev_handle_t dev, std::uint8_t reg, std::uint8_t* out,
              std::size_t count) noexcept {
        if (!dev || (dev != first_ && dev != second_) || !out || !count || count > 2 || !current())
            return false;
        std::uint8_t staged[2]{};
        const auto result = i2c_master_transmit_receive(dev, &reg, 1, staged, count, 20);
        if (result != ESP_OK) return fail();
        if (!current()) return false;
        for (std::size_t i = 0; i < count; ++i)
            out[i] = staged[i];
        return true;
    }
    // Telemetry read: a failed transfer (NACK, timeout) returns false but does
    // NOT latch recovery. Loss of bus custody is still checked before and
    // after, exactly as for read(). Use only where a missed sample is harmless.
    bool read_transient(i2c_master_dev_handle_t dev, std::uint8_t reg, std::uint8_t* out,
                        std::size_t count) noexcept {
        if (!dev || (dev != first_ && dev != second_) || !out || !count || count > 2 || !current())
            return false;
        std::uint8_t staged[2]{};
        if (i2c_master_transmit_receive(dev, &reg, 1, staged, count, 20) != ESP_OK) {
            ++transient_failures_;
            return false;
        }
        if (!current()) return false;
        for (std::size_t i = 0; i < count; ++i)
            out[i] = staged[i];
        return true;
    }
    unsigned transient_failures() const noexcept { return transient_failures_; }
    void retire() noexcept {
        if (owner_) retired_ = true;
    }

private:
    bool fail() noexcept {
        if (!fault_) {
            fault_ = true;
            owner_->latch_recovery();
        }
        return false;
    }
    PreparedI2cOwner* owner_{};
    i2c_master_dev_handle_t first_{}, second_{};
    std::uint64_t epoch_{};
    bool fault_{}, retired_{};
    unsigned transient_failures_{};
};
}  // namespace meshable::pager_bus
