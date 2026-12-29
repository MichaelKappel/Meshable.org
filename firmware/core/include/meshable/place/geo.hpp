#pragma once
// Places on the Earth (v0.1.255): one point, how far and which way another one
// is, how to make a point coarse on purpose, and the words for all that.
// Coordinates are kept as the networks send them, in ten-millionths of a
// degree, and only computed with as doubles: a float is a metre off.
#include "meshable/base/text.hpp"
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace meshable::places {

struct Point {
    std::int32_t lat{}, lon{};  // 1e-7 degrees, north and east positive
    constexpr bool operator==(const Point& o) const noexcept {
        return lat == o.lat && lon == o.lon;
    }
    constexpr bool operator!=(const Point& o) const noexcept { return !(*this == o); }
    // 0,0 is what broken senders write, and open sea.
    constexpr bool valid() const noexcept {
        return lat >= -900000000 && lat <= 900000000 && lon >= -1800000000 && lon <= 1800000000 &&
               (lat || lon);
    }
};

// From millionths of a degree, as MeshCore writes them; not valid() if it is no
// place.
inline constexpr Point from_e6(std::int32_t lat, std::int32_t lon) noexcept {
    const Point p{lat >= -90000000 && lat <= 90000000 ? lat * 10 : 0,
                  lon >= -180000000 && lon <= 180000000 ? lon * 10 : 0};
    return p.lat == 0 && lat != 0 ? Point{} : p.lon == 0 && lon != 0 ? Point{} : p;
}

inline constexpr double pi = 3.14159265358979323846, to_radians = pi / 180.0 * 1e-7,
                        earth_m = 6371008.8;

// Along the surface, in metres (haversine: exact enough at any distance).
inline double distance(Point a, Point b) noexcept {
    const double la = a.lat * to_radians, lb = b.lat * to_radians;
    const double s = std::sin((lb - la) / 2),
                 t = std::sin((static_cast<double>(b.lon) - a.lon) * to_radians / 2);
    const double h = s * s + std::cos(la) * std::cos(lb) * t * t;
    return 2 * earth_m * std::atan2(std::sqrt(h), std::sqrt(h > 1 ? 0 : 1 - h));
}
// The way from a to b, in whole degrees from north over east, 0 to 359.
inline unsigned bearing(Point a, Point b) noexcept {
    const double la = a.lat * to_radians, lb = b.lat * to_radians,
                 d = (static_cast<double>(b.lon) - a.lon) * to_radians;
    const double at =
        std::atan2(std::sin(d) * std::cos(lb),
                   std::cos(la) * std::sin(lb) - std::sin(la) * std::cos(lb) * std::cos(d));
    return static_cast<unsigned>(std::lround(at * 180 / pi + 360)) % 360;
}
// So many metres further north and east; for short ways.
inline Point moved(Point p, double north, double east) noexcept {
    constexpr double each = earth_m * to_radians;  // metres in 1e-7 degrees
    const double round = std::max(std::cos(p.lat * to_radians), 0.01);
    const double lat = std::max(-9e8, std::min(9e8, p.lat + north / each));
    double lon = p.lon + east / each / round;
    lon += lon > 1.8e9 ? -3.6e9 : lon < -1.8e9 ? 3.6e9 : 0;
    return {static_cast<std::int32_t>(std::lround(lat)),
            static_cast<std::int32_t>(std::lround(lon))};
}
// "north-east", and "NE" where room is short.
inline const char* direction(unsigned degrees) noexcept {
    constexpr const char* names[] = {"north", "north-east", "east", "south-east",
                                     "south", "south-west", "west", "north-west"};
    return names[(degrees % 360 * 2 + 45) / 90 % 8];
}
inline const char* short_direction(unsigned degrees) noexcept {
    constexpr const char* names[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    return names[(degrees % 360 * 2 + 45) / 90 % 8];
}
// Seen from somebody who walks towards `course`.
inline const char* side(unsigned bearing, unsigned course) noexcept {
    constexpr const char* names[] = {"straight ahead", "to your right", "behind you",
                                     "to your left"};
    return names[((bearing + 720 - course % 360) % 360 + 45) / 90 % 4];
}

// ---- coarse on purpose -------------------------------------------------------
// Meshtastic's way (PositionPrecision.cpp): only the first `bits` of each
// coordinate, then the middle of the box they leave. 32: as it is.
inline std::int32_t coarse(std::int32_t v, unsigned bits) noexcept {
    if (!bits || bits >= 32) return v;
    const auto kept = static_cast<std::uint32_t>(v) & (0xffffffffu << (32 - bits));
    return static_cast<std::int32_t>(kept + (1u << (31 - bits)));
}
inline Point coarse(Point p, unsigned bits) noexcept {
    return {coarse(p.lat, bits), coarse(p.lon, bits)};
}
// How far off the middle of that box can be, north to south, in metres.
inline std::uint32_t about_m(unsigned bits) noexcept {
    if (!bits || bits >= 32) return 0;
    return static_cast<std::uint32_t>(std::lround((1u << (31 - bits)) * to_radians * earth_m));
}

// ---- words -------------------------------------------------------------------
// "85 m", "1.2 km", "340 km"; in the United States "280 ft", "0.7 mi".
inline void distance_words(double m, bool miles, char* out, std::size_t size) noexcept {
    if (!(m >= 0)) m = 0;
    const double small = miles ? m * 3.28084 : m, big = miles ? m / 1609.344 : m / 1000;
    if (small < (miles ? 1000 : 995))
        (void)std::snprintf(
            out, size, "%d %s",
            static_cast<int>(small < 100 ? std::lround(small) : std::lround(small / 10) * 10),
            miles ? "ft" : "m");
    else if (big < 9.95)
        (void)std::snprintf(out, size, "%.1f %s", big, miles ? "mi" : "km");
    else
        (void)std::snprintf(out, size, "%d %s", static_cast<int>(std::lround(big)),
                            miles ? "mi" : "km");
}
// "41.87810, -87.62980": what every map on a phone or computer understands.
// Five places are about a metre.
inline void point_words(Point p, char* out, std::size_t size) noexcept {
    const auto part = [](std::int32_t v, char* to, std::size_t n) noexcept {
        const auto a =
            (static_cast<std::uint32_t>(v < 0 ? -static_cast<std::int64_t>(v) : v) + 50) /
            100;  // 1e-5 degrees
        (void)std::snprintf(to, n, "%s%u.%05u", v < 0 && a ? "-" : "",
                            static_cast<unsigned>(a / 100000), static_cast<unsigned>(a % 100000));
    };
    char lat[16], lon[16];
    part(p.lat, lat, sizeof lat);
    part(p.lon, lon, sizeof lon);
    (void)std::snprintf(out, size, "%s, %s", lat, lon);
}
// Reads "-89.4012345" at `t` as ten-millionths of a degree. How many places it
// had behind the point, at most seven; -1: no number, or more than `limit`.
inline int read_degrees(const char*& t, std::int32_t limit, std::int32_t& out) noexcept {
    const bool minus = *t == '-';
    if (minus) ++t;
    std::int64_t v = 0;
    int before = 0, after = 0;
    for (; base::is_digit(*t) && before < 4; ++t, ++before)
        v = v * 10 + (*t - '0');
    if (!before || before > 3) return -1;
    if (*t == '.')
        for (++t; base::is_digit(*t); ++t)
            if (after < 7) {
                v = v * 10 + (*t - '0');
                ++after;
            }
    for (int i = after; i < 7; ++i)
        v *= 10;
    if (v > limit) return -1;
    out = static_cast<std::int32_t>(minus ? -v : v);
    return after;
}
// Reads such a pair back, wherever it starts in `text`. False: none there.
inline bool read_point(const char* text, Point& out) noexcept {
    const auto number = [](const char*& t, std::int32_t limit, std::int32_t& v) noexcept {
        return read_degrees(t, limit, v) >= 3;  // "1.2, 3.4" is not a place
    };
    for (const char* t = text; t && *t; ++t) {
        const bool starts =
            (*t == '-' || base::is_digit(*t)) && (t == text || t[-1] == ' ' || t[-1] == '\n' ||
                                                  t[-1] == ':' || t[-1] == '(' || t[-1] == '=');
        if (!starts) continue;
        const char* at = t;
        Point p{};
        if (!number(at, 900000000, p.lat)) continue;
        if (*at != ',') continue;
        ++at;
        while (*at == ' ')
            ++at;
        if (number(at, 1800000000, p.lon) && p.valid()) {
            out = p;
            return true;
        }
    }
    return false;
}

}  // namespace meshable::places
