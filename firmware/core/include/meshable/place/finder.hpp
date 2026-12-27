#pragma once
// Where this device is (v0.1.255). The receiver runs only while somebody needs
// the place: a page about places is open, or a place is being shared. Nothing
// is written down; what is known is forgotten half an hour after the last look.
#include "../clock/nmea.hpp"

namespace meshable::places {

class Finder {
public:
    // The receiver stays on a little longer than needed: starting anew takes
    // half a minute under the open sky, going on takes a second.
    static constexpr std::uint64_t linger_ms = 120000, keep_ms = 30ull * 60 * 1000,
                                   fresh_ms = 15000;
    enum class State : std::uint8_t {
        off,      // nobody asked
        looking,  // on, no place yet, or none for a while
        found,
        silent,  // the receiver does not answer
        absent   // this device has none
    };

    // Called every loop by whoever needs the place.
    void need(std::uint64_t now) noexcept {
        if (!wanted(now)) {
            since_ = now;
            in_view_ = 0;
            failed_ = State::off;
        }
        until_ = now + linger_ms;
    }
    bool wanted(std::uint64_t now) const noexcept { return now < until_; }
    // Nobody will need it: off at once, and forgotten.
    void stop() noexcept { *this = {}; }

    // What the receiver said.
    void take(const clocks::Fix& fix, std::uint64_t now) noexcept {
        fix_ = fix;
        when_ = now;
        failed_ = State::off;
    }
    void sky(unsigned in_view) noexcept { in_view_ = in_view; }
    void no_receiver(bool absent) noexcept { failed_ = absent ? State::absent : State::silent; }

    State state(std::uint64_t now) const noexcept {
        if (!wanted(now)) return State::off;
        if (failed_ != State::off) return failed_;
        return here(now, fresh_ms) ? State::found : State::looking;
    }
    // The last place, if it is not older than that.
    const clocks::Fix* here(std::uint64_t now, std::uint64_t age = keep_ms) const noexcept {
        return fix_.at.valid() && now - when_ <= age ? &fix_ : nullptr;
    }
    std::uint64_t age(std::uint64_t now) const noexcept { return now - when_; }
    std::uint64_t looking_for(std::uint64_t now) const noexcept { return now - since_; }
    unsigned in_view() const noexcept { return in_view_; }

    void service(std::uint64_t now) noexcept {
        if (fix_.at.valid() && !here(now)) fix_ = {};
    }

private:
    clocks::Fix fix_{};
    std::uint64_t when_{}, until_{}, since_{};
    unsigned in_view_{};
    State failed_{State::off};
};

}  // namespace meshable::places
