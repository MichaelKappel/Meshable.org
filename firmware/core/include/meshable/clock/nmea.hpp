#pragma once
// The time out of what a GPS receiver writes (v0.1.253). Only the time: the
// position in the same line is passed over and kept nowhere.
//
//   $GNRMC,193512.00,A,<lat>,N,<lon>,W,<speed>,<course>,261226,...*5C
//
// "A" says that the receiver has a fix; before that the time in it is a guess.
#include "clock.hpp"
#include <cstddef>

namespace meshable::clocks {

class GpsTime {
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
        if (end < 6 || line_[2] != 'R' || line_[3] != 'M' || line_[4] != 'C' || line_[5] != ',')
            return {};
        std::size_t starts[11]{}, fields = 0, lengths[11]{};
        for (std::size_t i = 6, from = 6; i <= end && fields < 11; ++i) {
            if (i < end && line_[i] != ',') continue;
            starts[fields] = from;
            lengths[fields++] = i - from;
            from = i + 1;
        }
        constexpr std::size_t clock = 0, state = 1, date = 8;
        if (fields <= date || lengths[clock] < 6 || lengths[state] != 1 ||
            line_[starts[state]] != 'A' || lengths[date] != 6)
            return {};
        unsigned h{}, m{}, s{}, day{}, month{}, year{};
        const char* t = line_ + starts[clock];
        const char* d = line_ + starts[date];
        if (!two(t, h) || !two(t + 2, m) || !two(t + 4, s) || !two(d, day) || !two(d + 2, month) ||
            !two(d + 4, year) || h > 23 || m > 59 || s > 60 ||
            !real_date(static_cast<std::int32_t>(2000 + year), month, day))
            return {};
        const auto utc = seconds_of(static_cast<std::int32_t>(2000 + year), month, day, h, m, s);
        if (!plausible(utc)) return {};
        return static_cast<std::uint32_t>(utc);
    }

    char line_[96]{};  // the standard allows 82
    std::size_t used_{};
    bool open_{};
    std::uint32_t lines_{};
};

}  // namespace meshable::clocks
