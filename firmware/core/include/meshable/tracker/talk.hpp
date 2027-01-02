#pragma once
// What a tracker and its owners say to each other (v0.1.264).
//
// A tracker such as the SenseCAP T1000-E has no screen: it is set up and asked
// by a Meshable device it is paired with. Both write lines of text, as a path
// does (place/path_note.hpp), so they go over Bluetooth and, sealed for the one
// they are for, over LoRa on both networks:
//
//     Tracker: @A?...
//
// Behind the words stand numbers: a version, what the line is, and what belongs
// to it. Whoever does not know a kind leaves it alone.
#include "../contacts/card.hpp"
#include "../place/path_note.hpp"
#include <algorithm>

namespace meshable::tracker {

enum class Kind : std::uint8_t {
    // From the owner.
    look = 1,    // how are you?
    set = 2,     // Profile
    name = 3,    // its letters
    list = 4,    // the routes, from this number on
    give = 5,    // Route::id: over Bluetooth, now; behind it the letters of its name
    call = 6,    // make yourself heard
    clear = 7,   // Route::id, or 0 for all of them
    leave = 8,   // I am no owner any more
    fence = 9,   // Fence (v0.1.265)
    seen = 10,   // News::number: somebody has read that it needs help
    alarm = 11,  // seconds to ring for, until it is found; 0: be quiet (v0.1.268)
    // From the tracker.
    state = 20,   // State
    routes = 21,  // Routes
    giving = 22,  // Route::id
    done = 23,    // the kind that was done
    sorry = 24,   // the kind that was not possible
    news = 25     // News: something its owners should know now (v0.1.265)
};

struct Line {
    static constexpr const char* words = "Tracker: ";
    static constexpr std::size_t line_max = 160, most = 64;
    static constexpr std::uint32_t version = 1;
    Kind kind{};
    std::array<std::uint32_t, most> v{};
    std::size_t size{};

