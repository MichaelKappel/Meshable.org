#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

// QR codes for join links on the screen (v0.1.249), after ISO/IEC 18004: byte
// mode, versions 1 to 10 (up to 271 bytes), error correction M where it fits
// in the smallest version that holds the text, else L. A device without an NFC
// reader can invite a phone this way.
namespace meshable::ui::qr {

struct Code {
    static constexpr std::size_t versions = 10, max_size = 17 + 4 * versions;
    std::uint8_t size{};  // modules per side; 0: no code
    std::array<std::uint8_t, (max_size * max_size + 7) / 8> bits{};

    bool at(std::size_t x, std::size_t y) const noexcept {
        const auto i = y * size + x;
        return bits[i / 8] >> (i % 8) & 1;
    }
    void set(std::size_t x, std::size_t y, bool dark) noexcept {
        const auto i = y * size + x;
        const auto bit = static_cast<std::uint8_t>(1u << (i % 8));
        bits[i / 8] = static_cast<std::uint8_t>(dark ? bits[i / 8] | bit : bits[i / 8] & ~bit);
    }
};

namespace detail {
struct Level {
    std::uint8_t ecc, blocks;  // error correction bytes per block, number of blocks
};
struct Version {
    std::uint16_t codewords;  // data and error correction together
    Level low, medium;
    std::uint8_t align[2];  // alignment centres besides 6
};
inline constexpr std::array<Version, Code::versions> table{{
    {26, {7, 1}, {10, 1}, {0, 0}},
    {44, {10, 1}, {16, 1}, {18, 0}},
    {70, {15, 1}, {26, 1}, {22, 0}},
    {100, {20, 1}, {18, 2}, {26, 0}},
    {134, {26, 1}, {24, 2}, {30, 0}},
    {172, {18, 2}, {16, 4}, {34, 0}},
    {196, {20, 2}, {18, 4}, {22, 38}},
    {242, {24, 2}, {22, 4}, {24, 42}},
    {292, {30, 2}, {22, 5}, {26, 46}},
    {346, {18, 4}, {26, 5}, {28, 50}},
}};
constexpr std::size_t data_bytes(const Version& v, const Level& l) noexcept {
    return std::size_t{v.codewords} - std::size_t{l.ecc} * l.blocks;
}
// Text that fits: 4 bits of mode, 8 or (from version 10) 16 bits of length.
constexpr std::size_t room(std::size_t version, const Level& l) noexcept {
    return data_bytes(table[version - 1], l) - (version < 10 ? 2 : 3);
}

constexpr std::uint8_t multiply(std::uint8_t a, std::uint8_t b) noexcept {  // GF(256), 0x11D
    unsigned product = 0;
    for (int i = 7; i >= 0; --i) {
        product = (product << 1) ^ ((product >> 7) * 0x11Du);
        product ^= ((b >> i) & 1u) * a;
    }
    return static_cast<std::uint8_t>(product);
}
using Ecc = std::array<std::uint8_t, 30>;
// Generator polynomial of the given degree, highest term left out.
inline Ecc generator(std::size_t degree) noexcept {
    Ecc g{};
    g[degree - 1] = 1;
    std::uint8_t root = 1;
    for (std::size_t i = 0; i < degree; ++i) {
        for (std::size_t j = 0; j < degree; ++j) {
            g[j] = multiply(g[j], root);
            if (j + 1 < degree) g[j] ^= g[j + 1];
        }
        root = multiply(root, 2);
    }
    return g;
}
inline Ecc remainder(const std::uint8_t* data, std::size_t n, const Ecc& g,
                     std::size_t degree) noexcept {
    Ecc r{};
    for (std::size_t k = 0; k < n; ++k) {
        const auto factor = static_cast<std::uint8_t>(data[k] ^ r[0]);
        std::copy(r.begin() + 1, r.begin() + static_cast<std::ptrdiff_t>(degree), r.begin());
        r[degree - 1] = 0;
        for (std::size_t i = 0; i < degree; ++i)
            r[i] ^= multiply(g[i], factor);
    }
    return r;
}

struct Frame {
    std::size_t version, size;
    // True for modules that carry no data: patterns, timing, format, version.
    bool reserved(std::size_t x, std::size_t y) const noexcept {
        if (x == 6 || y == 6) return true;
        if (y < 9 && (x < 9 || x >= size - 8)) return true;
        if (x < 9 && y >= size - 8) return true;
        if (version >= 7 && ((x < 6 && y >= size - 11) || (y < 6 && x >= size - 11))) return true;
        return near_alignment(x, y);
    }
    bool near_alignment(std::size_t x, std::size_t y) const noexcept {
        std::size_t cx = 0, cy = 0;
        return alignment(x, cx) && alignment(y, cy) && !corner(cx, cy);
    }
    // The alignment centre within two modules of `v`, if any.
    bool alignment(std::size_t v, std::size_t& centre) const noexcept {
        const auto& a = table[version - 1].align;
        for (const std::size_t c : {std::size_t{6}, std::size_t{a[0]}, std::size_t{a[1]}})
            if (c && a[0] && v + 2 >= c && v <= c + 2) {
                centre = c;
                return true;
            }
        return false;
    }
    bool corner(std::size_t cx, std::size_t cy) const noexcept {  // taken by a finder pattern
        return (cx == 6 && cy == 6) || (cx == 6 && cy == size - 7) || (cx == size - 7 && cy == 6);
    }
};
constexpr std::size_t distance(std::size_t a, std::size_t b) noexcept {
    return a > b ? a - b : b - a;
}
inline void patterns(Code& c, const Frame& f) noexcept {
    const std::size_t n = f.size;
    for (std::size_t i = 0; i < n; ++i) {
        c.set(6, i, i % 2 == 0);
        c.set(i, 6, i % 2 == 0);
    }
    for (const auto& [cx, cy] :
         {std::array<std::size_t, 2>{3, 3}, {n - 4, std::size_t{3}}, {std::size_t{3}, n - 4}})
        for (std::size_t y = cy < 4 ? 0 : cy - 4; y <= cy + 4 && y < n; ++y)
            for (std::size_t x = cx < 4 ? 0 : cx - 4; x <= cx + 4 && x < n; ++x) {
                const auto d = std::max(distance(x, cx), distance(y, cy));
                c.set(x, y, d != 2 && d != 4);
            }
    for (std::size_t y = 0; y < n; ++y)
        for (std::size_t x = 0; x < n; ++x) {
            std::size_t cx = 0, cy = 0;
            if (f.alignment(x, cx) && f.alignment(y, cy) && !f.corner(cx, cy))
                c.set(x, y, std::max(distance(x, cx), distance(y, cy)) != 1);
        }
    if (f.version >= 7) {
        unsigned rem = static_cast<unsigned>(f.version);
        for (int i = 0; i < 12; ++i)
            rem = (rem << 1) ^ ((rem >> 11) * 0x1F25u);
        const unsigned word = static_cast<unsigned>(f.version) << 12 | rem;
        for (std::size_t i = 0; i < 18; ++i) {
            const bool dark = word >> i & 1u;
            c.set(n - 11 + i % 3, i / 3, dark);
            c.set(i / 3, n - 11 + i % 3, dark);
        }
    }
}
inline void format(Code& c, bool medium, unsigned mask) noexcept {
    const std::size_t n = c.size;
    const unsigned data = (medium ? 0u : 1u) << 3 | mask;
    unsigned rem = data;
    for (int i = 0; i < 10; ++i)
        rem = (rem << 1) ^ ((rem >> 9) * 0x537u);
    const unsigned word = (data << 10 | rem) ^ 0x5412u;
    const auto bit = [&](unsigned i) { return (word >> i & 1u) != 0; };
    for (unsigned i = 0; i < 6; ++i)
        c.set(8, i, bit(i));
    c.set(8, 7, bit(6));
    c.set(8, 8, bit(7));
    c.set(7, 8, bit(8));
    for (unsigned i = 9; i < 15; ++i)
        c.set(14 - i, 8, bit(i));
    for (unsigned i = 0; i < 8; ++i)
        c.set(n - 1 - i, 8, bit(i));
    for (unsigned i = 8; i < 15; ++i)
        c.set(8, n - 15 + i, bit(i));
    c.set(8, n - 8, true);
}
constexpr bool masked(unsigned mask, std::size_t x, std::size_t y) noexcept {
    switch (mask) {
        case 0:
            return (x + y) % 2 == 0;
        case 1:
            return y % 2 == 0;
        case 2:
            return x % 3 == 0;
        case 3:
            return (x + y) % 3 == 0;
        case 4:
            return (x / 3 + y / 2) % 2 == 0;
        case 5:
            return x * y % 2 + x * y % 3 == 0;
        case 6:
            return (x * y % 2 + x * y % 3) % 2 == 0;
        default:
            return ((x + y) % 2 + x * y % 3) % 2 == 0;
    }
}
inline void apply(Code& c, const Frame& f, unsigned mask) noexcept {
    for (std::size_t y = 0; y < f.size; ++y)
        for (std::size_t x = 0; x < f.size; ++x)
            if (masked(mask, x, y) && !f.reserved(x, y)) c.set(x, y, !c.at(x, y));
}
// The standard's penalty rules: long runs, 2 x 2 blocks, shapes that look like
// a finder pattern, and an uneven share of dark modules.
inline unsigned penalty(const Code& c) noexcept {
    const std::size_t n = c.size;
    unsigned total = 0, dark = 0;
    for (const bool rows : {true, false})
        for (std::size_t a = 0; a < n; ++a) {
            unsigned run = 0, window = 0;
            bool last = false;
            for (std::size_t b = 0; b < n; ++b) {
                const bool m = rows ? c.at(b, a) : c.at(a, b);
                run = b && m == last ? run + 1 : 1;
                last = m;
                if (run == 5)
                    total += 3;
                else if (run > 5)
                    ++total;
                window = (window << 1 | m) & 0x7FFu;
                if (b >= 10 && (window == 0x05Du || window == 0x5D0u)) total += 40;
                if (rows) dark += m;
            }
        }
    for (std::size_t y = 0; y + 1 < n; ++y)
        for (std::size_t x = 0; x + 1 < n; ++x) {
            const bool m = c.at(x, y);
            if (m == c.at(x + 1, y) && m == c.at(x, y + 1) && m == c.at(x + 1, y + 1)) total += 3;
        }
    const auto cells = static_cast<unsigned>(n * n);
    const unsigned off = dark * 20 > cells * 10 ? dark * 20 - cells * 10 : cells * 10 - dark * 20;
    return total + off / cells * 10;
}
}  // namespace detail

// Makes the code for `text`; false (and an empty code) when it does not fit.
inline bool encode(std::string_view text, Code& out) noexcept {
    using namespace detail;
    out = Code{};
    std::size_t version = 1;
    while (version <= Code::versions && text.size() > room(version, table[version - 1].low))
        ++version;
    if (text.empty() || version > Code::versions) return false;
    const auto& v = table[version - 1];
    const bool medium = text.size() <= room(version, v.medium);
    const Level level = medium ? v.medium : v.low;
    const std::size_t capacity = data_bytes(v, level);

    // Mode 4 (bytes), length, text and an end mark, all half a byte off.
    std::array<std::uint8_t, 274> data{};
    std::size_t used = 0;
    unsigned carry = 4;
    const auto put = [&](std::uint8_t b) {
        data[used++] = static_cast<std::uint8_t>(carry << 4 | b >> 4);
        carry = b & 15u;
    };
    if (version >= 10) put(static_cast<std::uint8_t>(text.size() >> 8));
    put(static_cast<std::uint8_t>(text.size()));
    for (const char ch : text)
        put(static_cast<std::uint8_t>(ch));
    data[used++] = static_cast<std::uint8_t>(carry << 4);
    for (std::uint8_t pad = 0xEC; used < capacity; pad ^= 0xEC ^ 0x11)
        data[used++] = pad;

    // Blocks: the last ones hold one data byte more. Bytes of all blocks are
    // interleaved, data first, then error correction.
    const std::size_t blocks = level.blocks, base = capacity / blocks,
                      longer = capacity % blocks;  // number of longer blocks
    const auto start = [&](std::size_t b) {
        return b * base + (b > blocks - longer ? b - (blocks - longer) : 0);
    };
    const auto length = [&](std::size_t b) { return base + (b >= blocks - longer ? 1 : 0); };
    std::array<Ecc, 5> ecc{};
    const Ecc g = generator(level.ecc);
    for (std::size_t b = 0; b < blocks; ++b)
        ecc[b] = remainder(data.data() + start(b), length(b), g, level.ecc);

    out.size = static_cast<std::uint8_t>(17 + 4 * version);
    const Frame f{version, out.size};
    patterns(out, f);
    // Zigzag upwards and downwards in pairs of columns, from the right.
    std::size_t i = 0, b = 0;  // byte i of block b
    bool data_part = true;
    unsigned byte = 0, left = 0;
    const auto next = [&]() -> bool {
        if (!left) {
            for (;;) {
                if (b == blocks) {
                    b = 0;
                    ++i;
                }
                if (data_part && i == base + (longer ? 1 : 0)) {
                    data_part = false;
                    i = 0;
                }
                if (!data_part && i == level.ecc) return false;  // remainder bits
                const std::size_t block = b++;
                if (data_part && i >= length(block)) continue;
                byte = data_part ? data[start(block) + i] : ecc[block][i];
                break;
            }
            left = 8;
        }
        return byte >> --left & 1u;
    };
    for (std::size_t right = f.size - 1; right < f.size; right = right == 8 ? 5 : right - 2)
        for (std::size_t step = 0; step < f.size; ++step)
            for (std::size_t j = 0; j < 2; ++j) {
                const std::size_t x = right - j;
                const bool up = ((right + (right < 6 ? 1 : 0)) & 2) == 0;
                const std::size_t y = up ? f.size - 1 - step : step;
                if (!f.reserved(x, y)) out.set(x, y, next());
            }

    unsigned best = 0, lowest = ~0u;
    for (unsigned mask = 0; mask < 8; ++mask) {
        apply(out, f, mask);
        format(out, medium, mask);
        const auto score = penalty(out);
        if (score < lowest) {
            lowest = score;
            best = mask;
        }
        apply(out, f, mask);  // off again
    }
    apply(out, f, best);
    format(out, medium, best);
    return true;
}
}  // namespace meshable::ui::qr
