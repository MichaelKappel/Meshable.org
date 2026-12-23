#pragma once
#include <array>
#include <cstdint>
#include <cstddef>
#include <limits>
namespace meshable::pager_app {
// Volatile user countdown; runtime supplies monotonic milliseconds.
enum class CountdownState { ready, starting, running, expired, clock_fault };
enum class CountdownAlert { none, pending, accepted, suppressed, rejected };
class Countdown final {
public:
    static constexpr std::array<unsigned, 5> presets{1, 5, 15, 30, 60};
    CountdownState state() const noexcept { return state_; }
    CountdownAlert alert() const noexcept { return alert_; }
    unsigned minutes() const noexcept { return presets[choice_]; }
    bool choose(bool forward) noexcept {
        if (state_ != CountdownState::ready) return false;
        choice_ = (choice_ + (forward ? 1 : presets.size() - 1)) % presets.size();
        return true;
    }
    bool request_start() noexcept {
        if (state_ != CountdownState::ready) return false;
        state_ = CountdownState::starting;
        return true;
    }
    bool cancel_or_acknowledge() noexcept {
        if (state_ == CountdownState::ready || state_ == CountdownState::clock_fault) return false;
        state_ = CountdownState::ready;
        alert_ = CountdownAlert::none;
        deadline_ = 0;
        return true;
    }
    void invalidate_clock() noexcept { fault(); }
    void observe(std::uint64_t now) noexcept {
        if (state_ == CountdownState::clock_fault) return;
        if (seen_ && now < last_) {
            fault();
            return;
        }
        seen_ = true;
        last_ = now;
        if (state_ == CountdownState::starting) {
            const auto duration = std::uint64_t{minutes()} * 60000;
            if (duration > std::numeric_limits<std::uint64_t>::max() - now) {
                fault();
                return;
            }
            deadline_ = now + duration;
            state_ = CountdownState::running;
        } else if (state_ == CountdownState::running && now >= deadline_) {
            state_ = CountdownState::expired;
            alert_ = CountdownAlert::pending;
        }
    }
    std::uint64_t seconds_remaining() const noexcept {
        if (state_ == CountdownState::starting) return std::uint64_t{minutes()} * 60;
        if (state_ != CountdownState::running) return 0;
        const auto ms = deadline_ - last_;
        return ms / 1000 + (ms % 1000 != 0);
    }
    // One attempt per expiry, including suppressed/rejected requests.
    bool finish_alert(CountdownAlert result) noexcept {
        if (state_ != CountdownState::expired || alert_ != CountdownAlert::pending ||
            (result != CountdownAlert::accepted && result != CountdownAlert::suppressed &&
             result != CountdownAlert::rejected))
            return false;
        alert_ = result;
        return true;
    }

private:
    void fault() noexcept {
        state_ = CountdownState::clock_fault;
        alert_ = CountdownAlert::none;
        deadline_ = 0;
    }
    std::size_t choice_{};
    std::uint64_t last_{}, deadline_{};
    bool seen_{};
    CountdownState state_{CountdownState::ready};
    CountdownAlert alert_{CountdownAlert::none};
};
}  // namespace meshable::pager_app
