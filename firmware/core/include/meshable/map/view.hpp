#pragma once
// Where a place is on the web's map projection (v0.1.255; a file of its own
// since v0.1.260, for the way somebody walked).
#include "../place/geo.hpp"
#include <algorithm>
#include <cstdint>

namespace meshable::map {

inline constexpr unsigned zoom_max = 18;
inline constexpr std::size_t tile_px = 256;

// What is in the middle of the picture, in pixels of the whole map at `zoom`.
struct View {
    std::uint8_t zoom{};
    std::int32_t x{}, y{};
    bool operator==(const View& o) const noexcept { return zoom == o.zoom && x == o.x && y == o.y; }
    bool operator!=(const View& o) const noexcept { return !(*this == o); }
};
constexpr std::int32_t side_px(unsigned zoom) noexcept {
    return static_cast<std::int32_t>(tile_px << zoom);
}
// A place on the web's map projection, which ends at 85 degrees north and
// south, as parts of the whole: the slow half of the arithmetic.
struct Spot {
    std::uint32_t x{}, y{};
};
inline Spot spot_of(places::Point p) noexcept {
    const double limit = 85.0511, whole = 4294967296.0;
    double lat = p.lat * 1e-7;
    lat = lat > limit ? limit : lat < -limit ? -limit : lat;
    const double s = std::sin(lat * places::pi / 180);
    const auto in = [whole](double v) noexcept {
        v *= whole;
        return static_cast<std::uint32_t>(v < 0 ? 0 : v >= whole ? whole - 1 : v);
    };
    return {in((p.lon * 1e-7 + 180) / 360),
            in(0.5 - std::log((1 + s) / (1 - s)) / (4 * places::pi))};
}
inline View view_of(Spot s, unsigned zoom) noexcept {
    const auto side = static_cast<std::uint64_t>(side_px(zoom));
    return {static_cast<std::uint8_t>(zoom), static_cast<std::int32_t>(s.x * side >> 32),
            static_cast<std::int32_t>(s.y * side >> 32)};
}
inline View view_of(places::Point p, unsigned zoom) noexcept {
    return view_of(spot_of(p), zoom);
}
inline places::Point point_of(const View& v) noexcept {
    const double side = side_px(v.zoom);
    const double lon = v.x / side * 360 - 180,
                 lat =
                     std::atan(std::exp(places::pi * (1 - 2 * v.y / side))) * 360 / places::pi - 90;
    return {static_cast<std::int32_t>(std::lround(lat * 1e7)),
            static_cast<std::int32_t>(std::lround(lon * 1e7))};
}
inline double metres_per_px(const View& v) noexcept {
    const double side = side_px(v.zoom), e = std::exp(places::pi * (1 - 2 * v.y / side));
    return 4 * places::pi * places::earth_m / side / (e + 1 / e);
}

}  // namespace meshable::map
