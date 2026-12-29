#pragma once
// Reads the street data of a map (v0.1.259): vector tiles as the Mapbox Vector
// Tile specification 2.1 lays them out, a kind of protocol buffer. Nothing is
// copied; everything points into the unpacked tile.
//
// Such data comes from a card or from the internet, so every length is checked
// against what is there: a damaged tile ends early, never beyond the memory.
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace meshable::map {

// A run of bytes that is read from the front.
class ByteRun {
public:
    ByteRun() = default;
    ByteRun(const std::uint8_t* p, const std::uint8_t* end) noexcept : p_(p), end_(end) {}

    bool more() const noexcept { return p_ < end_; }
    std::size_t left() const noexcept { return static_cast<std::size_t>(end_ - p_); }
    const std::uint8_t* here() const noexcept { return p_; }
    // Seven bits a byte, the lowest first. What is beyond 32 bits is dropped.
    std::uint32_t number() noexcept {
        if (left() > 1) {
            const std::uint32_t a = p_[0], b = p_[1];
            if (a < 128) return ++p_, a;
            if (b < 128) return p_ += 2, (a & 127) | b << 7;
        }
        return long_number();
    }
    std::int32_t signed_number() noexcept {
        const auto v = number();
        return static_cast<std::int32_t>(v >> 1 ^ (0u - (v & 1)));
    }

    // The next field. Its bytes, if it has some, are `body`; else its number.
    // False at the end.
    bool field(std::uint32_t& id, std::uint32_t& value, ByteRun& body) noexcept {
        if (!more()) return false;
        const auto key = number();
        id = key >> 3;
        value = 0;
        body = {};
        std::size_t n = 0;
        switch (key & 7) {
            case 0:
                value = number();
                return true;
            case 1:
                n = 8;
                break;
            case 2:
                n = number();
                break;
            case 5:
                n = 4;
                break;
            default:
                p_ = end_;
                return false;
        }
        if (n > left()) {
            p_ = end_;
            return false;
        }
        body = {p_, p_ + n};
        p_ += n;
        return true;
    }
    bool is(std::string_view word) const noexcept {
        return word.size() == left() && std::memcmp(p_, word.data(), word.size()) == 0;
    }

private:
    std::uint32_t long_number() noexcept {
        std::uint32_t v = 0;
        for (unsigned shift = 0; p_ < end_; shift += 7) {
            const std::uint32_t b = *p_++;
            if (shift < 32) v |= (b & 127) << shift;
            if (b < 128) return v;
            if (shift > 63) break;
        }
        p_ = end_;  // damaged: nothing after it can be trusted
        return 0;
    }

    const std::uint8_t *p_{}, *end_{};
};

// One value of a layer's list.
struct TagValue {
    ByteRun text{};
    std::int32_t number{};
    bool is_text{};
};

// The words the drawing asks for, by their place in a layer's list of keys.
enum class Tag : std::uint8_t {
    kind,     // "class"
    subkind,  // "subclass"
    tunnel,
    level,  // "admin_level"
    sea,    // "maritime"
    name,
    latin,
    rank,
    ref,
    ramp,
    service,  // of a railway: a yard, a siding
    count
};
inline constexpr std::size_t tag_count = static_cast<std::size_t>(Tag::count);

struct Feature {
    enum class Shape : std::uint8_t { unknown, points, lines, areas };
    Shape shape{};
    ByteRun geometry{};
    std::int32_t value[tag_count];  // the place of its value in the layer's list; -1: none
    std::int32_t operator[](Tag t) const noexcept { return value[static_cast<std::size_t>(t)]; }
};

class Layer {
public:
    // `room`: where the places of the values are noted, for `capacity` of them.
    bool open(ByteRun body, const std::uint8_t* tile, std::uint32_t* room,
              std::size_t capacity) noexcept {
        *this = {};
        body_ = body;
        tile_ = tile;
        places_ = room;
        std::uint32_t id = 0, value = 0;
        std::size_t key = 0;
        for (ByteRun in = body, b; in.field(id, value, b);) {
            if (id == 3) {
                note_key(b, key++);
            } else if (id == 4) {
                if (values_ < capacity)
                    places_[values_++] =
                        b.more() ? static_cast<std::uint32_t>(b.here() - tile_) : nothing;
            } else if (id == 5 && value) {
                extent_ = value;
            }
        }
        rest_ = body_;
        end_ = body.here() + body.left();
        // A grid is 4096 steps wide; others are possible, but not any. A broken one
        // would throw its points farther than whole numbers reach.
        return extent_ >= 256 && extent_ <= 65536;
    }
    std::uint32_t extent() const noexcept { return extent_; }
    std::size_t values() const noexcept { return values_; }  // how many are noted
    void again() noexcept { rest_ = body_; }
    bool next(Feature& f) noexcept {
        std::uint32_t id = 0, value = 0;
        for (ByteRun b; rest_.field(id, value, b);) {
            if (id != 2) continue;
            f.shape = Feature::Shape::unknown;
            f.geometry = {};
            for (auto& v : f.value)
                v = -1;
            for (ByteRun part; b.field(id, value, part);) {
                if (id == 2) {
                    while (part.more()) {
                        const auto k = part.number(), v = part.number();
                        const unsigned word = k < keys_.size() ? keys_[k] : 0u;
                        if (word && v < values_) f.value[word - 1] = static_cast<std::int32_t>(v);
                    }
                } else if (id == 3 && value <= 3) {
                    f.shape = static_cast<Feature::Shape>(value);
                } else if (id == 4) {
                    f.geometry = part;
                }
            }
            return true;
        }
        return false;
    }
    TagValue value(std::int32_t i) const noexcept {
        TagValue out{};
        if (i < 0 || static_cast<std::size_t>(i) >= values_ || places_[i] == nothing) return out;
        // Where it starts is noted; it says itself how long it is.
        ByteRun b{tile_ + places_[i], end_};
        std::uint32_t id = 0, value = 0;
        ByteRun text;
        if (!b.field(id, value, text)) return out;
        if (id == 1) {
            out.is_text = true;
            out.text = text;
        } else if (id == 6) {
            out.number = static_cast<std::int32_t>(value >> 1 ^ (0u - (value & 1)));
        } else if (id == 4 || id == 5 || id == 7) {
            out.number = static_cast<std::int32_t>(value);
        } else if (id == 3 && text.left() == 8) {
            out.number = whole(text.here());
        }
        return out;
    }

private:
    static constexpr std::uint32_t nothing = 0xffffffffu;
    void note_key(const ByteRun& b, std::size_t at) noexcept {
        constexpr std::string_view words[tag_count] = {
            "class",      "subclass", "brunnel", "admin_level", "maritime", "name",
            "name:latin", "rank",     "ref",     "ramp",        "service"};
        for (std::size_t i = 0; i < tag_count && at < keys_.size(); ++i)
            if (b.is(words[i])) keys_[at] = static_cast<std::uint8_t>(i + 1);
    }
    // Some writers put whole numbers down as doubles.
    static std::int32_t whole(const std::uint8_t* p) noexcept {
        double d = 0;
        std::memcpy(&d, p, sizeof d);
        return d > -1e9 && d < 1e9 ? static_cast<std::int32_t>(d) : 0;
    }

    ByteRun body_{}, rest_{};
    const std::uint8_t *tile_{}, *end_{};
    std::uint32_t* places_{};
    std::size_t values_{};
    // Which of our words a key is, from 1. Names in a hundred languages are keys, too.
    std::array<std::uint8_t, 256> keys_{};
    std::uint32_t extent_{4096};
};

// The layers of a tile, each found by its name.
inline bool find_layer(ByteRun tile, std::string_view name, ByteRun& out) noexcept {
    std::uint32_t id = 0, value = 0;
    for (ByteRun layer; tile.field(id, value, layer);) {
        if (id != 3) continue;
        std::uint32_t part = 0;
        for (ByteRun in = layer, b; in.field(part, value, b);)
            if (part == 1) {
                if (!b.is(name)) break;
                out = layer;
                return true;
            }
    }
    return false;
}

inline std::int32_t moved(std::int32_t from, std::int32_t by) noexcept {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(from) +
                                     static_cast<std::uint32_t>(by));
}
// Walks along the lines or around the areas of a feature. `pen` has move(x, y),
// line(x, y) and close(), in the tile's own units.
template <class Pen>
inline void walk(ByteRun g, Pen& pen) noexcept {
    std::int32_t x = 0, y = 0;
    constexpr std::int32_t far = 1 << 20;  // no tile has anything out there
    while (g.more()) {
        const auto word = g.number();
        const auto command = word & 7;
        if (command == 7) {
            pen.close();
            continue;
        }
        if (command != 1 && command != 2) return;
        for (auto n = word >> 3; n && g.more(); --n) {
            x = moved(x, g.signed_number());
            y = moved(y, g.signed_number());
            if (x < -far || x > far || y < -far || y > far) return;
            if (command == 1)
                pen.move(x, y);
            else
                pen.line(x, y);
        }
    }
}
// The first point of a feature: a pen for walk() that draws nothing.
struct FirstPoint {
    std::int32_t x{}, y{};
    bool there{};
    void move(std::int32_t gx, std::int32_t gy) noexcept {
        if (there) return;
        x = gx;
        y = gy;
        there = true;
    }
    void line(std::int32_t, std::int32_t) noexcept {}
    void close() noexcept {}
};

}  // namespace meshable::map
