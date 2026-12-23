#pragma once
// X25519 (RFC 7748) for Meshtastic PKI direct messages. A Montgomery ladder
// over 16 limbs of 16 bits, after the public-domain TweetNaCl design; no
// branch or memory access depends on secret data. Portable C++17, about
// 1.8 KB of stack per call, no allocation. Carries multiply instead of
// shifting negative values left (undefined behaviour in C++17).
#include <array>
#include <cstddef>
#include <cstdint>

namespace meshable::mesh::x25519 {

using Key = std::array<std::uint8_t, 32>;

namespace detail {
using gf = std::int64_t[16];

inline void carry(gf o) noexcept {
    for (int i = 0; i < 16; ++i) {
        o[i] += std::int64_t{1} << 16;
        const std::int64_t c =
            o[i] >>
            16;  // arithmetic shift (implementation-defined, two's complement on all targets)
        if (i < 15)
            o[i + 1] += c - 1;
        else
            o[0] += 38 * (c - 1);
        o[i] -= c * 65536;
    }
}
inline void select(gf p, gf q, std::int64_t b) noexcept {
    const std::int64_t mask = ~(b - 1);
    for (int i = 0; i < 16; ++i) {
        const std::int64_t t = mask & (p[i] ^ q[i]);
        p[i] ^= t;
        q[i] ^= t;
    }
}
inline void pack(std::uint8_t* o, const gf n) noexcept {
    gf m, t;
    for (int i = 0; i < 16; ++i)
        t[i] = n[i];
    carry(t);
    carry(t);
    carry(t);
    for (int j = 0; j < 2; ++j) {
        m[0] = t[0] - 0xffed;
        for (int i = 1; i < 15; ++i) {
            m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1);
            m[i - 1] &= 0xffff;
        }
        m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
        const std::int64_t b = (m[15] >> 16) & 1;
        m[14] &= 0xffff;
        select(t, m, 1 - b);
    }
    for (int i = 0; i < 16; ++i) {
        o[2 * i] = static_cast<std::uint8_t>(t[i] & 0xff);
        o[2 * i + 1] = static_cast<std::uint8_t>((t[i] >> 8) & 0xff);
    }
}
inline void unpack(gf o, const std::uint8_t* n) noexcept {
    for (int i = 0; i < 16; ++i)
        o[i] = n[2 * i] + (std::int64_t{n[2 * i + 1]} << 8);
    o[15] &= 0x7fff;
}
inline void add(gf o, const gf a, const gf b) noexcept {
    for (int i = 0; i < 16; ++i)
        o[i] = a[i] + b[i];
}
inline void sub(gf o, const gf a, const gf b) noexcept {
    for (int i = 0; i < 16; ++i)
        o[i] = a[i] - b[i];
}
inline void mul(gf o, const gf a, const gf b) noexcept {
    std::int64_t t[31] = {};
    for (int i = 0; i < 16; ++i)
        for (int j = 0; j < 16; ++j)
            t[i + j] += a[i] * b[j];
    for (int i = 0; i < 15; ++i)
        t[i] += 38 * t[i + 16];
    for (int i = 0; i < 16; ++i)
        o[i] = t[i];
    carry(o);
    carry(o);
}
inline void square(gf o, const gf a) noexcept {
    mul(o, a, a);
}
inline void invert(gf o, const gf in) noexcept {
    gf c;
    for (int i = 0; i < 16; ++i)
        c[i] = in[i];
    for (int a = 253; a >= 0; --a) {
        square(c, c);
        if (a != 2 && a != 4) mul(c, c, in);
    }
    for (int i = 0; i < 16; ++i)
        o[i] = c[i];
}
}  // namespace detail

// q = scalar * point (both 32 bytes, little-endian u-coordinate). The scalar
// is clamped here as RFC 7748 requires.
inline Key scalarmult(const Key& scalar, const Key& point) noexcept {
    using namespace detail;
    std::uint8_t z[32];
    for (int i = 0; i < 32; ++i)
        z[i] = scalar[static_cast<std::size_t>(i)];
    z[31] = static_cast<std::uint8_t>((z[31] & 127) | 64);
    z[0] &= 248;
    gf x, a{}, b, c{}, d{}, e, f;
    static constexpr std::int64_t k121665[16] = {0xdb41, 1};
    unpack(x, point.data());
    for (int i = 0; i < 16; ++i)
        b[i] = x[i];
    a[0] = d[0] = 1;
    for (int i = 254; i >= 0; --i) {
        const std::int64_t r = (z[i >> 3] >> (i & 7)) & 1;
        select(a, b, r);
        select(c, d, r);
        add(e, a, c);
        sub(a, a, c);
        add(c, b, d);
        sub(b, b, d);
        square(d, e);
        square(f, a);
        mul(a, c, a);
        mul(c, b, e);
        add(e, a, c);
        sub(a, a, c);
        square(b, a);
        sub(c, d, f);
        mul(a, c, k121665);
        add(a, a, d);
        mul(c, c, a);
        mul(a, d, f);
        mul(d, b, x);
        square(b, e);
        select(a, b, r);
        select(c, d, r);
    }
    invert(c, c);
    mul(a, a, c);
    Key out{};
    pack(out.data(), a);
    // Scrub the scalar copy.
    volatile std::uint8_t* wipe = z;
    for (int i = 0; i < 32; ++i)
        wipe[i] = 0;
    return out;
}

inline Key public_key(const Key& private_key) noexcept {
    Key nine{};
    nine[0] = 9;
    return scalarmult(private_key, nine);
}

// Clamps 32 random bytes into a private key as Meshtastic stores it.
inline Key private_key(const Key& random) noexcept {
    Key k = random;
    k[0] &= 248;
    k[31] = static_cast<std::uint8_t>((k[31] & 127) | 64);
    return k;
}

// True for an all-zero result (a small-order peer key); such a shared
// secret must not be used.
inline bool is_zero(const Key& k) noexcept {
    std::uint8_t acc = 0;
    for (auto b : k)
        acc = static_cast<std::uint8_t>(acc | b);
    return acc == 0;
}

}  // namespace meshable::mesh::x25519
