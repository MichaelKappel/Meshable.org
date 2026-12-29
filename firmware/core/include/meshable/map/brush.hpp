#pragma once
// Areas and lines with soft edges, on a sheet of 256 x 256 pixels (v0.1.259):
// what a street map is drawn with. The colour goes on when all of one kind have
// been put down, so two streets that cross leave no seam.
//
// Two layers of notes, both in memory the caller gives (`brush_room` bytes):
//   area  how much of each pixel lies inside, by the edges of the shapes
//   mask  how much of each pixel the lines cover, the most of any of them
// For each row it is known how far they reach, so nothing else is looked at:
// on the device this memory is slow.
#include "../ui/theme.hpp"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace meshable::map {

inline constexpr int sheet_px = 256;
inline constexpr std::size_t brush_room =
    (sheet_px + 2) * sheet_px * sizeof(std::int16_t) + sheet_px * sheet_px;

// `w`: how much of `b`, from 0 to 32.
inline ui::Pixel blend(ui::Pixel a, ui::Pixel b, unsigned w) noexcept {
    constexpr std::uint32_t apart = 0x07e0f81f;  // green on its own, away from the others
    const std::uint32_t x = (a | std::uint32_t{a} << 16) & apart,
                        y = (b | std::uint32_t{b} << 16) & apart;
    const std::uint32_t z = (x + ((y - x) * w >> 5)) & apart;
    return static_cast<ui::Pixel>(z | z >> 16);
}

class Brush {
public:
    // Points are given in 64ths of a pixel.
    static constexpr int fine = 64, full = sheet_px * fine;

    // `room`: brush_room bytes, on an even address.
    explicit Brush(std::uint8_t* room) noexcept
        : area_(reinterpret_cast<std::int16_t*>(room)),
          mask_(room + (sheet_px + 2) * sheet_px * sizeof(std::int16_t)) {
        clean();
    }
    // After somebody else has used the memory.
    void clean() noexcept {
        std::memset(area_, 0, brush_room);
        clear_area();
        clear_mask();
    }

    // ---- areas ------------------------------------------------------------------
    // One edge of a closed line. In any order; the shape is what they enclose.
    void edge(int x0, int y0, int x1, int y1) noexcept {
        if (y0 == y1) return;
        int way = 1;
        if (y0 > y1) {
            std::swap(x0, x1);
            std::swap(y0, y1);
            way = -1;
        }
        if (y1 <= 0 || y0 >= full || (x0 >= full && x1 >= full)) return;
        if (x0 <= 0 && x1 <= 0) x0 = x1 = 0;  // what lies left of the sheet counts from its edge
        // As parts of a pixel, not as whole numbers: broken data may be any distance apart.
        const float lean = (static_cast<float>(x1) - static_cast<float>(x0)) /
                           (static_cast<float>(y1) - static_cast<float>(y0));
        float x = static_cast<float>(x0);
        if (y0 < 0) {
            x -= lean * static_cast<float>(y0);
            y0 = 0;
        }
        y1 = std::min(y1, full);
        for (int row = y0 / fine; y0 < y1; ++row) {
            const int down = std::min((row + 1) * fine, y1) - y0;
            const float next = x + lean * static_cast<float>(down);
            cover(row, x, next, way * down);
            x = next;
            y0 += down;
        }
    }
    // Puts the colour where the shapes are, and forgets them.
    void fill(ui::Pixel colour, ui::Pixel* out, std::size_t line) noexcept {
        for (int row = top_; row < bottom_; ++row) {
            auto* a = area_ + row * (sheet_px + 2);
            ui::Pixel* to = out + static_cast<std::size_t>(row) * line;
            const int last = high_[row];
            int sum = 0;
            for (int x = low_[row]; x <= last && x < sheet_px; ++x) {
                sum += a[x];
                a[x] = 0;
                if (sum) put(to[x], colour, sum);
            }
            if (sum)  // what goes on beyond the last edge
                for (int x = std::max<int>(last + 1, 0); x < sheet_px; ++x)
                    put(to[x], colour, sum);
            a[sheet_px] = a[sheet_px + 1] = 0;
            low_[row] = sheet_px + 1;
            high_[row] = -1;
        }
        top_ = sheet_px;
        bottom_ = 0;
    }
    // The same into the mask instead: letters that get a halo first.
    void to_mask() noexcept {
        for (int row = top_; row < bottom_; ++row) {
            auto* a = area_ + row * (sheet_px + 2);
            auto* m = mask_ + row * sheet_px;
            const int last = std::min<int>(high_[row], sheet_px - 1);
            int sum = 0;
            for (int x = low_[row]; x <= last; ++x) {
                sum += a[x];
                a[x] = 0;
                const int c = std::min(std::abs(sum), whole) * 255 / whole;
                if (c > m[x]) m[x] = static_cast<std::uint8_t>(c);
            }
            a[sheet_px] = a[sheet_px + 1] = 0;
            reach(row, low_[row], last);
            low_[row] = sheet_px + 1;
            high_[row] = -1;
        }
        top_ = sheet_px;
        bottom_ = 0;
    }

