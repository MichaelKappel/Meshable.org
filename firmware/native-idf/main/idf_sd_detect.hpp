#pragma once
#include "idf_prepared_i2c.hpp"
#include "bus/pager_pins.hpp"
namespace meshable::native_sd {
// Read-only XL9555 Port 1 snapshot. The sole verified I2C owner must call
// this under its exclusive bus/edge-capture policy: Input Port reads can
// acknowledge interrupts. A snapshot is not removal-edge continuity, a
// generation counter, proof of rail voltage, or permission to power/format.
// The exact handle is bound lazily under an already prepared owner. Neither
// a changed epoch nor a semantic/transport fault may rebind this instance.
class IdfSdDetect final {
public:
    enum class ActiveLevel { unknown, low, high };
    enum class Presence { unknown, absent, present };
    IdfSdDetect() = default;
    IdfSdDetect(pager_bus::PreparedI2cOwner& owner, i2c_master_dev_handle_t verified_expander,
                ActiveLevel verified_level) noexcept
        : owner_(&owner), device_(verified_expander), level_(verified_level) {}
    IdfSdDetect(const IdfSdDetect&) = delete;
    IdfSdDetect& operator=(const IdfSdDetect&) = delete;
    Presence sample() noexcept {
        return sample_checked([]() noexcept { return true; });
    }
    // The enclosing owner also checks generation, edge epoch, authorization
    // and monotonic time before/after each register read. The synchronous
    // compatibility API uses the same single-register capture implementation.
    template <class Current>
    Presence sample_checked(Current&& current) noexcept {
        if (!begin_checked(current)) return Presence::unknown;
        for (unsigned i = 0; i < 5; ++i) {
            const auto result = step_checked(current);
            if (result) return *result;
        }
        return fail();  // impossible for the fixed five-register capture
    }
    // Serialized cooperative capture. No result is published until direction
    // and polarity are read back and the entire owner window remains current.
    template <class Current>
    bool begin_checked(Current&& current) noexcept {
        if (!owner_ || !device_ || (level_ != ActiveLevel::low && level_ != ActiveLevel::high) ||
            fault_)
            return false;
        if (active_ || !current()) {
            (void)fail();
            return false;
        }
        if (!bound_) {
            if (!session_.bind(*owner_, device_)) {
                (void)fail();
                return false;
            }
            bound_ = true;
        }
        if (!current() || !session_.current()) {
            (void)fail();
            return false;
        }
        stage_ = 0;
        active_ = true;
        return true;
    }
    // Empty = pending; unknown = terminal/unavailable. One SDK read per step.
    template <class Current>
    std::optional<Presence> step_checked(Current&& current) noexcept {
        if (!active_ || fault_) return Presence::unknown;
        constexpr std::uint8_t registers[]{7, 5, 1, 7, 5};  // XL9555: config, polarity, input
        constexpr auto mask = pager_board::sd_detect.mask();
        if (!current() || !session_.read(device_, registers[stage_], &values_[stage_], 1) ||
            !current())
            return fail();
        if (stage_ == 0 && !(values_[0] & mask)) return fail();
        if (stage_ == 3 && ((values_[0] ^ values_[3]) & mask)) return fail();
        if (++stage_ < 5) return {};
        if (((values_[1] ^ values_[4]) & mask) || !current() || !session_.current()) return fail();
        active_ = false;
        const bool physical_high = ((values_[2] ^ values_[1]) & mask) != 0;
        return physical_high == (level_ == ActiveLevel::high) ? Presence::present
                                                              : Presence::absent;
    }
    bool capturing() const noexcept { return active_; }
    // A clock or admission observation may need to check custody without
    // touching the expander or acknowledging its interrupt.
    bool prepared_current() noexcept {
        if (!bound_ || fault_) return false;
        if (!session_.current()) {
            (void)fail();
            return false;
        }
        return true;
    }
    bool faulted() const noexcept { return fault_; }

private:
    Presence fail() noexcept {
        fault_ = true;
        active_ = false;
        session_.retire();
        return Presence::unknown;
    }
    pager_bus::PreparedI2cOwner* owner_{};
    i2c_master_dev_handle_t device_{};
    ActiveLevel level_{ActiveLevel::unknown};
    pager_bus::PreparedI2cSession session_;
    std::uint8_t values_[5]{};
    unsigned stage_{};
    bool bound_{}, fault_{}, active_{};
};
}  // namespace meshable::native_sd
