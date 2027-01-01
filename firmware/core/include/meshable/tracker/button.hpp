#pragma once
// One button and what it means (v0.1.264). A short press asks how the tracker is,
// two tell its owners that all is well, five that somebody needs help (v0.1.265).
// Held, each step is heard, and letting go chooses it.
#include <cstdint>

namespace meshable::tracker {

class Button {
public:
    enum class Told : std::uint8_t {
        nothing,
        step,    // held long enough for the next thing: a sound says so
        press,   // how are you?
        twice,   // all is well: this is where I am
        help,    // five times, quickly
        pair,    // held 3 seconds
        off,     // held 8 seconds
        forget,  // held 20 seconds
    };
    static constexpr std::uint64_t firm_ms = 30, pair_ms = 3000, off_ms = 8000, forget_ms = 20000,
                                   more_ms = 450;  // until the next press of several

    // Every loop. What is held at the start does not count: it was that that
    // switched the device on.
    Told step(bool down, std::uint64_t now) noexcept {
        if (down != raw_) {
            raw_ = down;
            since_ = now;
        }
        if (presses_ && !down_ && raw_ == down_ && now - let_go_ >= more_ms) {
            const auto n = presses_;
            presses_ = 0;
            // Three and four are nothing: a try for five, or two too many.
            return n == 1   ? Told::press
                   : n == 2 ? Told::twice
                   : n >= 5 ? Told::help
                            : Told::nothing;
        }
        if (now - since_ < firm_ms || !known_) {
            if (!known_ && now - since_ >= firm_ms) {
                known_ = true;
                down_ = ignore_ = raw_;
            }
            return Told::nothing;
        }
        if (raw_ != down_) {
            down_ = raw_;
            if (down_) {
                pressed_ = now;
                heard_ = 0;
                return Told::nothing;
            }
            if (ignore_) {
                ignore_ = false;
                return Told::nothing;
            }
            const auto told = meant(now - pressed_);
            if (told != Told::press) {
                presses_ = 0;
                return told;
            }
            let_go_ = now;
            ++presses_;
            return Told::nothing;
        }
        if (!down_ || ignore_) return Told::nothing;
        const auto k = level(now - pressed_);
        if (k <= heard_) return Told::nothing;
        heard_ = k;
        return Told::step;
    }
    bool down() const noexcept { return down_; }

private:
    static unsigned level(std::uint64_t ms) noexcept {
        return ms >= forget_ms ? 3u : ms >= off_ms ? 2u : ms >= pair_ms ? 1u : 0u;
    }
    static Told meant(std::uint64_t ms) noexcept {
        constexpr Told all[] = {Told::press, Told::pair, Told::off, Told::forget};
        return all[level(ms)];
    }
    bool raw_{}, down_{}, known_{}, ignore_{};
    unsigned heard_{}, presses_{};
    std::uint64_t since_{}, pressed_{}, let_go_{};
};

}  // namespace meshable::tracker
