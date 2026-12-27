#pragma once
// A map tile out of a PNG file (v0.1.255): 256 x 256 pixels, eight bits or
// fewer a channel, not interlaced, which is what every tile maker writes.
#include "../ui/theme.hpp"
#include "inflate.hpp"

namespace meshable::map {

inline constexpr std::size_t tile_px = 256;

// Room for the unpacked picture: a line has a byte of its own, then up to four
// bytes a pixel.
inline constexpr std::size_t png_work = tile_px * (1 + tile_px * 4);

class Png {
public:
    // Paints the tile into `out` (tile_px * tile_px). `file` is changed: its
    // parts are moved together. False: not such a picture.
    static bool tile(std::uint8_t* file, std::size_t n, std::uint8_t* work,
                     ui::Pixel* out) noexcept {
        Png p{};
        const auto packed = p.gather(file, n);
        if (!packed) return false;
        const std::size_t line = p.line_bytes();
        const std::size_t whole = tile_px * (1 + line);
        if (Inflate::zlib(file, packed, work, png_work) < whole) return false;
        for (std::size_t y = 0; y < tile_px; ++y) {
            std::uint8_t* row = work + y * (1 + line);
            if (!p.undo(row, y ? row - line : nullptr, line)) return false;
            p.paint(row + 1, out + y * tile_px);
        }
        return true;
    }

private:
    static std::uint32_t be32(const std::uint8_t* p) noexcept {
        return std::uint32_t{p[0]} << 24 | std::uint32_t{p[1]} << 16 | std::uint32_t{p[2]} << 8 |
               p[3];
    }
    // Reads the head and the palette and moves the packed parts to the start
    // of `file`; how many bytes they are, 0 for a picture we cannot show.
    std::size_t gather(std::uint8_t* file, std::size_t n) noexcept {
        constexpr std::uint8_t sign[8] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
        if (n < 57 || std::memcmp(file, sign, 8) != 0) return 0;
        std::size_t packed = 0;
        bool head = false;
        for (std::size_t at = 8; at + 12 <= n;) {
            const std::size_t size = be32(file + at);
            const std::uint8_t* kind = file + at + 4;
            std::uint8_t* data = file + at + 8;
            if (size > n - at - 12) return 0;
            const auto is = [kind](const char* k) noexcept { return std::memcmp(kind, k, 4) == 0; };
            if (is("IHDR")) {
                if (size != 13 || be32(data) != tile_px || be32(data + 4) != tile_px || data[10] ||
                    data[11] || data[12])
                    return 0;
                bits_ = data[8];
                kind_ = data[9];
                channels_ = kind_ == 0 || kind_ == 3 ? 1 : kind_ == 4 ? 2 : kind_ == 2 ? 3 : 4;
                const bool small = bits_ == 1 || bits_ == 2 || bits_ == 4;
                if (kind_ == 1 || kind_ == 5 || kind_ > 6 ||
                    !(bits_ == 8 || (small && channels_ == 1)))
                    return 0;
                head = true;
            } else if (is("PLTE")) {
                if (size > 768 || size % 3) return 0;
                for (std::size_t i = 0; i < size / 3; ++i)
                    palette_[i] = ui::rgb(data[3 * i], data[3 * i + 1], data[3 * i + 2]);
            } else if (is("IDAT")) {
                if (!head) return 0;
                std::memmove(file + packed, data, size);
                packed += size;
            } else if (is("IEND")) {
                break;
            }
            at += 12 + size;
        }
        return packed;
    }
    std::size_t line_bytes() const noexcept { return (tile_px * channels_ * bits_ + 7) / 8; }
    // Every line says how it was made easier to pack; this turns that back.
    // `row` starts with that byte, `above` is the line before without it.
    bool undo(std::uint8_t* row, const std::uint8_t* above, std::size_t n) const noexcept {
        const unsigned way = row[0];
        const std::size_t step = bits_ == 8 ? channels_ : 1;
        std::uint8_t* at = row + 1;
        if (way > 4) return false;
        if (!way) return true;
        for (std::size_t i = 0; i < n; ++i) {
            const int left = i >= step ? at[i - step] : 0, up = above ? above[i] : 0,
                      corner = above && i >= step ? above[i - step] : 0;
            int guess = 0;
            if (way == 1)
                guess = left;
            else if (way == 2)
                guess = up;
            else if (way == 3)
                guess = (left + up) / 2;
            else {
                const int p = left + up - corner, a = p > left ? p - left : left - p,
                          b = p > up ? p - up : up - p, c = p > corner ? p - corner : corner - p;
                guess = a <= b && a <= c ? left : b <= c ? up : corner;
            }
            at[i] = static_cast<std::uint8_t>(at[i] + guess);
        }
        return true;
    }
    void paint(const std::uint8_t* in, ui::Pixel* out) const noexcept {
        for (std::size_t x = 0; x < tile_px; ++x) {
            if (channels_ == 1) {
                const unsigned v = bits_ == 8 ? in[x]
                                              : in[x * bits_ / 8] >> (8 - bits_ - x * bits_ % 8) &
                                                    ((1u << bits_) - 1);
                const unsigned grey = v * 255 / ((1u << bits_) - 1);
                out[x] = kind_ == 3 ? palette_[v] : ui::rgb(grey, grey, grey);
            } else {
                const std::uint8_t* p = in + x * channels_;
                out[x] = channels_ == 2 ? ui::rgb(p[0], p[0], p[0]) : ui::rgb(p[0], p[1], p[2]);
            }
        }
    }

    std::array<ui::Pixel, 256> palette_{};
    unsigned bits_{}, kind_{}, channels_{};
};

}  // namespace meshable::map
