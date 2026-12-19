#pragma once
#include "font.hpp"
#include "theme.hpp"
#include <algorithm>
#include <cstddef>
#include <string_view>

// One text-grid renderer for every device. A Tier is a device's layout size:
// panel pixels, grid, cell and font. Screens fill rows of text with a Role;
// devices paint rows in short strips so input keeps being sampled between them.
namespace meshable::ui {
struct Tier {
    std::uint16_t width, height;  // panel pixels
    std::uint8_t cols, rows;      // text grid
    std::uint8_t cell_w, cell_h;  // pixels per cell
    std::uint8_t glyph_y;         // glyph top inside its cell
    std::uint8_t rail;            // focus rail width
    const Font* font;
    constexpr std::size_t text_height() const noexcept { return std::size_t{rows} * cell_h; }
};

// Pager shell today: 60 x 13 compact cells (8 x 16), 14 px footer.
inline constexpr Tier pager_compact{480, 222, 60, 13, 8, 16, 0, 4, &compact};
// Pager legible: one readable size, 40 x 8 at 12 x 27 (3 px leading), 6 px footer.
inline constexpr Tier pager_legible{480, 222, 40, 8, 12, 27, 2, 4, &legible};
// T-Deck Plus: 40 x 15 compact cells on 320 x 240.
inline constexpr Tier deck{320, 240, 40, 15, 8, 16, 0, 4, &compact};

// Paints scanlines [first, first + count) of one text row into `out`
// (tier.width pixels per scanline). Scanlines past the cell are surface.
// A focused row's leading '>' becomes the rail instead of a glyph.
inline void render_row(const Tier& tier, const Theme& theme, std::string_view text, Role role,
                       std::size_t first, std::size_t count, Pixel* out) noexcept {
    const auto style = theme.style(role);
    const std::size_t width = tier.width, cols = std::min<std::size_t>(tier.cols, text.size());
    const Font& font = *tier.font;
    for (std::size_t sy = 0; sy < count; ++sy) {
        const std::size_t y = first + sy;
        Pixel* line = out + sy * width;
        if (y >= tier.cell_h) {
            std::fill_n(line, width, theme.surface);
            continue;
        }
        std::fill_n(line, width, style.fill);
        if (y >= tier.glyph_y && y - tier.glyph_y < font.height) {
            const std::size_t gy = y - tier.glyph_y;
            for (std::size_t col = 0; col < cols && text[col]; ++col) {
                const auto c = static_cast<unsigned char>(text[col]);
                if (style.frame && col == 0 && c == '>') continue;
                Pixel* cell = line + col * tier.cell_w;
                for (std::size_t gx = 0; gx < font.width && gx < tier.cell_w; ++gx)
                    if (font.ink(c, gx, gy)) cell[gx] = style.ink;
            }
        }
        if (style.frame) {
            if (y == 0 || y + 1 == tier.cell_h) {
                std::fill_n(line, width, style.ink);
            } else {
                std::fill_n(line, std::min<std::size_t>(tier.rail, width), style.ink);
                line[width - 1] = style.ink;
            }
        }
    }
}
}  // namespace meshable::ui
