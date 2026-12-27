#pragma once
// Time zones (v0.1.253): the offset from UTC and one of four summer time
// rules. That is enough for nearly everybody, fits into three bytes and needs
// no database on the device. Where a country changes its rules, the installer
// page brings the right ones from the computer, or the user picks another row.
// tools/check_zones.py compares the list with the public time zone database.
#include "calendar.hpp"
#include <cstddef>

namespace meshable::clocks {

enum class Summer : std::uint8_t {
    none,
    america,      // second Sunday in March to first Sunday in November, at 2:00
    europe,       // last Sunday in March to last Sunday in October, 01:00 UTC
    australia,    // first Sunday in October to first Sunday in April
    new_zealand,  // last Sunday in September to first Sunday in April
};
inline constexpr auto last_summer = Summer::new_zealand;

struct Zone {
    std::int16_t minutes{};  // east of UTC in winter
    Summer summer{};
    constexpr bool valid() const noexcept {
        return minutes >= -12 * 60 && minutes <= 14 * 60 && summer <= last_summer;
    }
    constexpr bool operator==(const Zone& z) const noexcept {
        return minutes == z.minutes && summer == z.summer;
    }
};

namespace detail {
// The nth Sunday of a month as a day number; n = 0 means the last one.
constexpr std::int32_t sunday(std::int32_t year, unsigned month, unsigned n) noexcept {
    if (n) {
        const auto first = days_of(year, month, 1);
        return first + (7 - (first + 4) % 7) % 7 + static_cast<std::int32_t>(n - 1) * 7;
    }
    const auto last = days_of(year, month, month_days(year, month));
    return last - (last + 4) % 7;
}
}  // namespace detail

// Whether summer time is on at this moment, given in UTC.
constexpr bool summer_time(const Zone& zone, std::int64_t utc) noexcept {
    const std::int64_t winter = utc + zone.minutes * 60;  // local time without summer time
    const std::int32_t year = moment_of(winter < 0 ? 0 : winter).date.year;
    constexpr std::int64_t two = 2 * 3600, one = 3600;
    using detail::sunday;
    switch (zone.summer) {
        case Summer::none:
            break;
        case Summer::america:  // ends at 2:00 summer time, which is 1:00
            return winter >= sunday(year, 3, 2) * day_seconds + two &&
                   winter < sunday(year, 11, 1) * day_seconds + one;
        case Summer::europe: {  // everywhere at the same moment
            const std::int32_t y = moment_of(utc < 0 ? 0 : utc).date.year;
            return utc >= sunday(y, 3, 0) * day_seconds + one &&
                   utc < sunday(y, 10, 0) * day_seconds + one;
        }
        case Summer::australia:  // ends at 3:00 summer time, which is 2:00
            return winter < sunday(year, 4, 1) * day_seconds + two ||
                   winter >= sunday(year, 10, 1) * day_seconds + two;
        case Summer::new_zealand:
            return winter < sunday(year, 4, 1) * day_seconds + two ||
                   winter >= sunday(year, 9, 0) * day_seconds + two;
    }
    return false;
}
constexpr std::int64_t local_seconds(const Zone& zone, std::int64_t utc) noexcept {
    return utc + (zone.minutes + (summer_time(zone, utc) ? 60 : 0)) * 60;
}
constexpr Moment local(const Zone& zone, std::int64_t utc) noexcept {
    return moment_of(local_seconds(zone, utc));
}
// The other way: the hour that a clock shows twice in autumn is taken as the
// first of the two.
constexpr std::int64_t utc_of(const Zone& zone, std::int64_t local_time) noexcept {
    const std::int64_t summer = local_time - (zone.minutes + 60) * 60;
    return summer_time(zone, summer) ? summer : local_time - zone.minutes * 60;
}

// A row to pick from: cities people know, from west to east. Their names in the
// time zone database, for the check, are in firmware/tests/zone_cities.hpp.
struct Place {
    const char* name;
    Zone zone;
};
inline constexpr Place places[] = {
    {"Honolulu", {-600, Summer::none}},
    {"Anchorage", {-540, Summer::america}},
    {"Los Angeles, Seattle", {-480, Summer::america}},
    {"Phoenix, Vancouver", {-420, Summer::none}},
    {"Denver", {-420, Summer::america}},
    {"Mexico C., Edmonton", {-360, Summer::none}},
    {"Chicago, Dallas", {-360, Summer::america}},
    {"Winnipeg, Lima", {-300, Summer::none}},
    {"New York, Toronto", {-300, Summer::america}},
    {"San Juan, Caracas", {-240, Summer::none}},
    {"Halifax", {-240, Summer::america}},
    {"St. John's", {-210, Summer::america}},
    {"Sao Paulo, B. Aires", {-180, Summer::none}},
    {"Praia", {-60, Summer::none}},
    {"Azores", {-60, Summer::europe}},
    {"UTC, Accra", {0, Summer::none}},
    {"London, Lisbon", {0, Summer::europe}},
    {"Lagos, Algiers", {60, Summer::none}},
    {"Berlin, Paris", {60, Summer::europe}},
    {"Johannesburg", {120, Summer::none}},
    {"Athens, Kyiv", {120, Summer::europe}},
    {"Moscow, Istanbul", {180, Summer::none}},
    {"Tehran", {210, Summer::none}},
    {"Dubai, Tbilisi", {240, Summer::none}},
    {"Kabul", {270, Summer::none}},
    {"Karachi, Astana", {300, Summer::none}},
    {"Delhi, Mumbai", {330, Summer::none}},
    {"Kathmandu", {345, Summer::none}},
    {"Dhaka", {360, Summer::none}},
    {"Yangon", {390, Summer::none}},
    {"Bangkok, Jakarta", {420, Summer::none}},
    {"Singapore, Beijing", {480, Summer::none}},
    {"Tokyo, Seoul", {540, Summer::none}},
    {"Darwin", {570, Summer::none}},
    {"Adelaide", {570, Summer::australia}},
    {"Brisbane", {600, Summer::none}},
    {"Sydney, Melbourne", {600, Summer::australia}},
    {"Noumea", {660, Summer::none}},
    {"Auckland", {720, Summer::new_zealand}},
    {"Fiji", {720, Summer::none}},
    {"Tonga, Samoa", {780, Summer::none}},
};
inline constexpr std::size_t place_count = sizeof places / sizeof places[0];

// Where the list opens for a LoRa region (Meshtastic's number for it), so that
// the right row is near; the user picks by the time that stands beside it.
constexpr std::size_t place_near(std::uint8_t region) noexcept {
    Zone zone{};
    switch (region) {
        case 1:  // USA, Canada, Mexico: the middle of the country
            zone = {-360, Summer::america};
            break;
        case 2:
        case 3:
        case 29:
        case 32:  // Europe
            zone = {60, Summer::europe};
            break;
        case 14:  // Ukraine
            zone = {120, Summer::europe};
            break;
        case 9:  // Russia
            zone = {180, Summer::none};
            break;
        case 23:
        case 24:  // Kazakhstan
            zone = {300, Summer::none};
            break;
        case 10:  // India
            zone = {330, Summer::none};
            break;
        case 25:  // Nepal
            zone = {345, Summer::none};
            break;
        case 12:  // Thailand
            zone = {420, Summer::none};
            break;
        case 4:
        case 8:
        case 16:
        case 17:
        case 18:
        case 19:
        case 20:
        case 21:  // China, Taiwan, Malaysia, Singapore, Philippines
            zone = {480, Summer::none};
            break;
        case 5:
        case 7:  // Japan, South Korea
            zone = {540, Summer::none};
            break;
        case 6:
        case 22:  // Australia
            zone = {600, Summer::australia};
            break;
        case 11:  // New Zealand
            zone = {720, Summer::new_zealand};
            break;
        case 26:  // Brazil
            zone = {-180, Summer::none};
            break;
        default:
            break;
    }
    for (std::size_t i = 0; i < place_count; ++i)
        if (places[i].zone == zone) return i;
    return 0;
}

// Its row in the list, or place_count for a zone of its own.
constexpr std::size_t place_of(const Zone& zone) noexcept {
    for (std::size_t i = 0; i < place_count; ++i)
        if (places[i].zone == zone) return i;
    return place_count;
}

}  // namespace meshable::clocks
