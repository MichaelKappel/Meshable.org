#pragma once
// A piece of somebody's path in one line of text (v0.1.263), for a contact who
// may follow it: places with times, never a map. It goes whichever way messages
// go, over LoRa too, so it is as short as a line can be:
//
//     My path: A?CgvK...
//
// Behind the words the line is made as Google's "encoded polyline" is, which
// many programs know: numbers in pieces of five bits, written as the signs from
// '?' to '~'. In them stand a version, what is special about this piece, the
// number of the path, the battery, up to which moment the reader should have the
// path already, and then for each place how far it is from the one before, in
// hundred-thousandths of a degree (about a metre), and how many seconds later.
//
// Nobody is sent a whole path again and again (v0.1.264): what is told by itself
// is only what is new. Whoever misses something asks for all since a moment:
//
//     Path please: @?mwH
#include "geo.hpp"
#include <array>
#include <cstring>

namespace meshable::places {

struct PathPoint {
    Point at{};
    std::uint32_t when{};  // seconds since 1970; 0: not known
};

struct PathNote {
    static constexpr const char* words = "My path: ";
    // What every network carries, MeshCore as well.
    static constexpr std::size_t line_max = 160, points_max = 48;
    static constexpr std::uint32_t id_max = 0xfffff;
    std::uint32_t id{};     // of the path
    std::uint32_t after{};  // it goes on behind this moment; 0: it begins here
    std::uint32_t level{};  // of the battery: percent and one; 0: not told
    bool gap{};             // how they came here from the piece before is not known
    bool last{};            // the path ends here
    std::array<PathPoint, points_max> points{};
    std::size_t size{};
};
// "All of your path since then."
struct PathAsk {
    static constexpr const char* words = "Path please: ";
    static constexpr std::size_t line_max = 40;
    std::uint32_t id{};     // which one; 0: whatever there is
    std::uint32_t since{};  // 0: from its beginning
};

namespace path_text {
inline constexpr char zero = '?';
inline constexpr std::uint32_t version = 2, epoch = 1767225600;  // 2026-01-01
inline constexpr std::uint32_t with_gap = 1, with_end = 2;
constexpr std::uint32_t fold(std::int32_t v) noexcept {
    return static_cast<std::uint32_t>(v) << 1 ^ (v < 0 ? ~std::uint32_t{0} : 0);
}
constexpr std::int32_t unfold(std::uint32_t v) noexcept {
    return static_cast<std::int32_t>(v >> 1 ^ (v & 1 ? ~std::uint32_t{0} : 0));
}
constexpr std::int32_t e5(std::int32_t v) noexcept {
    return (v + (v < 0 ? -50 : 50)) / 100;
}
constexpr std::uint32_t moment(std::uint32_t when) noexcept {
    return when > epoch ? when - epoch : 0;
}
constexpr std::uint32_t when(std::uint32_t moment) noexcept {
    return moment && moment <= 0xffffffffu - epoch ? moment + epoch : 0;
}
// One number behind the others. False: there is no room for it.
inline bool put(char* line, std::size_t& size, std::size_t room, std::uint32_t v) noexcept {
    do {
        if (size == room) return false;
        line[size++] = static_cast<char>(zero + static_cast<int>((v & 31) | (v >> 5 ? 32 : 0)));
        v >>= 5;
    } while (v);
    line[size] = 0;
    return true;
}
inline bool take(const char*& t, std::uint32_t& v) noexcept {
    v = 0;
    for (unsigned shift = 0; shift < 35; shift += 5) {
        const int c = static_cast<unsigned char>(*t) - zero;
        if (c < 0 || c > 63 || (shift == 30 && (c & 31) > 3)) return false;
        ++t;
        v |= static_cast<std::uint32_t>(c & 31) << shift;
        if (c < 32) return true;
    }
    return false;
}
// Where the numbers begin behind these words, or null.
inline const char* behind(const char* line, const char* words) noexcept {
    const auto n = std::strlen(words);
    return std::strncmp(line, words, n) == 0 ? line + n : nullptr;
}
}  // namespace path_text

// Writes one piece, as many places as there is room for.
class PathWriter {
public:
    PathWriter(std::uint32_t id, std::uint32_t after, bool gap, std::uint32_t level = 0) noexcept {
        std::strcpy(line_, PathNote::words);
        size_ = std::strlen(line_);
        (void)put(path_text::version);
        marks_ = size_;
        (void)put(gap ? path_text::with_gap : 0);
        (void)put(id & PathNote::id_max);
        (void)put(level);
        when_ = path_text::moment(after);
        (void)put(when_);
    }
    // False: it is full, and nothing was added.
    bool add(const PathPoint& p) noexcept {
        using namespace path_text;
        const auto lat = e5(p.at.lat), lon = e5(p.at.lon);
        const auto now = moment(p.when);
        const auto from = size_;
        const bool ok = count_ < PathNote::points_max && put(fold(lat - lat_)) &&
                        put(fold(lon - lon_)) && put(now > when_ ? now - when_ : 0);
        if (!ok) {
            size_ = from;
            line_[size_] = 0;
            return false;
        }
        lat_ = lat;
        lon_ = lon;
        if (now > when_) when_ = now;
        ++count_;
        return true;
    }
    std::size_t count() const noexcept { return count_; }
    void end() noexcept {
        line_[marks_] = static_cast<char>(line_[marks_] + static_cast<int>(path_text::with_end));
    }
    const char* line() const noexcept { return line_; }

private:
    bool put(std::uint32_t v) noexcept {
        return path_text::put(line_, size_, PathNote::line_max, v);
    }
    char line_[PathNote::line_max + 1]{};
    std::size_t size_{}, marks_{}, count_{};
    std::int32_t lat_{}, lon_{};
    std::uint32_t when_{};
};

inline bool is_path_note(const char* line) noexcept {
    return path_text::behind(line, PathNote::words) != nullptr;
}
// False: other words, or not a whole piece. Nothing but places comes out of it.
inline bool read_path_note(const char* line, PathNote& out) noexcept {
    using namespace path_text;
    const char* t = behind(line, PathNote::words);
    if (!t) return false;
    std::uint32_t made = 0, marks = 0, now = 0;
    out = {};
    if (!take(t, made) || made != version || !take(t, marks) || marks > (with_gap | with_end) ||
        !take(t, out.id) || out.id > PathNote::id_max || !take(t, out.level) || out.level > 101 ||
        !take(t, now) || now > 0xffffffffu - epoch)
        return false;
    out.after = when(now);
    out.gap = marks & with_gap;
    out.last = marks & with_end;
    std::int64_t lat = 0, lon = 0;
    while (*t) {
        std::uint32_t a = 0, b = 0, later = 0;
        if (out.size == out.points.size() || !take(t, a) || !take(t, b) || !take(t, later))
            return false;
        lat += unfold(a);
        lon += unfold(b);
        if (lat < -9000000 || lat > 9000000 || lon < -18000000 || lon > 18000000 ||
            later > 0xffffffffu - epoch - now)
            return false;
        auto& p = out.points[out.size];
        p.at = {static_cast<std::int32_t>(lat * 100), static_cast<std::int32_t>(lon * 100)};
        now += later;
        p.when = when(now);
        if (!p.at.valid()) return false;
        ++out.size;
    }
    return out.size != 0;
}

inline void write_path_ask(const PathAsk& a, char (&line)[PathAsk::line_max + 1]) noexcept {
    std::strcpy(line, PathAsk::words);
    std::size_t size = std::strlen(line);
    for (const auto v : {std::uint32_t{1}, a.id & PathNote::id_max, path_text::moment(a.since)})
        (void)path_text::put(line, size, PathAsk::line_max, v);
}
inline bool read_path_ask(const char* line, PathAsk& out) noexcept {
    using namespace path_text;
    const char* t = behind(line, PathAsk::words);
    std::uint32_t made = 0, since = 0;
    out = {};
    if (!t || !take(t, made) || made != 1 || !take(t, out.id) || out.id > PathNote::id_max ||
        !take(t, since) || *t)
        return false;
    out.since = when(since);
    return true;
}

}  // namespace meshable::places
