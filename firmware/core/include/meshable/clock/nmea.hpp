#pragma once
// What a GPS receiver writes, once a second: the time (v0.1.253) and, for who
// asks for it, the place (v0.1.255).
//
//   $GNRMC,193512.00,A,<lat>,N,<lon>,W,<speed>,<course>,261226,...*5C
//   $GNGGA,193512.00,<lat>,N,<lon>,W,<quality>,<used>,<HDOP>,<height>,M,...*5C
//   $GPGSV,<lines>,<line>,<in view>,...*5C
//
// "A" says that the receiver has a fix; before that the time in it is a guess.
#include "../place/geo.hpp"
#include "clock.hpp"
#include <cstddef>

namespace meshable::clocks {

// A place as the receiver gives it.
struct Fix {
    places::Point at{};
    std::uint16_t about_m{};    // how far off it may be
    std::int16_t height_m{};    // above the sea
    std::uint16_t speed_cm{};   // a second
    std::uint16_t course{};     // degrees from north; only means something in motion
    std::uint8_t satellites{};  // used for it
};

class GpsLines {
public:
    // One character from the receiver. A time when it completed a good line.
    std::optional<std::uint32_t> feed(char c) noexcept {
        if (c == '$') {
            used_ = 0;
            open_ = true;
            return {};
        }
        if (!open_) return {};
        if (c == '\r' || c == '\n') {
            open_ = false;
            return finish();
        }
        if (c < 32 || c > 126 || used_ == sizeof line_) {
            open_ = false;
            return {};
        }
        line_[used_++] = c;
        return {};
    }
    // Lines whose check sum was right: there is a receiver, at this speed.
    std::uint32_t lines() const noexcept { return lines_; }
    // The place of the last second, once. Only a good one: at least four
    // satellites that stand well apart.
    std::optional<Fix> take_fix() noexcept {
        const auto fix = fix_;
        fix_ = {};
        return fix;
    }
    // Satellites the receiver hears now, of all systems.
    unsigned in_view() const noexcept {
        unsigned n = 0;
        for (const auto v : view_)
            n += v;
        return n;
    }

private:
    static constexpr int hex(char c) noexcept {
        return c >= '0' && c <= '9'   ? c - '0'
               : c >= 'A' && c <= 'F' ? c - 'A' + 10
               : c >= 'a' && c <= 'f' ? c - 'a' + 10
                                      : -1;
    }
    static constexpr bool two(const char* p, unsigned& out) noexcept {
        if (p[0] < '0' || p[0] > '9' || p[1] < '0' || p[1] > '9') return false;
        out = static_cast<unsigned>((p[0] - '0') * 10 + (p[1] - '0'));
        return true;
    }
    std::optional<std::uint32_t> finish() noexcept {
        if (used_ < 4 || line_[used_ - 3] != '*') return {};
        const int high = hex(line_[used_ - 2]), low = hex(line_[used_ - 1]);
        const std::size_t end = used_ - 3;
        unsigned sum = 0;
        for (std::size_t i = 0; i < end; ++i)
            sum ^= static_cast<unsigned char>(line_[i]);
        if (high < 0 || low < 0 || sum != static_cast<unsigned>(high * 16 + low)) return {};
        ++lines_;
        // Two letters for the satellites used, then the kind of line.
        if (end < 6 || line_[5] != ',') return {};
        split(end);
        const auto is = [this](char a, char b, char c) noexcept {
            return line_[2] == a && line_[3] == b && line_[4] == c;
        };
        if (is('R', 'M', 'C')) return position_and_time();
        if (is('G', 'G', 'A')) quality();
        if (is('G', 'S', 'V')) sky();
        return {};
    }
    // The parts between the commas, after the kind of line.
    void split(std::size_t end) noexcept {
        fields_ = 0;
        for (std::size_t i = 6, from = 6; i <= end && fields_ < max_fields; ++i) {
            if (i < end && line_[i] != ',') continue;
            starts_[fields_] = static_cast<std::uint8_t>(from);
            lengths_[fields_++] = static_cast<std::uint8_t>(i - from);
            from = i + 1;
        }
    }
    const char* field(std::size_t i) const noexcept { return line_ + starts_[i]; }
    std::size_t length(std::size_t i) const noexcept { return i < fields_ ? lengths_[i] : 0; }
    // "12.34" as 1234 for two digits behind the point. False: not such a number, or too large.
    bool decimal(std::size_t i, unsigned behind, std::int32_t& out) const noexcept {
        const auto n = length(i);
        const char* t = n ? field(i) : nullptr;
        std::size_t at = n && *t == '-' ? 1 : 0;
        const bool minus = at;
        std::int64_t v = 0;
        unsigned after = 0;
        bool point = false;
        if (at >= n) return false;
        for (; at < n; ++at) {
            if (t[at] == '.' && !point) {
                point = true;
                continue;
            }
            if (t[at] < '0' || t[at] > '9') return false;
            if (point && after == behind) continue;
            v = v * 10 + (t[at] - '0');
            after += point;
            if (v > 2000000000) return false;
        }
        for (; after < behind; ++after)
            v *= 10;
        if (v > 2000000000) return false;
        out = static_cast<std::int32_t>(minus ? -v : v);
        return true;
    }
    // "4152.68600" and "N": degrees and minutes in one number.
    bool coordinate(std::size_t i, char plus, char minus, std::int32_t& out) const noexcept {
        std::int32_t v = 0;  // 1e-5 minutes, and a hundred minutes for each degree
        const char side = length(i + 1) == 1 ? *field(i + 1) : 0;
        if ((side != plus && side != minus) || length(i) < 4 || !decimal(i, 5, v) || v < 0)
            return false;
        const std::int64_t degrees = v / 10000000, minutes = v % 10000000;
        if (minutes >= 6000000) return false;
        const auto e7 = degrees * 10000000 + (minutes * 100 + 30) / 60;
        out = static_cast<std::int32_t>(side == plus ? e7 : -e7);
        return true;
    }
    std::optional<std::uint32_t> position_and_time() noexcept {
        constexpr std::size_t clock = 0, state = 1, lat = 2, lon = 4, speed = 6, course = 7,
                              date = 8;
        fix_ = {};
        if (fields_ <= date || length(clock) < 6 || length(state) != 1 || *field(state) != 'A' ||
            length(date) != 6) {
            good_ = false;
            return {};
        }
        Fix f{};
        std::int32_t v = 0;
        if (good_ && coordinate(lat, 'N', 'S', f.at.lat) && coordinate(lon, 'E', 'W', f.at.lon) &&
            f.at.valid()) {
            f.about_m = about_m_;
            f.height_m = height_m_;
            f.satellites = used_for_it_;
            if (decimal(speed, 2, v) && v >= 0)  // knots
                f.speed_cm = static_cast<std::uint16_t>(v > 100000 ? 0xffff : v * 5144 / 10000);
            if (decimal(course, 0, v) && v >= 0 && v <= 360)
                f.course = static_cast<std::uint16_t>(v % 360);
            fix_ = f;
        }
        good_ = false;  // what the next second says of itself
        unsigned h{}, m{}, s{}, day{}, month{}, year{};
        const char* t = field(clock);
        const char* d = field(date);
        if (!two(t, h) || !two(t + 2, m) || !two(t + 4, s) || !two(d, day) || !two(d + 2, month) ||
            !two(d + 4, year) || h > 23 || m > 59 || s > 60 ||
            !real_date(static_cast<std::int32_t>(2000 + year), month, day))
            return {};
        const auto utc = seconds_of(static_cast<std::int32_t>(2000 + year), month, day, h, m, s);
        if (!plausible(utc)) return {};
        return static_cast<std::uint32_t>(utc);
    }
    // How good the place of this second is. HDOP says how well the satellites
    // stand; times five it is about the metres most places are within.
    void quality() noexcept {
        constexpr std::size_t kind = 5, used = 6, hdop = 7, height = 8;
        std::int32_t q = 0, n = 0, h = 0, v = 0;
        good_ = decimal(kind, 0, q) && q > 0 && q < 6 && decimal(used, 0, n) && n >= 4 && n < 100 &&
                decimal(hdop, 2, h) && h > 0 && h <= 1000;
        if (!good_) return;
        used_for_it_ = static_cast<std::uint8_t>(n);
        about_m_ = static_cast<std::uint16_t>(h * 5 / 100 < 5 ? 5 : h * 5 / 100);
        height_m_ = decimal(height, 0, v) && v > -1000 && v < 10000 ? static_cast<std::int16_t>(v)
                                                                    : std::int16_t{};
    }
    void sky() noexcept {
        constexpr const char* systems = "PLABQN";  // GPS, GLONASS, Galileo, BeiDou, QZSS, any
        std::int32_t v = 0;
        for (std::size_t i = 0; i < sizeof view_; ++i)
            if (line_[1] == systems[i] && decimal(2, 0, v) && v >= 0 && v < 100)
                view_[i] = static_cast<std::uint8_t>(v);
    }

    static constexpr std::size_t max_fields = 11;
    std::uint8_t starts_[max_fields]{}, lengths_[max_fields]{};
    std::size_t fields_{};
    std::uint8_t view_[6]{};
    std::optional<Fix> fix_{};
    bool good_{};
    std::uint8_t used_for_it_{};
    std::uint16_t about_m_{};
    std::int16_t height_m_{};
    char line_[96]{};  // the standard allows 82
    std::size_t used_{};
    bool open_{};
    std::uint32_t lines_{};
};

}  // namespace meshable::clocks
