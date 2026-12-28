#pragma once
// Meeting points (v0.1.256): a place with a name that somebody tells others.
//
// One travels as a line everybody can read:
//     Meeting point Old mill: 41.87810, -87.62980
//     Meeting point Old mill: taken back
// Over MeshCore and Bluetooth it is just that message; on Meshtastic the node
// makes a waypoint of it and reads waypoints into it, so that the phone apps
// show it on their maps. Being messages, meeting points are announced, kept,
// counted as read and deleted like any other.
#include "geo.hpp"
#include <cstring>
#include <string_view>

namespace meshable::places {

struct Meeting {
    static constexpr std::size_t name_max = 20;
    char name[name_max + 1]{};
    Point at{};  // not valid(): taken back

    // Words of others go through here, too: only what every screen can show,
    // without the colon that ends a name.
    void call(std::string_view words) noexcept {
        std::memset(name, 0, sizeof name);
        std::size_t n = 0;
        for (const char given : words) {
            const auto c = static_cast<unsigned char>(given);
            const bool gap = c <= ' ' || c == ':';
            if (gap && (!n || name[n - 1] == ' ')) continue;
            if (n == name_max) break;
            name[n++] = gap ? ' ' : c < 127 ? given : '?';
        }
        if (n && name[n - 1] == ' ') name[n - 1] = 0;
    }
};

inline constexpr std::string_view meeting_words = "Meeting point", meeting_gone = "taken back";
inline constexpr std::size_t point_line_max = 36;
inline constexpr std::size_t meeting_line_max = 13 + 1 + Meeting::name_max + 2 + point_line_max;

inline void write_meeting(const Meeting& m, char* out, std::size_t size) noexcept {
    char at[point_line_max] = "taken back";
    if (m.at.valid()) point_words(m.at, at, sizeof at);
    (void)std::snprintf(out, size, "Meeting point%s%s: %s", *m.name ? " " : "", m.name, at);
}
// False: other words. Whoever wrote the line, nothing but a name and a place
// comes out of it.
inline bool read_meeting(std::string_view line, Meeting& out) noexcept {
    if (line.substr(0, meeting_words.size()) != meeting_words) return false;
    line.remove_prefix(meeting_words.size());
    const auto colon = line.find(": ");
    if (colon == line.npos || (colon && line[0] != ' ')) return false;
    Meeting m{};
    m.call(line.substr(0, colon));
    line.remove_prefix(colon + 2);
    if (line != meeting_gone) {
        char at[point_line_max]{};  // read_point wants an end
        line.copy(at, sizeof at - 1);
        if (!read_point(at, m.at)) return false;
    }
    out = m;
    return true;
}

}  // namespace meshable::places
