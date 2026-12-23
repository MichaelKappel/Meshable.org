#pragma once
#include <array>
#include <cstdint>
namespace meshable::pager_input {
// Serialized logical decoder only. Caller supplies verified A/B phase at
// a mechanical detent and orientation; no GPIO mapping or sampling guarantee.
class Quadrature final {
public:
    enum class Step { none, forward, reverse, fault };
    bool attach(std::uint8_t detent_phase, bool increasing_forward, std::uint64_t revision,
                bool verified) noexcept {
        if (attached_ || !verified || detent_phase > 3) return false;
        attached_ = synced_ = true;
        anchor_ = last_ = detent_phase;
        increasing_forward_ = increasing_forward;
        revision_ = revision;
        return true;
    }
    bool attached() const noexcept { return attached_; }
    void invalidate() noexcept {
        attached_ = synced_ = false;
        quarters_ = 0;
    }
    Step sample(std::uint8_t phase, std::uint64_t revision) noexcept {
        if (!attached_) return Step::none;
        if (phase > 3) {
            invalidate();
            return Step::fault;
        }
        // A sleep, wake or independent UI action invalidates the partial
        // gesture. Never interpret a transition spanning different revisions.
        if (revision != revision_) {
            revision_ = revision;
            resync(phase);
            return Step::none;
        }
        if (!synced_) {
            resync(phase);
            return Step::none;
        }
        if (phase == last_) return Step::none;
        // Increasing Gray cycle: 00 -> 01 -> 11 -> 10 -> 00.
        constexpr std::array<int, 4> position{0, 1, 3, 2};
        const auto delta = (position[phase] - position[last_] + 4) % 4;
        if (delta == 2) {
            resync(phase);
            return Step::none;
        }  // missed/ambiguous edge
        quarters_ += delta == 1 ? 1 : -1;
        last_ = phase;
        if (phase != anchor_) return Step::none;
        const int completed = quarters_;
        quarters_ = 0;
        if (completed != 4 && completed != -4) return Step::none;
        return (completed == 4) == increasing_forward_ ? Step::forward : Step::reverse;
    }

private:
    void resync(std::uint8_t phase) noexcept {
        quarters_ = 0;
        last_ = phase;
        synced_ = phase == anchor_;
    }
    bool attached_{}, synced_{}, increasing_forward_{};
    std::uint8_t anchor_{}, last_{};
    int quarters_{};
    std::uint64_t revision_{};
};
}  // namespace meshable::pager_input
