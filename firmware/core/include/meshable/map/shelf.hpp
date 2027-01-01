#pragma once
// The maps on a card as things to pass on (v0.1.258), and the names they get
// on the way. A name from outside never becomes a path as it is.
#include "meshable/base/text.hpp"
#include "archive.hpp"
#include <array>
#include <cstdio>
#include <cstring>

namespace meshable::map {

struct Item {
    char path[path_max]{};
    std::uint32_t bytes{};
    Archive::About about{};
    char as[41]{};  // what it is called on the way, if not as its file
};
// About 3 KB since v0.1.259: never on the stack of a device's task.
struct Shelf {
    static constexpr std::size_t capacity = 24;
    std::array<Item, capacity> at{};
    std::size_t size{};
};

inline constexpr std::size_t title_max = 40;
using Title = std::array<char, title_max + 1>;

using base::lower;
using base::same_words;
inline bool ends_so(const char* name, const char* end) noexcept {
    const auto n = std::strlen(name), m = std::strlen(end);
    return n >= m && same_words(name + (n - m), end);
}

// A file name made harmless: letters, digits and a few signs, no way out of
// its folder, not hidden, without its ending. `web`: %20 stands for a blank.
inline Title harmless(const char* in, bool web = false) noexcept {
    using base::hex_digit;
    char all[file_name_max * 3 + 1];
    std::size_t n = 0;
    for (; *in && n + 1 < sizeof all; ++in) {
        char c = *in;
        if (web && c == '%' && hex_digit(in[1]) >= 0 && hex_digit(in[2]) >= 0) {
            c = static_cast<char>(hex_digit(in[1]) * 16 + hex_digit(in[2]));
            in += 2;
        }
        const bool plain = base::is_word(c) || (c && std::strchr("-_()+,", c));
        if (!plain && c != ' ' && c != '.') c = '_';
        if (!n && (c == ' ' || c == '.')) continue;
        all[n++] = c;
    }
    all[n] = 0;
    if (ends_so(all, maps_end)) n -= std::strlen(maps_end);
    n = n < title_max ? n : title_max;
    while (n && (all[n - 1] == ' ' || all[n - 1] == '.'))
        --n;
    all[n] = 0;
    Title out{};
    (void)std::snprintf(out.data(), out.size(), "%.*s", static_cast<int>(title_max),
                        n ? all : "Map");
    return out;
}
// The name of a route keeps its ending: that is how one is known on the way.
inline bool is_route(const char* name) noexcept {
    return ends_so(name, ways_end);
}
inline Title route_title(const char* name, bool web = false) noexcept {
    const auto end = std::strlen(ways_end);
    auto t = harmless(name, web);
    auto n = std::strlen(t.data());
    if (is_route(t.data())) n -= end;
    n = n < title_max - end ? n : title_max - end;
    (void)std::snprintf(t.data() + n, t.size() - n, "%s", ways_end);
    return t;
}
// Of a map or of a route, as its ending says.
inline Title name_for(const char* name, bool web = false) noexcept {
    return is_route(name) ? route_title(name, web) : harmless(name, web);
}
inline Title title_of(const char* path) noexcept {
    const char* slash = std::strrchr(path, '/');
    return name_for(slash ? slash + 1 : path);
}
inline Title title_of(const Item& m) noexcept {
    if (!*m.as) return title_of(m.path);
    return is_route(m.path) ? route_title(m.as) : harmless(m.as);
}
// Where one of this name goes; `number` from 2 on when there is one already.
inline void place_for(const Title& name, unsigned number, char (&out)[path_max]) noexcept {
    const bool route = is_route(name.data());
    const int n = static_cast<int>(std::strlen(name.data()) - (route ? std::strlen(ways_end) : 0));
    char more[8] = "";
    if (number >= 2) (void)std::snprintf(more, sizeof more, " %u", number % 1000);
    (void)std::snprintf(out, sizeof out, "%s/%.*s%s%s", route ? ways_folder : maps_folder, n,
                        name.data(), more, route ? ways_end : maps_end);
}
// What the shelf has under this name; null: nothing.
inline const Item* find(const Shelf& s, const Title& name) noexcept {
    for (std::size_t i = 0; i < s.size; ++i)
        if (same_words(title_of(s.at[i]).data(), name.data())) return &s.at[i];
    return nullptr;
}

enum class Trouble : std::uint8_t {
    none,
    no_card,
    no_room,
    no_memory,
    card_error,  // it could not be written or read
    lost,        // the other device went away
    refused,     // it did not give what was asked for
    unsuited,    // no map this device can show
    there_already
};

// The file that is open is a route: its first words say so.
inline bool holds_route(Files& f) noexcept {
    char head[513]{};
    const auto n = f.size() < sizeof head - 1 ? f.size() : sizeof head - 1;
    return n && f.read(0, head, n) && std::strstr(head, "<gpx") != nullptr;
}
// The part is whole and what it should be: it gets its name, the next free one
// if need be.
inline Trouble settle(Files& f, const Title& name, std::uint32_t bytes) noexcept {
    if (!f.end_part()) return Trouble::card_error;
    Archive a{};
    const bool open = f.open(part_file), whole = open && f.size() == bytes,
               good = whole && (is_route(name.data())
                                    ? holds_route(f)
                                    : a.begin(f) && a.about().kind != Archive::Kind::other);
    f.close();
    if (!whole || !good) {
        f.drop_part();
        return whole ? Trouble::unsuited : Trouble::card_error;
    }
    char path[path_max];
    for (unsigned number = 1; number < 100; ++number) {
        place_for(name, number, path);
        if (f.name_part(path)) return Trouble::none;
        const bool taken = f.open(path);
        f.close();
        if (!taken) break;
    }
    f.drop_part();
    return Trouble::card_error;
}

}  // namespace meshable::map
