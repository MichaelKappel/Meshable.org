#pragma once
// A map in one file: PMTiles version 3 (v0.1.255), by its published layout
// (protomaps/PMTiles, spec/v3). 127 bytes of head, a directory of tiles, more
// directories behind it for large maps, then the pictures. A tile costs a few
// short reads instead of a walk through thousands of small files.
#include "files.hpp"
#include "inflate.hpp"
#include "../place/geo.hpp"
#include <memory>
#include <new>

namespace meshable::map {

// Tiles are numbered along a Hilbert curve, all of zoom 0 first, then zoom 1.
inline std::uint64_t tile_number(unsigned z, std::uint32_t x, std::uint32_t y) noexcept {
    std::uint64_t id = 0;
    for (unsigned i = 0; i < z; ++i)
        id += std::uint64_t{1} << (2 * i);
    for (std::uint32_t s = z ? 1u << (z - 1) : 0; s; s >>= 1) {
        const unsigned rx = (x & s) != 0, ry = (y & s) != 0;
        id += std::uint64_t{s} * s * ((3 * rx) ^ ry);
        if (!ry) {
            if (rx) {
                x = s - 1 - (x & (s - 1));
                y = s - 1 - (y & (s - 1));
            }
            const auto t = x;
            x = y;
            y = t;
        }
    }
    return id;
}

class Archive {
public:
    static constexpr std::size_t head_size = 127;
    static constexpr std::uint32_t directory_max = 512 * 1024;
    // Pictures, or the data they are drawn from (v0.1.259, streets.hpp).
    enum class Kind : std::uint8_t { other, png, streets };
    // From the head alone.
    struct About {
        std::uint8_t least{}, most{};  // zoom
        places::Point low{}, high{};   // south-west and north-east corner
        Kind kind{};
    };
    struct Tile {
        std::uint32_t at{}, size{};
    };

    // Reads the head of the open file. False: not such a map, or one packed in
    // a way this device does not unpack.
    bool begin(Files& f) noexcept {
        *this = {};
        std::uint8_t h[head_size];
        if (f.size() < head_size || !f.read(0, h, sizeof h)) return false;
        was_read_ = true;
        if (std::memcmp(h, "PMTiles", 7) != 0 || h[7] != 3) return false;
        root_ = {offset(h + 8), offset(h + 16)};
        leaves_ = offset(h + 40);
        data_ = offset(h + 56);
        gzip_ = h[97] == 2;
        if ((h[97] != 1 && h[97] != 2) || bad_ || !root_.size) return false;
        about_.kind = h[99] == 2 && h[98] <= 1   ? Kind::png
                      : h[99] == 1 && h[98] <= 2 ? Kind::streets
                                                 : Kind::other;
        about_.least = h[100];
        about_.most = h[101];
        const auto at = [&h](std::size_t i) noexcept {
            return static_cast<std::int32_t>(le32(h + i));
        };
        about_.low = {at(106), at(102)};
        about_.high = {at(114), at(110)};
        return about_.least <= about_.most && about_.most <= 22;
    }
    const About& about() const noexcept { return about_; }
    // The head could be read, whatever begin() thought of it.
    bool was_read() const noexcept { return was_read_; }