    // ---- lines --------------------------------------------------------------------
    // A straight piece with round ends, `wide` pixels across; in pixels.
    void line(float x0, float y0, float x1, float y1, float wide) noexcept {
        const float half = wide * 0.5f, far = half + 0.5f, size = static_cast<float>(sheet_px);
        const float low_y = std::min(y0, y1) - far, high_y = std::max(y0, y1) + far,
                    low_x = std::min(x0, x1) - far, high_x = std::max(x0, x1) + far;
        if (high_y <= 0 || low_y >= size || high_x <= 0 || low_x >= size) return;
        const int first = low_y > 0 ? static_cast<int>(low_y) : 0,
                  last = high_y < size ? static_cast<int>(high_y) : sheet_px - 1;
        const float dx = x1 - x0, dy = y1 - y0, length = std::sqrt(dx * dx + dy * dy);
        const float each = length > 1e-3f ? 1 / length : 0;
        const float ux = each > 0 ? dx * each : 1, uy = dy * each;
        // Where in a row the line can be: near it, and not beyond its ends.
        const bool level = std::abs(uy) < 1e-3f;
        const float lean = level ? 0 : ux / uy, side = level ? size * 4 : far / std::abs(uy);
        // Thinner than a pixel: fainter instead.
        const float strong = wide < 1 ? 255 * wide : 255;
        for (int row = first; row <= last; ++row) {
            const float py = static_cast<float>(row) + 0.5f - y0, at = x0 + py * lean;
            const float from = std::max({low_x, at - side, 0.0f}),
                        to = std::min({high_x, at + side, size});
            if (from > to) continue;
            const int a = static_cast<int>(from), b = std::min(static_cast<int>(to), sheet_px - 1);
            auto* m = mask_ + row * sheet_px;
            const float px = static_cast<float>(a) + 0.5f - x0;
            float off = px * uy - py * ux, along = px * ux + py * uy;
            for (int x = a; x <= b; ++x, off += uy, along += ux) {
                float d = std::abs(off);
                if (d >= far) continue;
                const float past = along < 0 ? along : along - length;
                if (along < 0 || past > 0) d = std::sqrt(d * d + past * past);
                const float c = far - d;
                if (c <= 0) continue;
                const auto v = static_cast<int>(c >= 1 ? strong : c * strong);
                if (v > m[x]) m[x] = static_cast<std::uint8_t>(v);
            }
            reach(row, a, b);
        }
    }
    // Puts the colour where the lines are. `keep`: they are used once more.
    void paint(ui::Pixel colour, ui::Pixel* out, std::size_t line, bool keep = false) noexcept {
        for (int row = mask_top_; row < mask_bottom_; ++row) {
            auto* m = mask_ + row * sheet_px;
            ui::Pixel* to = out + static_cast<std::size_t>(row) * line;
            for (int x = left_[row]; x <= right_[row]; ++x) {
                const unsigned v = m[x];
                if (!v) continue;
                to[x] = v >= 252 ? colour : blend(to[x], colour, (v + 4) >> 3);
                if (!keep) m[x] = 0;
            }
        }
        if (!keep) clear_mask();
    }

    // ---- names --------------------------------------------------------------------
    // The sheet lies on a larger picture, with its corner at left, top.
    struct Window {
        ui::Pixel* picture;
        int width, height;
        int left, top;
    };
    // Around what is in the mask, a pixel and a half wide: a name stays readable
    // on whatever it stands.
    void halo(ui::Pixel colour, const Window& w) const noexcept {
        for (int row = std::max(-w.top, mask_top_ - 2);
             row < std::min({w.height - w.top, mask_bottom_ + 2, sheet_px}); ++row) {
            if (row < 0) continue;
            int a = sheet_px, b = -1;
            for (int y = std::max(row - 2, 0); y <= std::min(row + 2, sheet_px - 1); ++y) {
                a = std::min<int>(a, left_[y]);
                b = std::max<int>(b, right_[y]);
            }
            for (int x = std::max({-w.left, a - 2, 0});
                 x <= std::min({w.width - w.left - 1, b + 2, sheet_px - 1}); ++x) {
                const unsigned near = most(row, x, 1), beyond = near >= 230 ? 0 : cross(row, x);
                const unsigned v = std::max(near, beyond * 5 / 8);
                auto& p = w.picture[(row + w.top) * w.width + x + w.left];
                if (v) p = blend(p, colour, std::min(32u, (v * 9 / 8 + 4) >> 3));
            }
        }
    }
    void paint_in(ui::Pixel colour, const Window& w) noexcept {
        for (int row = mask_top_; row < mask_bottom_; ++row) {
            auto* m = mask_ + row * sheet_px;
            const int y = row + w.top;
            for (int x = left_[row]; x <= right_[row]; ++x) {
                const unsigned v = m[x];
                const int px = x + w.left;
                m[x] = 0;
                if (!v || y < 0 || y >= w.height || px < 0 || px >= w.width) continue;
                auto& p = w.picture[y * w.width + px];
                p = blend(p, colour, (v + 4) >> 3);
            }
        }
        clear_mask();
    }

private:
    static constexpr int whole = 256;  // a pixel all inside

