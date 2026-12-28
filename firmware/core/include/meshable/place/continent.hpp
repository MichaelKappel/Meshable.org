#pragma once
// Which continent somebody is on (v0.1.258), named as the maps of the website
// are. Only a suggestion for the first map, so the lines between continents are
// drawn with a ruler; the owner can choose another one.
#include "geo.hpp"

namespace meshable::places {

inline const char* continent_of(Point p) noexcept {
    const double lat = p.lat * 1e-7, lon = p.lon * 1e-7;
    if (lat < -60) return "Antarctica";
    if (lon < -26 || (lat > 60 && lon > 172)) {  // the Americas and what lies west of them
        if (lat < 16 && lon < -135) return "Oceania";
        if (lat > 12.6 || (lat > 7.2 && lon < -77.3)) return "North America";
        return "South America";
    }
    if (lon > 155 && lat < 20) return "Oceania";
    if ((lon > 112 && lat < -10.8) || (lon > 130.8 && lat < -0.5)) return "Oceania";
    // From Morocco to Egypt, and down the Red Sea.
    const double shore = lon < 0 ? 36 : lon < 11.5 ? 37.6 : lon < 25 ? 34 : 32.2;
    const double sea = lat > 30 ? 33.5 : lat > 12.6 ? 32.6 + (30 - lat) * 10.7 / 17.4 : 60;
    if (lat < shore && lon < sea) return "Africa";
    // The Aegean and the Bosporus, the Caucasus, the Ural.
    const double east = lat < 41 ? 26.6 : lat < 41.6 ? 29 : lat < 43.4 ? 40 : lat < 47 ? 48 : 60;
    if (lat > 34.6 && lon < east) return "Europe";
    return "Asia";
}
// From the region the radio is set to, by the number Meshtastic gives it.
// Null: it is not said where that is.
inline const char* continent_of_region(unsigned region) noexcept {
    switch (region) {
        case 1:
            return "North America";
        case 2:
        case 3:
        case 9:
        case 14:
        case 29:
        case 32:
            return "Europe";
        case 6:
        case 11:
        case 22:
            return "Oceania";
        case 26:
            return "South America";
        case 4:
        case 5:
        case 7:
        case 8:
        case 10:
        case 12:
        case 16:
        case 17:
        case 18:
        case 19:
        case 20:
        case 21:
        case 23:
        case 24:
        case 25:
            return "Asia";
        default:
            return nullptr;
    }
}

}  // namespace meshable::places
