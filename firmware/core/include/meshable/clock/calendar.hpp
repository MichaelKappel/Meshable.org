#pragma once
// Days and hours from Unix seconds and back (v0.1.253). Integers only, no
// system library, so that the device, the tests and the tools agree.
#include <cstdint>

namespace meshable::clocks {

inline constexpr std::int64_t day_seconds = 86400;

struct Date {
    std::int32_t year{};
    unsigned month{}, day{};  // from 1
    unsigned weekday{};       // 0: Sunday
};
struct Moment {
    Date date{};
    std::int32_t days{};  // since 1970-01-01, to compare days
    unsigned hour{}, minute{}, second{};
};

constexpr bool leap(std::int32_t year) noexcept {
    return (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
}
constexpr unsigned month_days(std::int32_t year, unsigned month) noexcept {
    constexpr unsigned days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return month < 1 || month > 12 ? 0 : days[month - 1] + (month == 2 && leap(year) ? 1u : 0u);
}
// Days since 1970-01-01 of a date from 1970 on.
constexpr std::int32_t days_of(std::int32_t year, unsigned month, unsigned day) noexcept {
    // Counted from March, so that the leap day is the last of its year.
    const std::int32_t y = month <= 2 ? year - 1 : year;
    const auto m = static_cast<std::int32_t>(month <= 2 ? month + 9 : month - 3);
    return y * 365 + y / 4 - y / 100 + y / 400 + (m * 153 + 2) / 5 +
           static_cast<std::int32_t>(day) - 1 - 719468;
}
constexpr Date date_of(std::int32_t days) noexcept {
    const std::int32_t z = days + 719468, era = z / 146097, doe = z - era * 146097;
    const std::int32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const std::int32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    const std::int32_t month = mp < 10 ? mp + 3 : mp - 9;
    return {yoe + era * 400 + (month <= 2 ? 1 : 0), static_cast<unsigned>(month),
            static_cast<unsigned>(doy - (153 * mp + 2) / 5 + 1),
            static_cast<unsigned>((days + 4) % 7)};
}
// `seconds` since 1970, from 0 on.
constexpr Moment moment_of(std::int64_t seconds) noexcept {
    if (seconds < 0) seconds = 0;
    const auto days = static_cast<std::int32_t>(seconds / day_seconds);
    const auto rest = static_cast<unsigned>(seconds % day_seconds);
    return {date_of(days), days, rest / 3600, rest / 60 % 60, rest % 60};
}
constexpr std::int64_t seconds_of(std::int32_t year, unsigned month, unsigned day, unsigned hour,
                                  unsigned minute, unsigned second) noexcept {
    return days_of(year, month, day) * day_seconds + hour * 3600 + minute * 60 + second;
}
constexpr bool real_date(std::int32_t year, unsigned month, unsigned day) noexcept {
    return day >= 1 && day <= month_days(year, month);
}

inline constexpr const char* month_names[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                              "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
inline constexpr const char* weekday_names[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};

}  // namespace meshable::clocks
