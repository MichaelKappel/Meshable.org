#pragma once
#include "markup.hpp"
#include "font.hpp"
#include "page.hpp"
#include "theme.hpp"
#include <algorithm>
#include <array>
#include <cstring>

// A picture between the title and the hint of a screen (v0.1.255): a map, or
// the plain grid that stands in for one, with marks for people on top. It is
// painted in the same short strips as text; each text row it covers carries
// only a number that changes with the picture, so rows that did not change are
// not painted again.
namespace meshable::ui {

struct Mark {
    enum class Kind : std::uint8_t {
        me,      // a ring
        person,  // a disc with initials
        point,   // a flag: a place with a name
        middle   // a fine cross: what the keys zoom into
    };
    Kind kind{};
    std::uint8_t hue{};
    std::int16_t x{}, y{};  // from the picture's top left corner
    char text[12]{};        // initials or, for the chosen one, the name
    bool chosen{};
};

struct Picture {
    static constexpr std::size_t max_marks = 36;
    std::uint16_t width{}, height{};
    const Pixel* base{};                // width * height pixels, or null: only the grid
    std::int32_t base_x{}, base_y{};    // where its corner is now; it may still move in
    std::int32_t world_x{}, world_y{};  // the picture's corner on the whole map, for the grid
    std::uint32_t base_number{};        // changes with what is in `base`
    std::array<Mark, max_marks> marks{};
    std::size_t mark_count{};
    char scale[12]{};  // "500 m", and how wide that is
    std::uint16_t scale_px{};
    const char* credit{};  // who made the map

