#pragma once
#include "markup.hpp"
#include "font.hpp"
#include "page.hpp"
#include "theme.hpp"
#include <algorithm>
#include <array>
#include <cmath>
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
        onward,  // from the ring at x, y towards dx, dy: where to go
        middle   // a fine cross: what the keys zoom into
    };
    Kind kind{};
    std::uint8_t hue{};
    std::int16_t x{}, y{};  // from the picture's top left corner
    char text[12]{};        // initials or, for the chosen one, the name
    bool chosen{};
    std::int8_t dx{}, dy{};  // onward: a direction, 100 long
};
// A line over the map (v0.1.260): the way somebody walked, in pieces that end at
// these spots of the picture.
struct Track {
    enum Kind : std::uint8_t {
        start,  // nothing leads here
        ahead,  // the way, or what is left of it
        done,   // walked already on the way back
        unsure  // nothing was heard in between: dots
    };
    struct Dot {
        std::int16_t x{}, y{};
        Kind kind{};
    };
    static constexpr std::size_t max_dots = 640;
    std::array<Dot, max_dots> dots{};
    std::size_t size{};
    std::uint32_t number{};  // changes with them
    std::uint8_t hue{violet};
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
    const Track* track{};
    const Track* theirs{};  // the path of somebody else, below the own one (v0.1.263)
    char scale[12]{};       // "500 m", and how wide that is
    std::uint16_t scale_px{};
    const char* credit{};  // who made the map
    char lead[48]{};       // what to do now, on a plate at the top (v0.1.260)
    bool warn{};           // and it matters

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
        for (const auto* t : {track, theirs})
            mix_in(t && t->size ? t->number * 32 + t->hue * 2u + 1 : 0);
        mix_in(scale_px * 2u + (credit ? static_cast<unsigned char>(credit[0]) : 0u));
        for (const char* c = lead; *c; ++c)
            mix_in(static_cast<unsigned char>(*c) * 2u + warn);
        for (std::size_t i = 0; i < mark_count; ++i) {
            const auto& m = marks[i];
            mix_in(static_cast<std::uint32_t>(m.kind) << 9 | m.hue * 2u | m.chosen);
            mix_in(static_cast<std::uint16_t>(m.x) * 65536u + static_cast<std::uint16_t>(m.y));
            mix_in(static_cast<std::uint8_t>(m.dx) * 256u + static_cast<std::uint8_t>(m.dy));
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
    // A thick line with round ends: in each scanline one piece.
    void line(int x0, int y0, int x1, int y1, float r, Pixel c) noexcept {
        const int reach = static_cast<int>(r) + 1;
        if (!holds(std::min(y0, y1) - reach, std::max(y0, y1) + reach)) return;
        const auto fx0 = static_cast<float>(x0), fy0 = static_cast<float>(y0),
                   fx1 = static_cast<float>(x1), fy1 = static_cast<float>(y1);
        const float dx = fx1 - fx0, dy = fy1 - fy0, l = std::sqrt(dx * dx + dy * dy);
        const float nx = l > 0 ? -dy / l * r : 0, ny = l > 0 ? dx / l * r : 0;
        const float cx[] = {fx0 + nx, fx1 + nx, fx1 - nx, fx0 - nx},
                    cy[] = {fy0 + ny, fy1 + ny, fy1 - ny, fy0 - ny};
        const int from = std::max(std::min(y0, y1) - reach, top),
                  to = std::min(std::max(y0, y1) + reach, top + rows - 1);
        for (int y = from; y <= to; ++y) {
            const auto fy = static_cast<float>(y);
            float left = 1e9f, right = -1e9f;
            const auto cover = [&](float a, float b) noexcept {
                left = std::min(left, a);
                right = std::max(right, b);
            };
            for (const auto& end : {std::array<float, 2>{fx0, fy0}, std::array<float, 2>{fx1, fy1}})
                if (const float h = r * r - (fy - end[1]) * (fy - end[1]); h >= 0) {
                    const float w = std::sqrt(h);
                    cover(end[0] - w, end[0] + w);
                }
            for (int i = 0; i < 4; ++i) {
                const float ay = cy[i], by = cy[(i + 1) % 4];
                if ((ay <= fy) == (by <= fy)) continue;
                const float x = cx[i] + (cx[(i + 1) % 4] - cx[i]) * (fy - ay) / (by - ay);
                cover(x, x);
            }
            for (int x = std::max(0, static_cast<int>(std::ceil(left)));
                 x <= std::min(width - 1, static_cast<int>(std::floor(right))); ++x)
                dot(x, y, c);
        }
    }
    void track(const Track& t, const Theme& theme) noexcept {
        for (int round = 0; round < 3; ++round)
            for (std::size_t i = 1; i < t.size; ++i) {
                const auto &a = t.dots[i - 1], &b = t.dots[i];
                if (b.kind == Track::start) continue;
                if (round == 0 && b.kind != Track::unsure)
                    line(a.x, a.y, b.x, b.y, 3.2f, theme.surface);
                // What is left lies on what is done.
                if (round == 1 && b.kind == Track::done) line(a.x, a.y, b.x, b.y, 1.2f, theme.text);
                if (round == 2 && b.kind == Track::ahead)
                    line(a.x, a.y, b.x, b.y, 1.9f, theme.hue(t.hue));
                if (round == 0 && b.kind == Track::unsure) {
                    const float dx = b.x - a.x, dy = b.y - a.y, l = std::sqrt(dx * dx + dy * dy);
                    for (float at = 0; at <= l; at += 12) {
                        const float part = l > 0 ? at / l : 0;
                        const int x = a.x + static_cast<int>(dx * part),
                                  y = a.y + static_cast<int>(dy * part);
                        disc(x, y, 3, theme.surface);
                        disc(x, y, 2, theme.hue(t.hue));
                    }
                }
            }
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
    if (m.kind == Mark::Kind::onward) {
        // An arrowhead beside the ring.
        const auto part = [&m](int along, int beside, int& x, int& y) noexcept {
            x = m.x + (m.dx * along - m.dy * beside) / 100;
            y = m.y + (m.dy * along + m.dx * beside) / 100;
        };
        for (const bool wide : {true, false})
            for (int along = 12; along <= 24; ++along) {
                int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
                const int half = (24 - along) * 3 / 4;
                part(along, -half, x0, y0);
                part(along, half, x1, y1);
                s.line(x0, y0, x1, y1, wide ? 2.6f : 1.0f, wide ? dark : t.hue(m.hue));
            }
        return;
    }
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
    if (p.theirs) s.track(*p.theirs, theme);
    if (p.track) s.track(*p.track, theme);
    for (std::size_t i = 0; i < p.mark_count; ++i)
        detail::paint_mark(s, p.marks[i], font, theme);
    const int bottom = p.height - font.height - 2;
    if (p.scale_px) {
        const int w = p.scale_px;
        s.box(3, bottom - 8, 7 + w, bottom - 2, theme.surface);
        s.box(5, bottom - 6, 5 + w, bottom - 4, theme.text);
        s.plate(4, bottom, p.scale, font, theme);
    }
    if (*p.lead) {
        const int w = static_cast<int>(std::strlen(p.lead)) * font.width;
        s.box(0, 0, w + 16, font.height + 6, theme.surface);
        s.box(0, 0, 4, font.height + 6, theme.hue(p.warn ? amber : violet));
        s.words(10, 3, p.lead, font, p.warn ? theme.hue(amber) : theme.text);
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
