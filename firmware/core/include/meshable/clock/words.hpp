#pragma once
// Times and days as they stand on the screen (v0.1.253).
#include "clock.hpp"
#include <cstdio>

namespace meshable::clocks {

// "19:35" or "7:35 PM".
inline void time_words(const Moment& m, bool hours24, char* out, std::size_t size) noexcept {
    if (hours24)
        (void)std::snprintf(out, size, "%u:%02u", m.hour, m.minute);
    else
        (void)std::snprintf(out, size, "%u:%02u %s", m.hour % 12 ? m.hour % 12 : 12, m.minute,
                            m.hour < 12 ? "AM" : "PM");
}
// "Sat 26 Dec", or "Sat Dec 26" for people with a 12-hour clock.
inline void date_words(const Date& d, bool hours24, char* out, std::size_t size) noexcept {
    const char* month = d.month >= 1 && d.month <= 12 ? month_names[d.month - 1] : "?";
    const char* day = weekday_names[d.weekday % 7];
    if (hours24)
        (void)std::snprintf(out, size, "%s %u %s", day, d.day, month);
    else
        (void)std::snprintf(out, size, "%s %s %u", day, month, d.day);
}
// A day as seen from `today`; the year only where it is another one.
inline void day_words(const Moment& m, const Moment& today, bool hours24, char* out,
                      std::size_t size) noexcept {
    if (m.days == today.days) {
        (void)std::snprintf(out, size, "Today");
    } else if (m.days + 1 == today.days) {
        (void)std::snprintf(out, size, "Yesterday");
    } else {
        char date[20];
        date_words(m.date, hours24, date, sizeof date);
        if (m.date.year == today.date.year)
            (void)std::snprintf(out, size, "%s", date);
        else
            (void)std::snprintf(out, size, "%.12s %u", date,
                                static_cast<unsigned>(m.date.year) % 10000u);
    }
}
// How long ago: "now", "5 min", "2 h", "3 days".
inline void age_words(std::uint64_t seconds, char* out, std::size_t size) noexcept {
    const auto minutes = static_cast<unsigned>(seconds / 60 < 1000000 ? seconds / 60 : 1000000);
    if (!minutes)
        (void)std::snprintf(out, size, "now");
    else if (minutes < 60)
        (void)std::snprintf(out, size, "%u min", minutes);
    else if (minutes < 48 * 60)
        (void)std::snprintf(out, size, "%u h", minutes / 60);
    else
        (void)std::snprintf(out, size, "%u days", minutes / (24 * 60));
}
// "UTC-6", "UTC+5:30": the offset in winter.
inline void offset_words(const Zone& z, char* out, std::size_t size) noexcept {
    const int m = z.minutes < 0 ? -z.minutes : z.minutes;
    const char sign = z.minutes < 0 ? '-' : '+';
    if (m % 60)
        (void)std::snprintf(out, size, "UTC%c%d:%02d", sign, m / 60, m % 60);
    else
        (void)std::snprintf(out, size, "UTC%c%d", sign, m / 60);
}
inline const char* source_words(Source s) noexcept {
    switch (s) {
        case Source::nearby:
            return "from a device nearby";
        case Source::typed:
            return "set by hand";
        case Source::computer:
            return "from your computer";
        case Source::satellites:
            return "from GPS";
        case Source::none:
            break;
    }
    return "not known yet";
}

}  // namespace meshable::clocks
