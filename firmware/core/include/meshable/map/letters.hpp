#pragma once
// Names on a map (v0.1.259), drawn from outlines: any size, any angle, soft
// edges, and the letters of all languages that are written with Latin ones.
#include "brush.hpp"
#include "letters_inter.hpp"

namespace meshable::map {

// The next sign of a text in UTF-8, 0 at its end. What is broken is '?'.
inline std::uint32_t next_sign(const char*& t) noexcept {
    const auto b = static_cast<unsigned char>(*t);
    if (!b) return 0;
    ++t;
    if (b < 0x80) return b;
    const unsigned more = b >= 0xf0 ? 3 : b >= 0xe0 ? 2 : b >= 0xc0 ? 1 : 0;
    if (!more) return '?';
    std::uint32_t v = b & (0x3f >> more);
    for (unsigned i = 0; i < more; ++i) {
        const auto c = static_cast<unsigned char>(*t);
        if ((c & 0xc0) != 0x80) return '?';
        v = v << 6 | (c & 0x3fu);
        ++t;
    }
    return v;
}

namespace letters {
// The bytes of a letter, or null.
inline const std::uint8_t* find(std::uint32_t sign) noexcept {
    unsigned low = 0, high = count;
    while (low < high) {
        const unsigned mid = (low + high) / 2;
        if (signs[mid] < sign)
            low = mid + 1;
        else
            high = mid;
    }
    return low < count && signs[low] == sign ? outlines + places[low] : nullptr;
}
}  // namespace letters

// A name with plain letters only, as the name of a file wants it: "Malmo" for
// Malmö. What has no plain spelling becomes a line.
inline void plain_name(const char* text, char* out, std::size_t size) noexcept {
    std::size_t n = 0;
    for (std::uint32_t c; (c = next_sign(text)) != 0 && n + 3 < size;) {
        const auto* l = c < 0x80 ? nullptr : letters::find(c);
        if (!l) {
            out[n++] = c < 0x80 ? static_cast<char>(c) : '_';
            continue;
        }
        unsigned i = 0;
        while (letters::outlines + letters::places[i] != l)
            ++i;
        out[n++] = letters::plain[2 * i];
        if (letters::plain[2 * i + 1] != ' ') out[n++] = letters::plain[2 * i + 1];
    }
    if (size) out[n] = 0;
}

// Whether every sign of a name can be drawn; a name of questions marks says less
// than none.
inline bool can_write(const char* text) noexcept {
    if (!*text) return false;
    for (std::uint32_t c; (c = next_sign(text)) != 0;)
        if (c != ' ' && !letters::find(c)) return false;
    return true;
}
// How wide it is, `size` pixels high (from one line to the next).
inline float text_width(const char* text, float size) noexcept {
    int n = 0;
    for (std::uint32_t c; (c = next_sign(text)) != 0;) {
        const auto* l = letters::find(c);
        n += l ? l[0] : letters::blank;
    }
    return static_cast<float>(n) * size / letters::steps;
}
// Puts it on the brush with its middle at x, y, along the way (ux, uy).
inline void write_text(Brush& brush, const char* text, float size, float x, float y, float ux,
                       float uy) noexcept {
    const float each = size / letters::steps * Brush::fine;
    // The middle of the small letters is a good third above the line.
    const float down = 0.36f * size;
    float along = text_width(text, size) * -0.5f;
    for (std::uint32_t c; (c = next_sign(text)) != 0;) {
        const auto* l = letters::find(c);
        if (l) {
            const float ox = (x + along * ux - down * uy) * Brush::fine,
                        oy = (y + along * uy + down * ux) * Brush::fine;
            const auto* p = l + 2;
            for (unsigned line = l[1]; line; --line) {
                const unsigned n = *p++;
                int fx = 0, fy = 0, px = 0, py = 0;
                for (unsigned i = 0; i < n; ++i, p += 2) {
                    const auto gx = static_cast<float>(static_cast<std::int8_t>(p[0])) * each,
                               gy = static_cast<float>(static_cast<std::int8_t>(p[1])) * each;
                    const int qx = static_cast<int>(ox + gx * ux + gy * uy),
                              qy = static_cast<int>(oy + gx * uy - gy * ux);
                    if (i)
                        brush.edge(px, py, qx, qy);
                    else
                        fx = qx, fy = qy;
                    px = qx;
                    py = qy;
                }
                brush.edge(px, py, fx, fy);
            }
        }
        along += static_cast<float>(l ? l[0] : letters::blank) * size / letters::steps;
    }
}

}  // namespace meshable::map
