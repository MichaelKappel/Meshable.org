#pragma once
// A button that means one thing when it is pressed and another when it is held
// (v0.1.267): the Pager's BOOT. A press counts when the button comes up again.
#include <cstdint>

namespace meshable {

class HoldButton {
public:
    enum class Event : std::uint8_t { none, press, hold };
    static constexpr std::uint64_t steady_ms = 30, hold_ms = 2000;

    // Every loop, whether it is down. One that was down from the start does
    // nothing until it has been let go: it woke the device.
    Event feed(bool down, std::uint64_t now) noexcept {
        if (down != seen_) {
            seen_ = down;
            since_ = now;
        }
        if (seen_ == down_)
            return down_ && free_ && !told_ && now - since_ >= hold_ms ? hold() : Event::none;
        if (now - since_ < steady_ms) return Event::none;
        down_ = seen_;
        if (down_) return Event::none;
        const bool press = free_ && !told_;
        free_ = true;
        told_ = false;
        return press ? Event::press : Event::none;
    }

private:
    Event hold() noexcept {
        told_ = true;
        return Event::hold;
    }
    std::uint64_t since_{};
    bool seen_{true}, down_{true}, free_{}, told_{};
};

}  // namespace meshable
