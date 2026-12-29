#pragma once
// What the device listens to on its USB port: the time of the computer it is
// connected to (v0.1.253), and the wish for its report of what works
// (v0.1.254, check/report.hpp), both from the installer page.
//
//   MESHABLE-TIME 1 <Unix seconds> <minutes east of UTC> <summer rule> <12|24>
//   MESHABLE-CHECK 1
//
// Anything else is passed over. Whoever holds the cable could also write other
// firmware, so the line needs no proof of who sent it.
#include "meshable/base/text.hpp"
#include "clock.hpp"
#include <cstddef>
#include <cstring>

namespace meshable::clocks {

struct ComputerTime {
    std::uint32_t utc{};
    Zone zone{};
    bool hours24{};
};

class UsbLine {
public:
    std::optional<ComputerTime> feed(char c) noexcept {
        if (c == '\n' || c == '\r') {
            const auto t = lost_ ? std::nullopt : finish();
            if (!lost_ && used_ == sizeof check - 1 && std::memcmp(line_, check, used_) == 0)
                check_ = true;
            used_ = 0;
            lost_ = false;
            return t;
        }
        if (used_ == sizeof line_ || c < 32 || c > 126)
            lost_ = true;
        else
            line_[used_++] = c;
        return {};
    }

    // The report was asked for; says so once.
    bool take_check() noexcept {
        const bool asked = check_;
        check_ = false;
        return asked;
    }

private:
    static constexpr char check[] = "MESHABLE-CHECK 1";
    // The next number after exactly one space.
    static bool number(const char*& p, const char* end, std::int64_t& out) noexcept {
        if (p == end || *p != ' ') return false;
        ++p;
        const bool minus = p != end && *p == '-';
        if (minus) ++p;
        const char* first = p;
        out = 0;
        while (p != end && base::is_digit(*p) && p - first < 10)
            out = out * 10 + (*p++ - '0');
        if (minus) out = -out;
        return p != first;
    }
    std::optional<ComputerTime> finish() const noexcept {
        constexpr char start[] = "MESHABLE-TIME 1";
        constexpr std::size_t n = sizeof start - 1;
        if (used_ < n || std::memcmp(line_, start, n) != 0) return {};
        const char* p = line_ + n;
        const char* end = line_ + used_;
        std::int64_t utc{}, minutes{}, summer{}, hours{};
        if (!number(p, end, utc) || !number(p, end, minutes) || !number(p, end, summer) ||
            !number(p, end, hours) || p != end)
            return {};
        if (!plausible(utc) || minutes < -12 * 60 || minutes > 14 * 60 || summer < 0 ||
            summer > static_cast<std::int64_t>(last_summer) || (hours != 12 && hours != 24))
            return {};
        return ComputerTime{static_cast<std::uint32_t>(utc),
                            {static_cast<std::int16_t>(minutes), static_cast<Summer>(summer)},
                            hours == 24};
    }

    char line_[64]{};
    std::size_t used_{};
    bool lost_{}, check_{};
};

}  // namespace meshable::clocks
