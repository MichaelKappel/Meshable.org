#pragma once
#include <cstdint>
#include <optional>
namespace meshable::pager_input {
// Serialized, normalized raw pushbutton samples. Physical owner must verify
// polarity, all-released state, timing policy and uninterrupted capture.
// No GPIO, delay, auto-repeat, or inference of missing edges.
class ButtonDebounce final {
public:
    enum class Edge { none, press, release, fault };
    bool attach(std::uint64_t now, std::uint64_t revision, std::uint32_t stable_ms,
                std::uint32_t max_gap_ms, bool verified_released) noexcept {
        if (attached_ || !verified_released || !stable_ms || !max_gap_ms) return false;
        attached_ = true;
        stable_ = candidate_ = blocked_ = false;
        last_ = since_ = now;
        revision_ = revision;
        stable_ms_ = stable_ms;
        max_gap_ms_ = max_gap_ms;
        return true;
    }
    bool attached() const noexcept { return attached_; }
    void invalidate() noexcept {
        attached_ = false;
        stable_ = candidate_ = blocked_ = false;
    }
    // Only the dispatcher's own admitted edge may rebase its revision.
    void dispatched(std::uint64_t revision) noexcept { revision_ = revision; }
    Edge sample(bool pressed, std::optional<std::uint64_t> time, std::uint64_t revision) noexcept {
        if (!attached_) return Edge::none;
        if (!time || *time < last_ || *time - last_ > max_gap_ms_) {
            invalidate();
            return Edge::fault;
        }
        const auto now = *time;
        last_ = now;
        if (revision != revision_) {
            revision_ = revision;
            // A press spanning an unrelated input or sleep boundary must not
            // act in the new context. Require a qualified release first.
            if (!stable_ && (candidate_ || pressed)) blocked_ = true;
            candidate_ = pressed;
            since_ = now;
            return Edge::none;
        }
        if (pressed != candidate_) {
            candidate_ = pressed;
            since_ = now;
            return Edge::none;
        }
        if (now - since_ < stable_ms_) return Edge::none;
        if (blocked_) {
            if (!pressed) blocked_ = false;
            return Edge::none;
        }
        if (pressed == stable_) return Edge::none;
        stable_ = pressed;
        return pressed ? Edge::press : Edge::release;
    }

private:
    bool attached_{}, stable_{}, candidate_{}, blocked_{};
    std::uint64_t last_{}, since_{}, revision_{};
    std::uint32_t stable_ms_{}, max_gap_ms_{};
};
}  // namespace meshable::pager_input