    // Where a tile is in the open file. False: this map does not have it.
    bool find(Files& f, unsigned z, std::uint32_t x, std::uint32_t y, Tile& out) noexcept {
        if (z < about_.least || z > about_.most) return false;
        const auto id = tile_number(z, x, y);
        Tile at = root_;
        for (unsigned depth = 0; depth < 4; ++depth) {
            auto& d = depth ? leaf_ : first_;
            if (!load(f, d, at)) return false;
            Entry e{};
            if (!look(d, id, e)) return false;
            if (e.run) {
                if (id - e.id >= e.run) return false;
                out = {data_ + e.at, e.size};
                return e.size != 0 && out.at >= data_;
            }
            at = {leaves_ + e.at, e.size};
            if (!e.size || at.at < leaves_) return false;
        }
        return false;
    }

private:
    // One directory, unpacked but not taken apart: four columns of numbers.
    struct Directory {
        std::uint32_t at{};
        std::size_t size{};
        std::unique_ptr<std::uint8_t[]> bytes{};
    };
    struct Entry {
        std::uint64_t id{};
        std::uint32_t run{}, size{}, at{};
    };
    class Numbers {
    public:
        Numbers(const std::uint8_t* p, const std::uint8_t* end) noexcept : p_(p), end_(end) {}
        std::uint64_t next() noexcept {
            std::uint64_t v = 0;
            for (unsigned shift = 0; p_ < end_ && shift < 63; shift += 7) {
                const auto b = *p_++;
                v |= std::uint64_t{b & 127u} << shift;
                if (!(b & 128)) return v;
            }
            bad_ = true;
            return 0;
        }
        void skip(std::size_t n) noexcept {
            for (; n && p_ < end_; ++p_)
                n -= !(*p_ & 128);
            if (n) bad_ = true;
        }
        std::size_t left() const noexcept { return static_cast<std::size_t>(end_ - p_); }
        bool bad() const noexcept { return bad_; }

    private:
        const std::uint8_t *p_, *end_;
        bool bad_{};
    };

    static std::uint32_t le32(const std::uint8_t* p) noexcept {
        return p[0] | std::uint32_t{p[1]} << 8 | std::uint32_t{p[2]} << 16 |
               std::uint32_t{p[3]} << 24;
    }
    // Offsets have eight bytes; a file on a FAT card has less than four.
    std::uint32_t offset(const std::uint8_t* p) noexcept {
        if (le32(p + 4)) bad_ = true;
        return le32(p);
    }
    bool load(Files& f, Directory& d, const Tile& from) noexcept {
        if (d.bytes && d.at == from.at) return true;
        d = {};
        if (from.size > directory_max || from.at > f.size() || from.size > f.size() - from.at)
            return false;
        std::unique_ptr<std::uint8_t[]> packed(new (std::nothrow) std::uint8_t[from.size]);
        if (!packed || !f.read(from.at, packed.get(), from.size)) return false;
        if (gzip_) {
            if (from.size < 18) return false;
            const std::size_t whole = le32(packed.get() + from.size - 4);
            if (!whole || whole > directory_max) return false;
            d.bytes.reset(new (std::nothrow) std::uint8_t[whole]);
            if (!d.bytes || Inflate::gzip(packed.get(), from.size, d.bytes.get(), whole) != whole) {
                d = {};
                return false;
            }
            d.size = whole;
        } else {
            d.bytes = std::move(packed);
            d.size = from.size;
        }
        d.at = from.at;
        return true;
    }
    // The last entry at or before `id`.
    static bool look(const Directory& d, std::uint64_t id, Entry& out) noexcept {
        const auto* end = d.bytes.get() + d.size;
        Numbers ids(d.bytes.get(), end);
        const auto n = static_cast<std::size_t>(ids.next());
        if (!n || n > ids.left()) return false;
        std::size_t at = n;
        std::uint64_t v = 0;
        Numbers runs = ids;
        runs.skip(n);
        for (std::size_t i = 0; i < n; ++i) {
            v += ids.next();
            if (v > id) break;
            at = i;
            out.id = v;
        }
        if (at == n || ids.bad() || runs.bad()) return false;
        Numbers sizes = runs;
        sizes.skip(n);
        Numbers places = sizes;
        places.skip(n);
        runs.skip(at);
        out.run = static_cast<std::uint32_t>(runs.next());
        // "Right behind the one before" is written as 0.
        std::uint64_t place = 0, size = 0;
        for (std::size_t i = 0; i <= at; ++i) {
            const auto p = places.next();
            if (!p && !i) return false;
            place = p ? p - 1 : place + size;
            size = sizes.next();
        }
        if (runs.bad() || sizes.bad() || places.bad() || place > 0x7fffffffu || size > 0x7fffffffu)
            return false;
        out.at = static_cast<std::uint32_t>(place);
        out.size = static_cast<std::uint32_t>(size);
        return true;
    }

    About about_{};
    Tile root_{};
    std::uint32_t leaves_{}, data_{};
    bool gzip_{}, bad_{}, was_read_{};
    Directory first_{}, leaf_{};
};

}  // namespace meshable::map