    static void put(ui::Pixel& p, ui::Pixel colour, int sum) noexcept {
        const int c = std::abs(sum);
        if (c >= whole - 4)
            p = colour;
        else if (c >= 4)
            p = blend(p, colour, static_cast<unsigned>(c + 4) >> 3);
    }
    // The part of a pixel's height that an edge crosses, `down` 64ths, counts for
    // all pixels to its right, and in part for those it runs through.
    void cover(int row, float xa, float xb, int down) noexcept {
        constexpr float px = 1.0f / fine;
        float a = std::min(xa, xb) * px, b = std::max(xa, xb) * px;
        if (a >= sheet_px) return;
        if (b <= 0) a = b = 0;
        const int first = a > 0 ? static_cast<int>(a) : 0,
                  last = b < sheet_px ? static_cast<int>(b) : sheet_px, c = down * (whole / fine);
        auto* to = area_ + row * (sheet_px + 2);
        if (first == last && a >= 0) {
            const float in = 1 - ((a + b) * 0.5f - static_cast<float>(first));
            const int part = static_cast<int>(static_cast<float>(c) * in);
            to[first] = static_cast<std::int16_t>(to[first] + part);
            to[first + 1] = static_cast<std::int16_t>(to[first + 1] + c - part);
        } else {
            // How much of the space left of x lies behind the edge, for x from
            // one pixel to the next. The edge itself may go on beyond the sheet.
            const float half = 0.5f / (b - a);
            const auto left_of = [a, b, half](float x) noexcept {
                return x >= b ? x - (a + b) * 0.5f : (x - a) * (x - a) * half;
            };
            float before = a < 0 ? left_of(0) : 0;
            int given = 0;
            for (int x = first; x <= last; ++x) {
                const float now = left_of(static_cast<float>(x + 1));
                const int part = static_cast<int>(static_cast<float>(c) * (now - before));
                to[x] = static_cast<std::int16_t>(to[x] + part - given);
                given = part;
                before = now;
            }
            to[last + 1] = static_cast<std::int16_t>(to[last + 1] + c - given);
        }
        low_[row] = static_cast<std::int16_t>(std::min<int>(low_[row], first));
        high_[row] = static_cast<std::int16_t>(std::max<int>(high_[row], last + 1));
        top_ = std::min(top_, row);
        bottom_ = std::max(bottom_, row + 1);
    }
    void reach(int row, int a, int b) noexcept {
        left_[row] = static_cast<std::int16_t>(std::min<int>(left_[row], a));
        right_[row] = static_cast<std::int16_t>(std::max<int>(right_[row], b));
        mask_top_ = std::min(mask_top_, row);
        mask_bottom_ = std::max(mask_bottom_, row + 1);
    }
    void clear_area() noexcept {
        for (int i = 0; i < sheet_px; ++i) {
            low_[i] = sheet_px + 1;
            high_[i] = -1;
        }
        top_ = sheet_px;
        bottom_ = 0;
    }
    void clear_mask() noexcept {
        for (int i = 0; i < sheet_px; ++i) {
            left_[i] = sheet_px;
            right_[i] = -1;
        }
        mask_top_ = sheet_px;
        mask_bottom_ = 0;
    }
    unsigned at(int row, int x) const noexcept {
        return row >= 0 && row < sheet_px && x >= 0 && x < sheet_px ? mask_[row * sheet_px + x] : 0;
    }
    unsigned most(int row, int x, int far) const noexcept {
        unsigned v = 0;
        for (int y = row - far; y <= row + far; ++y)
            for (int i = x - far; i <= x + far; ++i)
                v = std::max(v, at(y, i));
        return v;
    }
    unsigned cross(int row, int x) const noexcept {
        unsigned v = 0;
        for (int i = -1; i <= 1; ++i)
            v = std::max({v, at(row - 2, x + i), at(row + 2, x + i), at(row + i, x - 2),
                          at(row + i, x + 2)});
        return v;
    }

    std::int16_t* area_;
    std::uint8_t* mask_;
    std::int16_t low_[sheet_px], high_[sheet_px], left_[sheet_px], right_[sheet_px];
    int top_{}, bottom_{}, mask_top_{}, mask_bottom_{};
};

}  // namespace meshable::map
