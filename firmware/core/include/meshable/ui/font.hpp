#pragma once
#include "font_spleen_12x24.hpp"
#include "font_spleen_8x16.hpp"
#include <array>
#include <cstddef>
#include <cstdint>

// Fixed-cell bitmap fonts for printable ASCII. Every glyph has the same
// advance, so digits always line up (battery, counters, frequencies).
namespace meshable::ui {
struct Font {
    std::uint8_t width, height;  // glyph box in pixels (at most 16 wide)
    const std::uint16_t* rows;   // 95 glyphs x height rows; bit 15 = leftmost
    // Unsupported bytes draw as '?', matching the text sanitizers.
    constexpr bool ink(unsigned char c, std::size_t x, std::size_t y) const noexcept {
        if (c < 32 || c > 126) c = '?';
        if (x >= width || y >= height) return false;
        return (rows[static_cast<std::size_t>(c - 32) * height + y] >> (15 - x)) & 1u;
    }
};

// Original compact 5x7 alphabet; unsupported bytes render as '?'.
inline constexpr std::array<std::array<std::uint8_t, 7>, 95> compact5x7 = []() constexpr {
    std::array<std::array<std::uint8_t, 7>, 95> f{};
    auto set = [&](char c, std::array<std::uint8_t, 7> v) { f[static_cast<unsigned>(c) - 32] = v; };
    set('A', {14, 17, 17, 31, 17, 17, 17});
    set('B', {30, 17, 17, 30, 17, 17, 30});
    set('C', {14, 17, 16, 16, 16, 17, 14});
    set('D', {30, 17, 17, 17, 17, 17, 30});
    set('E', {31, 16, 16, 30, 16, 16, 31});
    set('F', {31, 16, 16, 30, 16, 16, 16});
    set('G', {14, 17, 16, 23, 17, 17, 15});
    set('H', {17, 17, 17, 31, 17, 17, 17});
    set('I', {14, 4, 4, 4, 4, 4, 14});
    set('J', {7, 2, 2, 2, 18, 18, 12});
    set('K', {17, 18, 20, 24, 20, 18, 17});
    set('L', {16, 16, 16, 16, 16, 16, 31});
    set('M', {17, 27, 21, 21, 17, 17, 17});
    set('N', {17, 25, 21, 19, 17, 17, 17});
    set('O', {14, 17, 17, 17, 17, 17, 14});
    set('P', {30, 17, 17, 30, 16, 16, 16});
    set('Q', {14, 17, 17, 17, 21, 18, 13});
    set('R', {30, 17, 17, 30, 20, 18, 17});
    set('S', {15, 16, 16, 14, 1, 1, 30});
    set('T', {31, 4, 4, 4, 4, 4, 4});
    set('U', {17, 17, 17, 17, 17, 17, 14});
    set('V', {17, 17, 17, 17, 17, 10, 4});
    set('W', {17, 17, 17, 21, 21, 27, 17});
    set('X', {17, 17, 10, 4, 10, 17, 17});
    set('Y', {17, 17, 10, 4, 4, 4, 4});
    set('Z', {31, 1, 2, 4, 8, 16, 31});
    set('a', {0, 0, 14, 1, 15, 17, 15});
    set('b', {16, 16, 22, 25, 17, 17, 30});
    set('c', {0, 0, 14, 17, 16, 17, 14});
    set('d', {1, 1, 13, 19, 17, 17, 15});
    set('e', {0, 0, 14, 17, 31, 16, 14});
    set('f', {6, 9, 8, 28, 8, 8, 8});
    set('g', {0, 0, 15, 17, 15, 1, 14});
    set('h', {16, 16, 22, 25, 17, 17, 17});
    set('i', {4, 0, 12, 4, 4, 4, 14});
    set('j', {2, 0, 6, 2, 2, 18, 12});
    set('k', {16, 16, 18, 20, 24, 20, 18});
    set('l', {12, 4, 4, 4, 4, 4, 14});
    set('m', {0, 0, 26, 21, 21, 21, 21});
    set('n', {0, 0, 22, 25, 17, 17, 17});
    set('o', {0, 0, 14, 17, 17, 17, 14});
    set('p', {0, 0, 30, 17, 30, 16, 16});
    set('q', {0, 0, 15, 17, 15, 1, 1});
    set('r', {0, 0, 22, 25, 16, 16, 16});
    set('s', {0, 0, 15, 16, 14, 1, 30});
    set('t', {8, 8, 30, 8, 8, 9, 6});
    set('u', {0, 0, 17, 17, 17, 19, 13});
    set('v', {0, 0, 17, 17, 17, 10, 4});
    set('w', {0, 0, 17, 17, 21, 21, 10});
    set('x', {0, 0, 17, 10, 4, 10, 17});
    set('y', {0, 0, 17, 17, 15, 1, 14});
    set('z', {0, 0, 31, 2, 4, 8, 31});
    set('0', {14, 17, 19, 21, 25, 17, 14});
    set('1', {4, 12, 4, 4, 4, 4, 14});
    set('2', {14, 17, 1, 2, 4, 8, 31});
    set('3', {30, 1, 1, 14, 1, 1, 30});
    set('4', {2, 6, 10, 18, 31, 2, 2});
    set('5', {31, 16, 16, 30, 1, 1, 30});
    set('6', {14, 16, 16, 30, 17, 17, 14});
    set('7', {31, 1, 2, 4, 8, 8, 8});
    set('8', {14, 17, 17, 14, 17, 17, 14});
    set('9', {14, 17, 17, 15, 1, 1, 14});
    set('!', {4, 4, 4, 4, 4, 0, 4});
    set('"', {10, 10, 10, 0, 0, 0, 0});
    set('#', {10, 31, 10, 10, 31, 10, 0});
    set('$', {4, 15, 20, 14, 5, 30, 4});
    set('%', {25, 25, 2, 4, 8, 19, 19});
    set('&', {12, 18, 20, 8, 21, 18, 13});
    set('\'', {4, 4, 8, 0, 0, 0, 0});
    set('(', {2, 4, 8, 8, 8, 4, 2});
    set(')', {8, 4, 2, 2, 2, 4, 8});
    set('*', {0, 21, 14, 31, 14, 21, 0});
    set('+', {0, 4, 4, 31, 4, 4, 0});
    set(',', {0, 0, 0, 0, 0, 4, 8});
    set('-', {0, 0, 0, 31, 0, 0, 0});
    set('.', {0, 0, 0, 0, 0, 0, 4});
    set('/', {1, 2, 2, 4, 8, 8, 16});
    set(':', {0, 4, 0, 0, 4, 0, 0});
    set(';', {0, 4, 0, 0, 4, 4, 8});
    set('<', {2, 4, 8, 16, 8, 4, 2});
    set('=', {0, 0, 31, 0, 31, 0, 0});
    set('>', {8, 4, 2, 1, 2, 4, 8});
    set('?', {14, 17, 1, 2, 4, 0, 4});
    set('@', {14, 17, 23, 21, 23, 16, 14});
    set('[', {14, 8, 8, 8, 8, 8, 14});
    set('\\', {16, 8, 8, 4, 2, 2, 1});
    set(']', {14, 2, 2, 2, 2, 2, 14});
    set('^', {4, 10, 17, 0, 0, 0, 0});
    set('_', {0, 0, 0, 0, 0, 0, 31});
    set('`', {8, 4, 2, 0, 0, 0, 0});
    set('{', {3, 4, 4, 8, 4, 4, 3});
    set('|', {4, 4, 4, 4, 4, 4, 4});
    set('}', {24, 4, 4, 2, 4, 4, 24});
    set('~', {0, 0, 9, 22, 0, 0, 0});
    return f;
}();

namespace glyphs {
// The 5x7 alphabet drawn one pixel wide and two high, one pixel in from the
// left and top of an 8x16 cell: the exact pixels both devices drew before.
inline constexpr std::array<std::uint16_t, 95 * 16> compact_8x16 = []() constexpr {
    std::array<std::uint16_t, 95 * 16> out{};
    for (std::size_t g = 0; g < 95; ++g)
        for (std::size_t y = 1; y <= 14; ++y)
            out[g * 16 + y] = static_cast<std::uint16_t>(compact5x7[g][(y - 1) / 2] << 10);
    return out;
}();
}  // namespace glyphs

inline constexpr Font compact{8, 16, glyphs::compact_8x16.data()};
// Spleen 12x24: 15 px capitals with 2 px stems. On the 227 PPI Pager that is
// 1.68 mm, about 16.5 arcmin at 35 cm (the cited legibility floor is 16).
inline constexpr Font legible{12, 24, glyphs::spleen_12x24};
// Spleen 8x16: the T-Deck Plus text font from v0.1.218 (10 px capitals, 1 px stems).
inline constexpr Font text8x16{8, 16, glyphs::spleen_8x16};
}  // namespace meshable::ui
