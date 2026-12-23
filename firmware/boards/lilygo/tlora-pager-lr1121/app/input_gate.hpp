#pragma once
#include <cstdint>
namespace meshable::pager_app {
// Raw key identity is board-specific; this layer handles edge/repeat/wake policy.
// All keys held during wake are consumed until EVERY key is released.
class InputGate {
public:
    void sleep() noexcept {
        awake_ = false;
        suppress_ = held_ != 0;
    }
    bool awake() const noexcept { return awake_; }
    bool wake_from_rotation() noexcept {
        if (awake_ || fault_ || held_) return false;
        awake_ = true;
        return true;
    }
    bool navigation_allowed() const noexcept { return awake_ && !suppress_ && !fault_; }
    bool edge(unsigned key, bool pressed) noexcept {
        if (fault_ || key >= 64) return false;
        const auto bit = std::uint64_t{1} << key;
        if (!pressed) {
            held_ &= ~bit;
            if (!held_) suppress_ = false;
            return false;
        }
        if (held_ & bit) return false;
        held_ |= bit;
        if (!awake_) {
            awake_ = true;
            suppress_ = true;
            return false;
        }
        return !suppress_;
    }
    void invalidate() noexcept {
        fault_ = true;
        held_ = 0;
        suppress_ = true;
    }
    // Only a verified physical all-released observation may clear a lost-event fault.
    bool recover(bool all_released) noexcept {
        if (!all_released) return false;
        fault_ = false;
        held_ = 0;
        suppress_ = false;
        return true;
    }

private:
    std::uint64_t held_{};
    bool awake_{true}, suppress_{}, fault_{};
};
}  // namespace meshable::pager_app
