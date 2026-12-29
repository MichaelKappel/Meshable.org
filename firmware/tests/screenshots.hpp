#pragma once
// A device's screen in memory (v0.1.262): painted, told apart by a number, and
// written as a picture into MESHABLE_SCREENSHOTS=<dir> to look at.
#include "meshable/ui/render.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

namespace sim {
using namespace meshable;

inline std::uint32_t fnv(const std::vector<ui::Pixel>& px) {
    std::uint32_t h = 2166136261u;
    for (const auto p : px) {
        h ^= p;
        h *= 16777619u;
    }
    return h;
}

// Paints laid-out rows exactly as a device does, footer left as surface.
inline std::vector<ui::Pixel> paint(const ui::Tier& tier, const ui::Screen& s) {
    std::vector<ui::Pixel> px(std::size_t{tier.width} * tier.height, ui::night.surface);
    for (std::size_t r = 0; r < s.count && r < tier.rows; ++r)
        ui::render_row(tier, ui::night, std::string_view(s.rows[r].text.data()), s.rows[r].role, 0,
                       tier.cell_h, px.data() + r * tier.cell_h * tier.width, s.tone);
    return px;
}

inline void dump(const char* name, const ui::Tier& tier, const std::vector<ui::Pixel>& px) {
    const char* dir = std::getenv("MESHABLE_SCREENSHOTS");
    if (!dir) return;
    const std::string path = std::string(dir) + "/" + name + ".ppm";
    if (FILE* f = std::fopen(path.c_str(), "wb")) {
        std::fprintf(f, "P6\n%u %u\n255\n", tier.width, tier.height);
        for (const auto p : px) {
            const unsigned char rgb[3] = {static_cast<unsigned char>((p >> 11) << 3),
                                          static_cast<unsigned char>(((p >> 5) & 63) << 2),
                                          static_cast<unsigned char>((p & 31) << 3)};
            std::fwrite(rgb, 1, 3, f);
        }
        std::fclose(f);
    }
}

}  // namespace sim
