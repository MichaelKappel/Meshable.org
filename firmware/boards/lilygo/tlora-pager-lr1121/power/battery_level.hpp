#pragma once
// What percentage the UI shows, and how much to trust it.
//
// A BQ27220 provisioned for the real 1500 mAh cell reports a coulomb-counted
// state of charge. If provisioning has not succeeded, its SOC is computed
// against a 3000 mAh model and is misleading, so Meshable shows a
// voltage-based estimate instead and marks it with "~". The open-circuit
// curve matches Meshtastic's default single-cell Li-Po table (OCV_ARRAY).
// A voltage estimate reads high while charging; the marker says so.
#include "fuel_gauge.hpp"

#include <array>
#include <cstdint>

namespace meshable::pager_battery {

enum class Source : std::uint8_t { gauge, voltage_estimate };

struct Level {
    std::uint8_t percent{};
    Source source{Source::gauge};
    constexpr bool estimated() const noexcept { return source == Source::voltage_estimate; }
};

// Millivolts at 100, 90, ... 0 percent.
inline constexpr std::array<std::uint16_t, 11> ocv_mv{4190, 4050, 3990, 3890, 3800, 3720,
                                                      3630, 3530, 3420, 3300, 3100};

constexpr std::uint8_t percent_from_voltage(std::uint16_t millivolts) noexcept {
    if (millivolts >= ocv_mv.front()) return 100;
    if (millivolts <= ocv_mv.back()) return 0;
    for (std::size_t i = 1; i < ocv_mv.size(); ++i) {
        if (millivolts < ocv_mv[i]) continue;
        const unsigned hi = ocv_mv[i - 1], lo = ocv_mv[i];
        const unsigned top = 100U - 10U * static_cast<unsigned>(i - 1);
        // Linear within the 10 % band, rounded to nearest.
        const unsigned within = ((millivolts - lo) * 10U + (hi - lo) / 2U) / (hi - lo);
        return static_cast<std::uint8_t>(top - 10U + within);
    }
    return 0;
}

constexpr Level level(const pager_gauge::Snapshot& s,
                      std::uint16_t cell_mah = pager_gauge::pager_capacity_mah) noexcept {
    if (s.capacity_matches(cell_mah)) return {s.percent, Source::gauge};
    return {percent_from_voltage(s.millivolts), Source::voltage_estimate};
}

static_assert(percent_from_voltage(4300) == 100);
static_assert(percent_from_voltage(4190) == 100);
static_assert(percent_from_voltage(3800) == 60);
static_assert(percent_from_voltage(3100) == 0);
static_assert(percent_from_voltage(2900) == 0);
static_assert(percent_from_voltage(3845) == 65);

}  // namespace meshable::pager_battery
