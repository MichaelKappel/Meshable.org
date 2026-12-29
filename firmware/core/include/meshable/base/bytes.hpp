#pragma once
// Numbers in bytes, and the check sum of saved records (v0.1.262). The only
// place in this source that puts a number together from bytes.
#include <cstddef>
#include <cstdint>

namespace meshable::base {

// The first `n` bytes at `p`, the lowest first ("little endian").
template <class T>
constexpr T little(const std::uint8_t* p, std::size_t n = sizeof(T)) noexcept {
    std::uint64_t v = 0;
    while (n--)
        v = v << 8 | p[n];
    return static_cast<T>(v);
}
template <class T>
constexpr void put_little(std::uint8_t* p, T value) noexcept {
    auto v = static_cast<std::uint64_t>(value);
    for (std::size_t i = 0; i < sizeof(T); ++i, v >>= 8)
        p[i] = static_cast<std::uint8_t>(v);
}
// The highest first ("big endian").
template <class T>
constexpr T big(const std::uint8_t* p) noexcept {
    std::uint64_t v = 0;
    for (std::size_t i = 0; i < sizeof(T); ++i)
        v = v << 8 | p[i];
    return static_cast<T>(v);
}
template <class T>
constexpr void put_big(std::uint8_t* p, T value) noexcept {
    auto v = static_cast<std::uint64_t>(value);
    for (std::size_t i = sizeof(T); i--; v >>= 8)
        p[i] = static_cast<std::uint8_t>(v);
}
constexpr std::uint32_t little32(const std::uint8_t* p) noexcept {
    return little<std::uint32_t>(p);
}
constexpr void put_little32(std::uint8_t* p, std::uint32_t v) noexcept {
    put_little(p, v);
}

// IEEE 802.3 CRC-32 (reflected, poly 0xEDB88320) for storage integrity only.
// It detects torn or corrupted records; it is not authentication.
constexpr std::uint32_t crc32(const std::uint8_t* data, std::size_t size) noexcept {
    std::uint32_t crc = ~0u;
    for (std::size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b)
            crc = (crc >> 1) ^ ((crc & 1u) ? 0xedb88320u : 0u);
    }
    return ~crc;
}
// Whether any byte is not zero: a key or a number that was really set.
template <class Bytes>
constexpr bool nonzero(const Bytes& bytes) noexcept {
    for (const auto b : bytes)
        if (b != 0) return true;
    return false;
}

}  // namespace meshable::base
