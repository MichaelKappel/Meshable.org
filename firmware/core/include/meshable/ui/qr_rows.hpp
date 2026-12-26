#pragma once
#include "page.hpp"
#include "qr.hpp"
#include "theme.hpp"

// A QR code cut into the text rows of a screen (v0.1.249). Each row carries
// its own strip of modules in its text, so everything that stores, compares
// and paints rows works unchanged: a device paints only rows that changed,
// in strips, as ever. Bytes of a strip have the top bit set (never zero):
//   modules per side | pixels per module | side of the light square (2 x 7
//   bits) | first scanline of this row in the square (2 x 7 bits) | modules,
//   7 to a byte, of the module rows this text row shows
namespace meshable::ui {
struct CodeFit {
    std::size_t px{}, side{};  // pixels per module; the light square's side
};
inline constexpr std::size_t code_quiet = 4;  // light modules around a code, by the standard

// The largest whole-pixel modules for `height` scanlines. The standard's quiet
// zone of four gives way to three when that makes the modules larger.
inline CodeFit fit_code(const qr::Code& c, std::size_t height) noexcept {
    CodeFit f{};
    if (!c.size) return f;
    f.px = height / (c.size + 2 * (code_quiet - 1));
    f.side = std::min(height, (c.size + 2 * code_quiet) * f.px);
    f.side -= f.px ? (f.side - c.size * f.px) % 2 : 0;  // the same margin on both sides
    return f;
}

namespace detail {
struct Strip {
    std::size_t size, px, side, top;
    std::size_t margin() const noexcept { return (side - size * px) / 2; }
    // Module rows [first, last) that scanlines [top, top + height) show.
    std::size_t first() const noexcept { return row(top); }
    std::size_t last(std::size_t height) const noexcept {
        const auto end = top + height;
        return end <= margin() ? 0 : std::min(size, (end - margin() + px - 1) / px);
    }
    std::size_t row(std::size_t scanline) const noexcept {
        return scanline <= margin() ? 0 : std::min(size, (scanline - margin()) / px);
    }
};
inline constexpr std::size_t strip_header = 6;
constexpr char strip_byte(std::size_t v) noexcept {
    return static_cast<char>(0x80 | (v & 0x7F));
}
inline std::size_t strip_value(std::string_view s, std::size_t i) noexcept {
    return i < s.size() ? static_cast<unsigned char>(s[i]) & 0x7Fu : 0;
}
}  // namespace detail

// The strip for scanlines [top, top + height) of the square. False when the
// code has too many modules for one row's text.
inline bool code_row(const qr::Code& c, const CodeFit& f, std::size_t top, std::size_t height,
                     Line& out) noexcept {
    using detail::strip_byte;
    out.role = Role::code;
    out.text.fill(0);
    if (!f.px) return false;
    const detail::Strip s{c.size, f.px, f.side, top};
    const std::size_t bits = (s.last(height) - std::min(s.first(), s.last(height))) * c.size;
    if (detail::strip_header + (bits + 6) / 7 > line_bytes) return false;
    std::size_t n = 0;
    for (const auto v : {s.size, s.px, s.side & 127, s.side >> 7, top & 127, top >> 7})
        out.text[n++] = strip_byte(v);
    std::size_t byte = 0, have = 0;
    for (std::size_t y = s.first(); y < s.last(height); ++y)
        for (std::size_t x = 0; x < c.size; ++x) {
            byte = byte << 1 | (c.at(x, y) ? 1 : 0);
            if (++have == 7) {
                out.text[n++] = strip_byte(byte);
                byte = have = 0;
            }
        }
    if (have) out.text[n++] = strip_byte(byte << (7 - have));
    return true;
}

// Paints scanlines [first, first + count) of a strip, centred on the panel:
// dark modules on a light square, whatever the theme.
inline void paint_code(std::string_view text, const Theme& theme, std::size_t width,
                       std::size_t first, std::size_t count, Pixel* out) noexcept {
    using detail::strip_value;
    const detail::Strip s{strip_value(text, 0), strip_value(text, 1),
                          strip_value(text, 2) | strip_value(text, 3) << 7,
                          strip_value(text, 4) | strip_value(text, 5) << 7};
    std::fill_n(out, width * count, theme.surface);
    if (!s.size || !s.px || s.side > width || s.side < s.size * s.px) return;
    const std::size_t left = (width - s.side) / 2, margin = s.margin();
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t y = s.top + first + i;
        if (y >= s.side) break;
        Pixel* line = out + i * width + left;
        std::fill_n(line, s.side, rgb(255, 255, 255));
        if (y < margin || y >= margin + s.size * s.px) continue;
        const std::size_t row = (s.row(y) - s.first()) * s.size;
        for (std::size_t x = 0; x < s.size; ++x) {
            const std::size_t bit = row + x;
            if (strip_value(text, detail::strip_header + bit / 7) >> (6 - bit % 7) & 1)
                std::fill_n(line + margin + x * s.px, s.px, rgb(0, 0, 0));
        }
    }
}

// Rows below the title on a screen of `rows` rows: the Pager's are 27
// scanlines high, the T-Deck Plus's 16 (checked against the tiers in render.hpp).
constexpr std::size_t row_height(std::size_t rows) noexcept {
    return rows <= 8 ? 27 : 16;
}

// Title, then the code in every other row. False when it does not fit.
inline bool code_screen(const Page& page, std::size_t rows, Screen& out) noexcept {
    const std::size_t height = row_height(rows);
    const auto f = fit_code(*page.code, (rows - 1) * height);
    for (std::size_t r = 1; r < rows; ++r)
        if (!code_row(*page.code, f, (r - 1) * height, height, out.rows[r])) return false;
    out.count = rows;
    out.tone = page.tone;
    out.rows[0] = page.title;
    return true;
}
}  // namespace meshable::ui
