#pragma once
// What a tracker notices by itself (v0.1.265): somebody moves it, it leaves its
// circle, it gets hot, its battery runs low. Each is noticed once, and again only
// after it was over; a truck passing by or one bad place from the receiver is
// nothing.
#include "talk.hpp"
#include <cmath>

namespace meshable::tracker {

// Degrees Celsius from its warmth sensor: a resistor that grows with the cold, from
// the pin to a rail, with 8250 ohms below. 10 kilohms at 25 degrees; between -20 and
// 100 this is within two degrees of the maker's table. -100: there is no sensor.
inline int degrees(int pin_mv, int battery_mv) noexcept {
    const int rail = battery_mv > 3300 ? 3300 : battery_mv;
    if (pin_mv < 30 || pin_mv > rail - 30) return -100;
    const float ohms = 8250.0f * static_cast<float>(rail - pin_mv) / static_cast<float>(pin_mv);
    const float kelvin = 1 / (1 / 298.15f + std::log(ohms / 10000) / 3380);
    return static_cast<int>(std::lround(kelvin - 273.15f));
}

class Watch {
public:
    static constexpr std::uint64_t alone_ms = 2ull * 60 * 1000,  // it is left alone after that
        stir_ms = 10000;
    static constexpr unsigned stirs = 6, fixes = 2, looks = 2;
    static constexpr std::uint32_t low = 20, very_low = 7, well = 30, cooler = 3;

    // Its sensor felt something, up to five times a second. True: it is no bump,
    // somebody moves it who found it lying still.
    bool felt(std::uint64_t now) noexcept {
        const bool alone = felt_at_ && now - felt_at_ >= alone_ms;
        felt_at_ = now ? now : 1;
        if (alone) armed_ = true;
        if (now - stir_at_ > stir_ms) {
            stir_at_ = now;
            stirred_ = 0;
        }
        if (!armed_ || ++stirred_ < stirs) return false;
        armed_ = false;
        return true;
    }
    // Left or back, when two places in a row say so; how exact they are counts.
    What place(const Fence& f, places::Point at, float about_m) noexcept {
        if (!f.radius) {
            told_ = {};
            return {};
        }
        if (!(told_ == f)) {  // a new one: no word about where it is already
            told_ = f;
            knows_ = false;
            count_ = 0;
        }
        const auto far = places::metres(f.at, at), r = static_cast<float>(f.radius);
        const auto near = about_m > r / 2 ? r / 2 : about_m;
        const bool out = outside_ && knows_ ? far > r - near : far - about_m > r;
        if (knows_ && out == outside_) {
            count_ = 0;
            return {};
        }
        if (++count_ < fixes) return {};
        count_ = 0;
        const bool news = knows_ && out != outside_;
        knows_ = true;
        outside_ = out;
        return !news ? What{} : out ? What::left : What::back;
    }
    bool outside() const noexcept { return knows_ && outside_ && told_.radius; }

    // Degrees Celsius, a few times a minute; `limit` 0: nobody wants to know.
    bool warm(int c, std::uint32_t limit) noexcept {
        const int to = static_cast<int>(limit);
        if (!limit || c <= to - static_cast<int>(cooler)) {
            hot_ = 0;
            return false;
        }
        if (c < to || hot_ >= looks) return false;
        return ++hot_ == looks;
    }
    // Percent. Once at 20 and once at 7.
    bool battery(std::uint32_t percent, bool charging, std::uint64_t now) noexcept {
        last(percent, charging, now);
        const unsigned step = percent <= very_low ? 2 : percent <= low ? 1 : 0;
        if (charging || percent >= well) said_ = 0;
        if (charging || step <= said_) return false;
        said_ = step;
        return true;
    }
    // How many hours are left, and one, going by what it lost since it was on the
    // cable; 0: that is not known yet.
    std::uint32_t hours() const noexcept { return hours_; }

private:
    void last(std::uint32_t percent, bool charging, std::uint64_t now) noexcept {
        if (charging || !from_ || percent > from_ + 2) {
            from_ = charging ? 0 : percent;
            from_at_ = now;
            hours_ = 0;
            return;
        }
        // Less than that says nothing: a voltage is not that exact.
        if (percent + 5 > from_ || now - from_at_ < 3600000) return;
        const auto left = (now - from_at_) / 1000 * percent / (from_ - percent) / 3600;
        hours_ = static_cast<std::uint32_t>(left > 9999 ? 9999 : left) + 1;
    }
    Fence told_{};
    std::uint64_t felt_at_{}, stir_at_{}, from_at_{};
    std::uint32_t from_{}, hours_{};
    unsigned stirred_{}, count_{}, hot_{}, said_{};
    bool armed_{}, knows_{}, outside_{};
};

}  // namespace meshable::tracker
