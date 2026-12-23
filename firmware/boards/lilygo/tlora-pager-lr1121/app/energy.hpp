#pragma once
#include <cstdint>
namespace meshable::pager_app {
// Logical intent only: no hardware rail, radio, sleep or audio calls.
enum class EnergyMode { normal, saver };
struct EnergyIntent {
    EnergyMode mode;
    bool screen, keyboard_light, optional_work;
    bool messaging{true}, message_sound{true};
};
class EnergyPolicy final {
public:
    static constexpr std::uint64_t normal_timeout = 60000, saver_timeout = 15000;
    bool idle(std::uint64_t now, bool activity, EnergyMode mode) noexcept {
        if (seen_ && now < last_) {
            fault_ = true;
            return false;
        }
        if (fault_) return false;  // No unexpected blanking on a bad clock.
        if (!seen_ || activity) last_activity_ = now;
        seen_ = true;
        last_ = now;
        return now - last_activity_ >= (mode == EnergyMode::saver ? saver_timeout : normal_timeout);
    }
    void invalidate_clock() noexcept { fault_ = true; }
    bool clock_fault() const noexcept { return fault_; }
    EnergyIntent intent(bool awake, EnergyMode mode) const noexcept {
        return {mode, awake, awake && mode == EnergyMode::normal, mode == EnergyMode::normal,
                true, true};
    }

private:
    std::uint64_t last_{}, last_activity_{};
    bool seen_{}, fault_{};
};
}  // namespace meshable::pager_app
