#pragma once
#include "idf_prepared_i2c.hpp"
#include "power/charger_probe.hpp"

namespace meshable::pager_bus {
// A separate commissioning owner must establish hardware inhibition BEFORE
// reset/USB, exact BQ25896 address/board identity, exclusive synchronous I2C
// (no async callbacks), and retain the inhibit through faults and watchdog
// resets. Revoke the epoch on any interruption. Never infer this from chip ID.
class InhibitOwner : public PreparedI2cOwner {
public:
    virtual bool externally_inhibited(i2c_master_dev_handle_t device,
                                      std::uint64_t epoch) noexcept = 0;
};

// One attempt on a previously prepared fixture. No generic register writer
// escapes this object. Not reachable from the diagnostic app_main.
class IdfChargerInhibit final : private pager_power::RegisterIo {
public:
    IdfChargerInhibit() = default;
    IdfChargerInhibit(const IdfChargerInhibit&) = delete;
    IdfChargerInhibit& operator=(const IdfChargerInhibit&) = delete;

    pager_power::Result prepare(InhibitOwner& owner, i2c_master_dev_handle_t dev) noexcept {
        using pager_power::Result;
        if (used_) return Result::io_error;
        used_ = true;
        if (!dev) return Result::io_error;
        const auto epoch = owner.continuity_epoch(dev);
        if (!epoch || !*epoch || !owner.externally_inhibited(dev, *epoch)) return Result::io_error;
        dev_ = dev;
        owner_ = &owner;
        epoch_ = *epoch;
        auto result = pager_power::prepare_inhibited(*this);
        if (!valid()) result = Result::io_error;
        if (result == Result::observed_inhibited && phase_ != 8) result = Result::io_error;
        if (result != Result::observed_inhibited) owner.latch_recovery();
        owner_ = nullptr;
        dev_ = nullptr;
        return result;
    }

private:
    bool valid() noexcept {
        return owner_ && owner_->externally_inhibited(dev_, epoch_) &&
               owner_->continuity_epoch(dev_) == epoch_;
    }
    bool read(std::uint8_t reg, std::uint8_t& out) noexcept override {
        using namespace pager_power;
        constexpr std::uint8_t reads[] = {
            identity_register, control_register, 0xff, control_register, 0xff, identity_register,
            control_register,  current_register};
        if (phase_ >= 8 || reg == 0xff || reads[phase_] != reg || !valid()) return false;
        std::uint8_t byte{};
        if (i2c_master_transmit_receive(dev_, &reg, 1, &byte, 1, 20) != ESP_OK || !valid())
            return false;
        if (phase_ == 1) control_ = byte & 0x0fu;
        if (phase_ == 6 && byte != control_) return false;
        out = byte;
        ++phase_;
        return true;
    }
    bool write(std::uint8_t reg, std::uint8_t value) noexcept override {
        using namespace pager_power;
        const bool disable = phase_ == 2 && reg == control_register && value == control_;
        const bool limit = phase_ == 4 && reg == current_register && value == candidate_code;
        if ((!disable && !limit) || !valid()) return false;
        const std::uint8_t bytes[] = {reg, value};
        if (i2c_master_transmit(dev_, bytes, sizeof(bytes), 20) != ESP_OK || !valid()) return false;
        ++phase_;
        return true;
    }

    bool used_{};
    std::uint8_t phase_{}, control_{};
    InhibitOwner* owner_{};
    i2c_master_dev_handle_t dev_{};
    std::uint64_t epoch_{};
};
}  // namespace meshable::pager_bus