    bool add(std::uint32_t n) noexcept {
        if (size == most) return false;
        v[size++] = n;
        return true;
    }
    // The number at `i`, or 0: a newer tracker may say more than an older one.
    std::uint32_t at(std::size_t i) const noexcept { return i < size ? v[i] : 0; }
};
using LineText = char[Line::line_max + 1];

// False: it does not fit.
inline bool write(const Line& l, LineText& out) noexcept {
    std::strcpy(out, Line::words);
    std::size_t n = std::strlen(out);
    bool ok = places::path_text::put(out, n, Line::line_max, Line::version) &&
              places::path_text::put(out, n, Line::line_max, static_cast<std::uint32_t>(l.kind));
    for (std::size_t i = 0; ok && i < l.size; ++i)
        ok = places::path_text::put(out, n, Line::line_max, l.v[i]);
    return ok;
}
inline bool read(const char* text, Line& out) noexcept {
    const char* t = places::path_text::behind(text, Line::words);
    std::uint32_t version = 0, kind = 0, n = 0;
    out = {};
    if (!t || !places::path_text::take(t, version) || version != Line::version ||
        !places::path_text::take(t, kind) || !kind || kind > 255)
        return false;
    out.kind = static_cast<Kind>(kind);
    while (*t)
        if (!places::path_text::take(t, n) || !out.add(n)) return false;
    return true;
}
inline Line line(Kind kind) noexcept {
    Line l{};
    l.kind = kind;
    return l;
}

constexpr std::uint32_t flag(bool on, std::uint32_t bit) noexcept {
    return on ? bit : 0;
}

// ---- what an owner sets ------------------------------------------------------------------
// What it is on (v0.1.265). It behaves by the settings beside it; this is for the
// words and signs its owners see.
enum class Use : std::uint8_t { none, pet, bike, bag, person };
inline constexpr std::size_t uses = 5;

struct Profile {
    // How often it sends its place, from once a minute to never (owner, 2027-01-01). It
    // writes one down every minute whatever this says. A version that does not know
    // `never` takes it for once an hour, the rarest it has.
    static constexpr std::uint32_t every_min = 60, never = 3600, hot_max = 60, away_bit = 512;
    static constexpr std::uint32_t oldest_min = 30;  // until v0.1.268
    std::uint32_t every_s{300};
    bool track{true};  // remembers and tells where it is
    bool sounds{true};
    bool relay{};         // passes on what others send; costs battery
    bool meshcore{};      // which of the two networks its radio uses
    bool saver{};         // satellites and LoRa only now and then: the battery lasts
    bool guard{};         // says so when somebody moves it
    std::uint32_t hot{};  // says so from this warmth on, in degrees Celsius; 0: not
    Use use{};
    bool away{};  // its owners want to know when it is out of reach (v0.1.268)
    contacts::RadioSettings radio{};
    bool sends() const noexcept { return every_s != never; }
    bool operator==(const Profile& o) const noexcept {
        return every_s == o.every_s && marks() == o.marks() && hot == o.hot && radio == o.radio;
    }
    std::uint32_t marks() const noexcept {
        return flag(track, 1) | flag(sounds, 2) | flag(relay, 4) | flag(meshcore, 8) |
               flag(saver, 16) | flag(guard, 32) | static_cast<std::uint32_t>(use) << 6 |
               flag(away, away_bit);
    }
    bool operator!=(const Profile& o) const noexcept { return !(*this == o); }
};
inline constexpr std::size_t profile_size = 10;
inline void put(Line& l, const Profile& p) noexcept {
    const auto& m = p.radio.meshtastic;
    const auto& c = p.radio.meshcore;
    for (const std::uint32_t n :
         {p.every_s, p.marks(), std::uint32_t{m.region}, std::uint32_t{m.preset},
          std::uint32_t{m.slot}, c.frequency_khz, c.bandwidth_hz, std::uint32_t{c.spreading_factor},
          std::uint32_t{c.coding_rate}, p.hot})
        (void)l.add(n);
}
// False: there is no such setting.
inline bool take(const Line& l, std::size_t at, Profile& out) noexcept {
    if (l.size < at + profile_size) return false;
    Profile p{};
    const auto n = [&](std::size_t i) noexcept { return l.v[at + i]; };
    const auto use = n(1) >> 6 & 7;
    if (n(0) < Profile::oldest_min || n(0) > Profile::never || use >= uses ||
        n(1) >= 2 * Profile::away_bit || n(2) > 255 || n(3) > 255 || n(4) > 65535 || n(7) > 255 ||
        n(8) > 255 || n(9) > Profile::hot_max)
        return false;
    p.every_s = std::max(n(0), Profile::every_min);
    p.track = n(1) & 1;
    p.sounds = n(1) & 2;
    p.relay = n(1) & 4;
    p.meshcore = n(1) & 8;
    p.saver = n(1) & 16;
    p.guard = n(1) & 32;
    p.use = static_cast<Use>(use);
    p.away = n(1) & Profile::away_bit;
    p.hot = n(9);
    p.radio.meshtastic.region = static_cast<std::uint8_t>(n(2));
    p.radio.meshtastic.preset = static_cast<std::uint8_t>(n(3));
    p.radio.meshtastic.slot = static_cast<std::uint16_t>(n(4));
    p.radio.meshcore.frequency_khz = n(5);
    p.radio.meshcore.bandwidth_hz = n(6);
    p.radio.meshcore.spreading_factor = static_cast<std::uint8_t>(n(7));
    p.radio.meshcore.coding_rate = static_cast<std::uint8_t>(n(8));
    if (!contacts::valid(p.radio)) return false;
    out = p;
    return true;
}

// Letters, one number each.
inline void put(Line& l, std::string_view text) noexcept {
    for (const char c : text)
        (void)l.add(static_cast<unsigned char>(c));
}
template <std::size_t N>
bool take(const Line& l, std::size_t at, char (&out)[N]) noexcept {
    std::size_t n = 0;
    for (std::size_t i = at; i < l.size; ++i) {
        if (l.v[i] < ' ' || l.v[i] > '~' || n + 1 == N) return false;
        out[n++] = static_cast<char>(l.v[i]);
    }
    out[n] = 0;
    return n != 0;
}

// A circle it should not leave without a word (v0.1.265).
struct Fence {
    static constexpr std::uint32_t least = 30, most = 5000;
    std::uint32_t radius{};  // metres; 0: there is none
    places::Point at{};
    bool operator==(const Fence& o) const noexcept { return radius == o.radius && at == o.at; }
};
// A place in two numbers, to about a metre.
inline void put(Line& l, places::Point at) noexcept {
    (void)l.add(places::path_text::fold(places::path_text::e5(at.lat)));
    (void)l.add(places::path_text::fold(places::path_text::e5(at.lon)));
}
inline places::Point point(const Line& l, std::size_t at) noexcept {
    const auto n = [&](std::size_t i) noexcept {
        const auto v = places::path_text::unfold(l.at(i));
        return v > -20000000 && v < 20000000 ? v * 100 : 2000000000;
    };
    const places::Point p{n(at), n(at + 1)};
    return l.size >= at + 2 && p.valid() ? p : places::Point{};
}
inline void put(Line& l, const Fence& f) noexcept {
    (void)l.add(f.radius);
    put(l, f.at);
}
inline bool take(const Line& l, std::size_t at, Fence& out) noexcept {
    const Fence f{l.at(at), point(l, at + 1)};
    if (f.radius && (f.radius < Fence::least || f.radius > Fence::most)) return false;
    out = f;
    return true;
}

// ---- what a tracker tells by itself (v0.1.265) ----------------------------------------------
enum class What : std::uint8_t {
    help = 1,  // its button was pressed five times
    here,      // pressed twice: all is well, this is where it is
    moved,     // it was left alone, and somebody moves it
    left,      // it is outside its circle
    back,      // it is in there again
    low,       // value: the battery, percent
    hot,       // value: degrees Celsius
    off,       // it is switched off; value: 1 when its battery is empty
    found      // it rang, and somebody pressed its button (v0.1.268)
};
struct News {
    std::uint32_t number{};  // each has its own: one that comes twice is told once
    What what{};
    std::uint32_t value{}, when{};
    places::Point at{};
    bool placed{};
};
inline Line line(const News& n) noexcept {
    auto l = line(Kind::news);
    for (const auto v :
         {n.number, static_cast<std::uint32_t>(n.what), n.value, places::path_text::moment(n.when)})
        (void)l.add(v);
    if (n.placed) put(l, n.at);
    return l;
}
inline bool take(const Line& l, News& out) noexcept {
    if (l.kind != Kind::news || l.size < 4 || !l.v[0] || !l.v[1] || l.v[1] > 255) return false;
    News n{l.v[0], static_cast<What>(l.v[1]), l.v[2], places::path_text::when(l.v[3]), {}, false};
    if (l.size >= 6) {
        n.at = point(l, 4);
        n.placed = n.at != places::Point{};
    }
    out = n;
    return true;
}

// ---- what a tracker tells of itself --------------------------------------------------------
struct State {
    Profile profile{};
    std::uint32_t level{};  // of the battery: percent and one; 0: not known
    bool charging{}, moving{};
    bool outside{};         // its circle
    bool rings{};           // its alarm is on (v0.1.268)
    bool lent{};            // no tracker, but a device that is used as one for now
    std::uint32_t warm{};   // degrees Celsius and 41; 0: not known
    std::uint32_t hours{};  // that the battery still lasts, and one; 0: not known
    Fence fence{};
    std::uint32_t fix_age_s{};  // since it last knew its place, and one; 0: never
    std::uint32_t satellites{};
    std::uint32_t routes{};
    std::uint32_t used{};  // of the room for routes, percent
    std::uint32_t patch{};
    contacts::Name name{};
};
inline Line line(const State& s) noexcept {
    auto l = line(Kind::state);
    put(l, s.profile);
    for (const std::uint32_t n :
         {s.level,
          flag(s.charging, 1) | flag(s.moving, 2) | flag(s.outside, 4) | flag(s.rings, 8) |
              flag(s.lent, 16),
          s.fix_age_s, s.satellites, s.routes, s.used, s.patch, s.warm, s.hours})
        (void)l.add(n);
    put(l, s.fence);
    put(l, s.name.view());
    return l;
}
inline bool take(const Line& l, State& out) noexcept {
    State s{};
    if (l.kind != Kind::state || !take(l, 0, s.profile)) return false;
    const auto n = [&](std::size_t i) noexcept { return l.at(profile_size + i); };
    s.level = n(0) <= 101 ? n(0) : 0;
    s.charging = n(1) & 1;
    s.moving = n(1) & 2;
    s.fix_age_s = n(2);
    s.satellites = n(3) < 100 ? n(3) : 0;
    s.routes = n(4);
    s.used = n(5) <= 100 ? n(5) : 100;
    s.outside = n(1) & 4;
    s.rings = n(1) & 8;
    s.lent = n(1) & 16;
    s.patch = n(6);
    s.warm = n(7) <= 141 ? n(7) : 0;
    s.hours = n(8);
    if (!take(l, profile_size + 9, s.fence)) return false;
    char name[contacts::name_max + 1];
    if (take(l, profile_size + 12, name)) (void)s.name.assign(name);
    out = s;
    return true;
}

struct Route {
    std::uint32_t id{};  // the moment it began, seconds since 1970
    std::uint32_t seconds{}, metres{}, places{};
};
// Some of its routes, the newest first.
struct Routes {
    static constexpr std::size_t most = 8;
    std::uint32_t all{}, from{};
    std::array<Route, most> at{};
    std::size_t size{};
};
// Four of them fit into a line; `size` is then what went in.
inline Line line(Routes& r) noexcept {
    auto l = line(Kind::routes);
    (void)l.add(r.all);
    (void)l.add(r.from);
    std::size_t n = 0;
    // A moment takes 6 signs, the others up to 4 each: 18 for one route.
    for (; n < r.size && n < 7; ++n)
        for (const auto v : {places::path_text::moment(r.at[n].id), r.at[n].seconds, r.at[n].metres,
                             r.at[n].places})
            (void)l.add(v);
    r.size = n;
    return l;
}
inline bool take(const Line& l, Routes& out) noexcept {
    if (l.kind != Kind::routes || l.size < 2 || (l.size - 2) % 4) return false;
    Routes r{};
    r.all = l.v[0];
    r.from = l.v[1];
    for (std::size_t i = 2; i < l.size && r.size < Routes::most; i += 4)
        r.at[r.size++] = {places::path_text::when(l.v[i]), l.v[i + 1], l.v[i + 2], l.v[i + 3]};
    out = r;
    return true;
}

}  // namespace meshable::tracker
