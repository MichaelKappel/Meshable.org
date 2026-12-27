#pragma once
#include "font.hpp"
#include "markup.hpp"
#include "page.hpp"
#include "picture.hpp"
#include "theme.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <string_view>

// One text-grid renderer for every device. A Tier is a device's layout size:
// panel pixels, grid, cell and font. Screens fill rows of text with a Role and
// inline markup (markup.hpp); devices paint rows in short strips so input
// keeps being sampled between them. The same row always paints the same
// pixels, whatever strip it is painted in.
namespace meshable::ui {
struct Tier {
    std::uint16_t width, height;  // panel pixels
    std::uint8_t cols, rows;      // text grid
    std::uint8_t cell_w, cell_h;  // pixels per cell
    std::uint8_t glyph_y;         // glyph top inside its cell
    std::uint8_t rail;            // focus rail width
    const Font* font;
    std::uint8_t
        margin{};  // glyphs and chips start this many pixels in (last column keeps its ink)
    constexpr std::size_t text_height() const noexcept { return std::size_t{rows} * cell_h; }
};

// Pager device tools (shell): 60 x 13 cells of Spleen 8x16 (from v0.1.218), 14 px footer.
inline constexpr Tier pager_compact{480, 222, 60, 13, 8, 16, 0, 4, &text8x16, 1};
// Pager legible: one readable size, 40 x 8 at 12 x 27 (3 px leading), 6 px footer.
inline constexpr Tier pager_legible{480, 222, 40, 8, 12, 27, 2, 4, &legible, 2};
// T-Deck Plus: 40 x 15 cells of Spleen 8x16 on 320 x 240 (from v0.1.218).
inline constexpr Tier deck{320, 240, 40, 15, 8, 16, 0, 3, &text8x16, 1};
static_assert(row_height(pager_legible.rows) == pager_legible.cell_h &&
              row_height(13) == deck.cell_h && row_height(deck.rows) == deck.cell_h);

namespace detail {
enum class Span : std::uint8_t { none, chip, bubble };
struct Cell {
    unsigned char c{' '};
    Pixel ink{}, fill{};
    Span span{Span::none};
    bool start{}, stop{};  // first / last cell of its chip or bubble run
    bool top{}, bottom{};  // bubble: first / last row of its message
};
// Which style a markup code opens, against the row's own style.
inline void open(unsigned char code, const Theme& t, std::uint8_t tone, const Style& base,
                 Cell& proto) noexcept {
    switch (code) {
        case 0x02:
            proto = {' ', t.surface, t.hue(6), Span::chip};
            return;
        case 0x03:
            proto = {' ', t.surface, t.hue(4), Span::chip};
            return;
        case 0x04:
            proto = {' ', t.surface, t.hue(5), Span::chip};
            return;
        case 0x05:
            proto = {' ', t.surface, t.hue(1), Span::chip};
            return;
        case 0x06:
            proto = {' ', t.surface, t.keycap(), Span::chip};
            return;
        case 0x07:
            proto = {' ', t.surface, t.hue(tone), Span::chip};
            return;
        case 0x08:
            proto = {' ', t.text, t.tint(tone), Span::bubble};
            return;
        case 0x09:
            proto = {' ', t.text, t.bubble_in(), Span::bubble};
            return;
        case 0x0D:
            proto.ink = proto.span == Span::none     ? base.ink
                        : proto.span == Span::bubble ? t.text
                                                     : t.surface;
            return;
        case 0x0B:
            proto.ink = t.hue(tone);
            return;
        case 0x0C:
            proto.ink = t.hue(6);
            return;
        case 0x0E:
            proto.ink = t.hue(5);
            return;
        case 0x0F:
            proto.ink = t.muted;
            return;
        default:
            break;
    }
    if (code >= 0x10 && code < 0x18)
        proto = {' ', t.surface, t.hue(static_cast<std::uint8_t>(code - 0x10)), Span::chip};
    else if (code >= 0x18 && code < 0x20)
        proto.ink = t.hue(static_cast<std::uint8_t>(code - 0x18));
}
// Hint rows: "Enter: open  ALT: back" draws each key ("Enter", "ALT", and
// both keys of "Y or Enter") as a keycap and hides the colon.
inline void keycaps(std::array<Cell, 64>& cells, std::size_t n, const Theme& t) noexcept {
    std::size_t seg = 0;
    for (std::size_t i = 0; i < n; ++i) {
        if (cells[i].c == ' ' && i + 1 < n && cells[i + 1].c == ' ') {
            while (i + 1 < n && cells[i + 1].c == ' ')
                ++i;
            seg = i + 1;
            continue;
        }
        if (cells[i].c != ':' || i <= seg || (i + 1 < n && cells[i + 1].c != ' ')) continue;
        if (cells[seg].span != Span::none) continue;  // explicit markup wins
        cells[i].c = ' ';
        for (std::size_t k = seg; k < i;) {
            // " or " between two keys stays plain text.
            if (k + 3 < i && cells[k].c == ' ' && cells[k + 1].c == 'o' && cells[k + 2].c == 'r' &&
                cells[k + 3].c == ' ') {
                k += 4;
                continue;
            }
            cells[k].span = Span::chip;
            cells[k].fill = t.keycap();
            cells[k].ink = t.surface;
            ++k;
        }
        seg = i + 1;
    }
}
}  // namespace detail

// Paints scanlines [first, first + count) of one text row into `out`
// (tier.width pixels per scanline). Scanlines past the cell are surface.
// `tone` is the screen's section hue; `picture` is what picture rows show. A focused row's leading
// '>' becomes a chevron in the section hue beside its rail.
inline void render_row(const Tier& tier, const Theme& theme, std::string_view text, Role role,
                       std::size_t first, std::size_t count, Pixel* out, std::uint8_t tone = 0,
                       const Picture* picture = nullptr) noexcept {
    using detail::Cell;
    using detail::Span;
    if (role == Role::code) return paint_code(text, theme, tier.width, first, count, out);
    if (role == Role::picture && !picture) {
        std::fill_n(out, std::size_t{tier.width} * count, theme.surface);
        return;
    }
    if (role == Role::picture)
        return paint_picture(*picture, theme, tier.cell_w >= 12 ? legible : text8x16, tier.width,
                             picture_row_of(text) * tier.cell_h + first, count, out);
    const auto style = theme.style(role, tone);
    const std::size_t width = tier.width, cols = std::min<std::size_t>(tier.cols, 64);
    const Font& font = *tier.font;
    const bool big = tier.cell_w >= 12;
    // Lay out the cells once per call (markup is zero-width).
    std::array<Cell, 64> cells{};
    Cell proto{' ', style.ink, style.fill, Span::none};
    std::size_t n = 0;
    const auto byte_at = [&](std::size_t i) noexcept {
        return i < text.size() ? static_cast<unsigned char>(text[i])
                               : static_cast<unsigned char>(0);
    };
    for (std::size_t i = 0; i < text.size() && text[i] && n < cols; ++i) {
        const auto c = static_cast<unsigned char>(text[i]);
        if (c == static_cast<unsigned char>(mk::end)) {
            if (proto.span == Span::bubble && byte_at(i + 1) == c)
                for (std::size_t k = n;
                     k-- > 0 && cells[k].span == Span::bubble && cells[k].fill == proto.fill;)
                    cells[k].bottom = true;
            proto = {' ', style.ink, style.fill, Span::none};
            continue;
        }
        if (is_style(c)) {
            const bool again = (c == 0x08 || c == 0x09) && i > 0 && byte_at(i - 1) == c;
            if (!again) detail::open(c, theme, tone, style, proto);
            if (c == 0x08 || c == 0x09) proto.top = again;
            continue;
        }
        cells[n] = proto;
        cells[n].c = is_visible(c) ? c : '?';
        ++n;
    }
    for (std::size_t i = n; i < cols; ++i)
        cells[i] = {' ', style.ink, style.fill, Span::none};
    if (role == Role::hint) detail::keycaps(cells, n, theme);
    for (std::size_t i = 0; i < cols; ++i)
        if (cells[i].span != Span::none) {
            cells[i].start =
                i == 0 || cells[i - 1].span != cells[i].span || cells[i - 1].fill != cells[i].fill;
            cells[i].stop = i + 1 == cols || cells[i + 1].span != cells[i].span ||
                            cells[i + 1].fill != cells[i].fill;
        }
    const bool chevron = role == Role::focus && n && cells[0].c == '>';
    const std::size_t inset = tier.cell_h / 8, pad = big ? 3 : 2;
    const std::size_t shift = tier.rail > 1 ? tier.rail - 1 : 0;  // chevron clears the rail
    for (std::size_t sy = 0; sy < count; ++sy) {
        const std::size_t y = first + sy;
        Pixel* line = out + sy * width;
        if (y >= tier.cell_h) {
            std::fill_n(line, width, theme.surface);
            continue;
        }
        std::fill_n(line, width, style.fill);
        const bool chip_row = y >= inset && y + inset < tier.cell_h;
        const bool chip_edge = y == inset || y + inset + 1 == tier.cell_h;
        // Fills: chips (inset, rounded, padded into neighbouring blanks) and bubbles.
        for (std::size_t col = 0; col < cols; ++col) {
            const Cell& cell = cells[col];
            if (cell.span == Span::none) continue;
            if (cell.span == Span::chip && !chip_row) continue;
            if (cell.span == Span::bubble &&
                ((cell.top && y == 0) || (cell.bottom && y + 1 == tier.cell_h)))
                continue;
            const bool round = cell.span == Span::bubble &&
                               ((cell.top && y == 1) || (cell.bottom && y + 2 == tier.cell_h));
            std::size_t x0 = tier.margin + col * tier.cell_w, x1 = x0 + tier.cell_w;
            if (cell.start && col > 0 && cells[col - 1].c == ' ' &&
                cells[col - 1].span == Span::none)
                x0 = x0 >= pad ? x0 - pad : 0;
            if (cell.stop && col + 1 < cols && cells[col + 1].c == ' ' &&
                cells[col + 1].span == Span::none)
                x1 = std::min(width, x1 + pad);
            if ((cell.span == Span::chip && chip_edge) || round) {
                if (cell.start) x0 += round ? 2 : 1;
                if (cell.stop && x1 > x0 + 1) x1 -= round ? 2 : 1;
            }
            std::fill(line + std::min(x0, width), line + std::min(x1, width), cell.fill);
        }
        // Glyphs and icons.
        for (std::size_t col = 0; col < n; ++col) {
            const Cell& cell = cells[col];
            Pixel* at = line + tier.margin + col * tier.cell_w;
            const std::size_t room =
                width -
                std::min(width, tier.margin + col * tier.cell_w);  // pixels left on the line
            if (col == 0 && chevron) {
                const std::size_t gy = y - std::min<std::size_t>(y, tier.glyph_y + (big ? 4u : 2u));
                if (y >= tier.glyph_y + (big ? 4u : 2u))
                    for (std::size_t gx = 0; gx < tier.cell_w; ++gx)
                        if (icon_ink(static_cast<unsigned char>(ic::chevron), big, gx, gy) &&
                            gx + shift < room)
                            at[gx + shift] = style.rail;
                continue;
            }
            if (is_icon(cell.c)) {
                const std::size_t top = tier.glyph_y + (big ? 4u : 2u);
                if (y < top) continue;
                for (std::size_t gx = 0; gx < tier.cell_w && gx < room; ++gx)
                    if (icon_ink(cell.c, big, gx, y - top)) at[gx] = cell.ink;
                continue;
            }
            if (y < tier.glyph_y || y - tier.glyph_y >= font.height) continue;
            const std::size_t gy = y - tier.glyph_y;
            for (std::size_t gx = 0; gx < font.width && gx < tier.cell_w && gx < room; ++gx)
                if (font.ink(cell.c, gx, gy)) at[gx] = cell.ink;
        }
        if (style.rail_on) std::fill_n(line, std::min<std::size_t>(tier.rail, width), style.rail);
        if (style.underline && y + 2 >= tier.cell_h) std::fill_n(line, width, style.rail);
        if (style.hairline && y == 0) std::fill_n(line, width, style.rail);
    }
}
}  // namespace meshable::ui
