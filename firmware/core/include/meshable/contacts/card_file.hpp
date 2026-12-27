#pragma once
// The container of the files Meshable keeps on an SD card (v0.1.236 for the
// identity, v0.1.252 for conversations). Each is there twice: generation N is
// written to copy N % 2, so the other copy stays the last good one, and the
// newest valid copy is read.
//   magic (4) | version | 3 zero bytes | generation u32 LE | payload length
//   u32 LE | payload | CRC-32 of everything before it.
#include "wire.hpp"
#include <cstdint>
#include <cstring>

namespace meshable::contacts::card_file {

struct Kind {
    char magic[5];
    std::size_t payload_max;
    std::uint8_t version;  // what this firmware writes; it reads all before it
};
inline constexpr std::size_t header = 16, trailer = 4;

inline std::uint32_t get32(const std::uint8_t* p) noexcept {
    return std::uint32_t(p[0]) | std::uint32_t(p[1]) << 8 | std::uint32_t(p[2]) << 16 |
           std::uint32_t(p[3]) << 24;
}
inline void put32(std::uint8_t* p, std::uint32_t v) noexcept {
    for (int i = 0; i < 4; ++i)
        p[i] = static_cast<std::uint8_t>(v >> (8 * i));
}

// newer: whole, but in a format this firmware does not know. Left alone.
enum class Check : std::uint8_t { damaged, newer, ok };
struct File {
    Check state{Check::damaged};
    std::uint32_t generation{};
    const std::uint8_t* payload{};  // points into the file
    std::size_t length{};
    std::uint8_t version{};
};
// A newer format may allow more than this one: its length is only compared
// with the file's own size.
inline File read(const Kind& kind, const std::uint8_t* f, std::size_t n) noexcept {
    if (!f || n < header + trailer || std::memcmp(f, kind.magic, 4) != 0) return {};
    const std::size_t length = get32(f + 12);
    if (length != n - header - trailer) return {};
    if (crc32(f, header + length) != get32(f + header + length)) return {};
    if (!f[4] || f[4] > kind.version) return {Check::newer, 0, nullptr, 0, 0};
    if (length > kind.payload_max) return {};
    return {Check::ok, get32(f + 8), f + header, length, f[4]};
}
// Completes a file whose payload already stands at `out + header`; returns the
// whole length, or 0 when it does not fit.
inline std::size_t finish(const Kind& kind, std::uint8_t* out, std::size_t capacity,
                          std::uint32_t generation, std::size_t length) noexcept {
    if (!out || length > kind.payload_max || capacity < header + length + trailer) return 0;
    std::memset(out, 0, header);
    std::memcpy(out, kind.magic, 4);
    out[4] = kind.version;
    put32(out + 8, generation);
    put32(out + 12, static_cast<std::uint32_t>(length));
    put32(out + header + length, crc32(out, header + length));
    return header + length + trailer;
}

}  // namespace meshable::contacts::card_file
