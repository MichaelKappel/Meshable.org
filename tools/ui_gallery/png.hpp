#pragma once
// Minimal PNG writer (stored deflate, no compression): RGB565 rows in, PNG out.
#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

namespace gallery {
inline std::uint32_t crc32(const std::uint8_t* p, std::size_t n, std::uint32_t c = 0xffffffffu) {
    for (std::size_t i = 0; i < n; ++i) {
        c ^= p[i];
        for (int k = 0; k < 8; ++k) c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1u)));
    }
    return c;
}
inline void be(std::vector<std::uint8_t>& v, std::uint32_t x) {
    for (int s = 24; s >= 0; s -= 8) v.push_back(static_cast<std::uint8_t>(x >> s));
}
inline void chunk(std::vector<std::uint8_t>& out, const char* type, const std::vector<std::uint8_t>& data) {
    be(out, static_cast<std::uint32_t>(data.size()));
    std::vector<std::uint8_t> body(type, type + 4);
    body.insert(body.end(), data.begin(), data.end());
    out.insert(out.end(), body.begin(), body.end());
    be(out, crc32(body.data(), body.size()) ^ 0xffffffffu);
}
// pixels: width*height RGB565; scale: integer upscale (nearest).
inline bool write_png(const std::string& path, const std::uint16_t* pixels, unsigned width, unsigned height,
                      unsigned scale = 1) {
    const unsigned w = width * scale, h = height * scale;
    std::vector<std::uint8_t> raw;
    raw.reserve((w * 3 + 1) * h);
    for (unsigned y = 0; y < h; ++y) {
        raw.push_back(0);
        for (unsigned x = 0; x < w; ++x) {
            const std::uint16_t p = pixels[(y / scale) * width + x / scale];
            const unsigned r = (p >> 11) & 31, g = (p >> 5) & 63, b = p & 31;
            raw.push_back(static_cast<std::uint8_t>((r << 3) | (r >> 2)));
            raw.push_back(static_cast<std::uint8_t>((g << 2) | (g >> 4)));
            raw.push_back(static_cast<std::uint8_t>((b << 3) | (b >> 2)));
        }
    }
    std::vector<std::uint8_t> z{0x78, 0x01};
    std::uint32_t a = 1, b2 = 0;
    for (std::uint8_t c : raw) {
        a = (a + c) % 65521;
        b2 = (b2 + a) % 65521;
    }
    for (std::size_t off = 0; off < raw.size() || off == 0;) {
        const std::size_t n = std::min<std::size_t>(65535, raw.size() - off);
        const bool last = off + n >= raw.size();
        z.push_back(last ? 1 : 0);
        z.push_back(static_cast<std::uint8_t>(n));
        z.push_back(static_cast<std::uint8_t>(n >> 8));
        z.push_back(static_cast<std::uint8_t>(~n));
        z.push_back(static_cast<std::uint8_t>(~n >> 8));
        z.insert(z.end(), raw.begin() + static_cast<long>(off), raw.begin() + static_cast<long>(off + n));
        off += n;
        if (last) break;
    }
    be(z, (b2 << 16) | a);
    std::vector<std::uint8_t> out{0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'}, ihdr;
    be(ihdr, w);
    be(ihdr, h);
    ihdr.insert(ihdr.end(), {8, 2, 0, 0, 0});
    chunk(out, "IHDR", ihdr);
    chunk(out, "IDAT", z);
    chunk(out, "IEND", {});
    std::ofstream f(path, std::ios::binary);
    f.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
    return static_cast<bool>(f);
}
}  // namespace gallery