    void add(const Mark& m) noexcept {
        if (mark_count < max_marks) marks[mark_count++] = m;
    }
    // Tells two pictures apart.
    std::uint32_t number() const noexcept {
        std::uint32_t h = 2166136261u;
        const auto mix_in = [&h](std::uint32_t v) noexcept { h = (h ^ v) * 16777619u; };
        for (const auto v : {base_x, base_y, world_x, world_y})
            mix_in(static_cast<std::uint32_t>(v));
        mix_in(base_number * 2 + (base != nullptr));
        mix_in(scale_px * 2u + (credit ? static_cast<unsigned char>(credit[0]) : 0u));
        for (std::size_t i = 0; i < mark_count; ++i) {
            const auto& m = marks[i];
            mix_in(static_cast<std::uint32_t>(m.kind) << 9 | m.hue * 2u | m.chosen);
            mix_in(static_cast<std::uint16_t>(m.x) * 65536u + static_cast<std::uint16_t>(m.y));
            for (const char c : m.text)
                mix_in(static_cast<unsigned char>(c));
        }
        return h;
    }
};

// Where no map is: a grid that moves with it, so that a move can be seen.
constexpr Pixel grid_pixel(const Theme& t, std::int32_t world_x, std::int32_t world_y) noexcept {
    return (world_x & 63) == 0 || (world_y & 63) == 0 ? t.raised : t.surface;
}

namespace detail {
// The scanlines [top, top + rows) of a picture, being painted.
struct Strips {
    Pixel* out;
    int width, top, rows;
    bool holds(int y0, int y1) const noexcept { return y1 >= top && y0 < top + rows; }
    void dot(int x, int y, Pixel c) noexcept {
        if (x >= 0 && x < width && y >= top && y < top + rows)
            out[static_cast<std::size_t>((y - top) * width + x)] = c;
    }
    void box(int x0, int y0, int x1, int y1, Pixel c) noexcept {
        for (int y = std::max(y0, top); y < std::min(y1, top + rows); ++y)
            for (int x = std::max(x0, 0); x < std::min(x1, width); ++x)
                dot(x, y, c);
    }
    void disc(int cx, int cy, int r, Pixel c) noexcept {
        for (int y = std::max(cy - r, top); y <= std::min(cy + r, top + rows - 1); ++y)
            for (int x = cx - r; x <= cx + r; ++x)
                if ((x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r + r / 2) dot(x, y, c);
    }
    void words(int x, int y, const char* s, const Font& f, Pixel ink) noexcept {
        if (!holds(y, y + f.height - 1)) return;
        for (; *s; ++s, x += f.width)
            for (int gy = 0; gy < f.height; ++gy)
                for (int gx = 0; gx < f.width; ++gx)
                    if (f.ink(static_cast<unsigned char>(*s), static_cast<std::size_t>(gx),
                              static_cast<std::size_t>(gy)))
                        dot(x + gx, y + gy, ink);
    }
    // Words on a plate of their own, so that they can be read on any map.
    void plate(int x, int y, const char* s, const Font& f, const Theme& t) noexcept {
        const int w = static_cast<int>(std::strlen(s)) * f.width;
        x = std::max(2, std::min(x, width - w - 2));
        box(x - 2, y, x + w + 2, y + f.height, t.surface);
        words(x, y, s, f, t.text);
    }
};
inline void paint_mark(Strips& s, const Mark& m, const Font& f, const Theme& t) noexcept {
    const Pixel dark = t.surface, light = t.text;
    if (m.kind == Mark::Kind::middle) {
        for (int i = 4; i < 10; ++i)
            for (const int side : {-1, 1}) {
                s.dot(m.x + i * side, m.y, light);
                s.dot(m.x + i * side, m.y + 1, dark);
                s.dot(m.x, m.y + i * side, light);
                s.dot(m.x + 1, m.y + i * side, dark);
            }
        return;
    }
    if (m.kind == Mark::Kind::me) {
        s.disc(m.x, m.y, 9, dark);
        s.disc(m.x, m.y, 8, light);
        s.disc(m.x, m.y, 5, t.hue(m.hue));
        return;
    }
    const int r = f.height / 2 + 3, w = static_cast<int>(std::strlen(m.text)) * f.width;
    if (m.kind == Mark::Kind::point && !m.chosen) {
        // A flag whose pole stands on the spot, with the first letter on it.
        s.box(m.x - 1, m.y - 25, m.x + 14, m.y - 9, dark);
        s.box(m.x - 2, m.y - 25, m.x + 3, m.y + 2, dark);
        s.box(m.x - 1, m.y - 24, m.x + 2, m.y + 1, light);
        s.box(m.x + 2, m.y - 24, m.x + 13, m.y - 10, t.hue(m.hue));
        const char one[2] = {m.text[0], 0};
        s.words(m.x + 4, m.y - 25, one, text8x16, dark);
        return;
    }
    if (m.chosen) {
        // The name above a pin whose point is the place.
        const int y = m.y - f.height - 12;
        s.box(m.x - 1, m.y - 10, m.x + 2, m.y + 1, light);
        s.disc(m.x, m.y, 3, light);
        s.disc(m.x, m.y, 2, t.hue(m.hue));
        s.box(m.x - w / 2 - 5, y - 2, m.x + w / 2 + 5, y + f.height + 2, light);
        s.box(m.x - w / 2 - 3, y, m.x + w / 2 + 3, y + f.height, t.hue(m.hue));
        s.words(m.x - w / 2, y, m.text, f, dark);
        return;
    }
    s.disc(m.x, m.y, r + 1, dark);
    s.disc(m.x, m.y, r, t.hue(m.hue));
    s.words(m.x - w / 2, m.y - f.height / 2, m.text, f, dark);
}
}  // namespace detail

// Paints scanlines [first, first + count) of the picture, `width` pixels each.
inline void paint_picture(const Picture& p, const Theme& theme, const Font& font, std::size_t width,
                          std::size_t first, std::size_t count, Pixel* out) noexcept {
    for (std::size_t i = 0; i < count; ++i) {
        const auto y = static_cast<std::int32_t>(first + i);
        for (std::size_t at = 0; at < width; ++at) {
            const auto x = static_cast<std::int32_t>(at);
            const std::int32_t bx = x - p.base_x, by = y - p.base_y;
            const bool there = p.base && at < p.width && bx >= 0 && by >= 0 && bx < p.width &&
                               by < p.height && y < p.height;
            out[i * width + at] =
                there
                    ? p.base[static_cast<std::size_t>(by) * p.width + static_cast<std::size_t>(bx)]
                    : grid_pixel(theme, p.world_x + x, p.world_y + y);
        }
    }
    detail::Strips s{out, static_cast<int>(width), static_cast<int>(first),
                     static_cast<int>(count)};
    for (std::size_t i = 0; i < p.mark_count; ++i)
        detail::paint_mark(s, p.marks[i], font, theme);
    const int bottom = p.height - font.height - 2;
    if (p.scale_px) {
        const int w = p.scale_px;
        s.box(3, bottom - 8, 7 + w, bottom - 2, theme.surface);
        s.box(5, bottom - 6, 5 + w, bottom - 4, theme.text);
        s.plate(4, bottom, p.scale, font, theme);
    }
    if (p.credit) s.plate(p.width, p.height - 18, p.credit, text8x16, theme);
}

// The rows of a screen that show a picture, and what each of them carries.
inline constexpr std::size_t picture_rows(std::size_t rows) noexcept {
    return rows - 2;
}
inline void picture_row(const Picture& p, std::size_t row, Line& out) noexcept {
    out.role = Role::picture;
    out.text.fill(0);
    const auto n = p.number();
    out.text[0] = static_cast<char>(0x80 | row);
    for (unsigned i = 0; i < 5; ++i)
        out.text[1 + i] = static_cast<char>(0x80 | (n >> (7 * i) & 127));
}
inline std::size_t picture_row_of(std::string_view text) noexcept {
    return text.empty() ? 0 : static_cast<unsigned char>(text[0]) & 127u;
}
}  // namespace meshable::ui
