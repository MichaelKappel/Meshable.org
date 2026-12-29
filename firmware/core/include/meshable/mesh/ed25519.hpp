#pragma once
// Ed25519 (RFC 8032) and the Ed25519-to-X25519 key exchange MeshCore uses
// for its node identities (v0.1.232). Field arithmetic is shared with
// x25519.hpp (TweetNaCl style, public domain origin); the group law, scalar
// reduction and signing follow TweetNaCl. Curve constants that are easy to
// mistype (d, sqrt(-1)) are computed from their definitions at first use.
// Keys are MeshCore's: a 64-byte expanded private key (SHA-512 of a 32-byte
// seed, first half clamped) and a 32-byte public key. Not constant-time in
// every branch of verification; signing and key exchange do not branch on
// secrets.
#include "meshable/mesh/sha2.hpp"
#include "meshable/mesh/x25519.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace meshable::mesh {

namespace ed25519 {

using PublicKey = std::array<std::uint8_t, 32>;
using PrivateKey = std::array<std::uint8_t, 64>;  // MeshCore's expanded key
using Signature = std::array<std::uint8_t, 64>;
using Seed = std::array<std::uint8_t, 32>;

namespace detail {
using x25519::detail::gf;
using namespace x25519::detail;

inline void set(gf r, const gf a) noexcept {
    for (int i = 0; i < 16; ++i)
        r[i] = a[i];
}
inline void zero(gf r) noexcept {
    for (int i = 0; i < 16; ++i)
        r[i] = 0;
}
inline void one(gf r) noexcept {
    zero(r);
    r[0] = 1;
}
inline int parity(const gf a) noexcept {
    std::uint8_t d[32];
    pack(d, a);
    return d[0] & 1;
}
inline bool equal(const gf a, const gf b) noexcept {
    std::uint8_t c[32], d[32];
    pack(c, a);
    pack(d, b);
    return std::memcmp(c, d, 32) == 0;
}
// a^(2^252 - 3), for square roots.
inline void pow2523(gf o, const gf in) noexcept {
    gf c;
    set(c, in);
    for (int a = 250; a >= 0; --a) {
        square(c, c);
        if (a != 1) mul(c, c, in);
    }
    set(o, c);
}

struct Constants {
    gf d, d2, i;  // d = -121665/121666, 2d, sqrt(-1)
    Constants() noexcept {
        gf num{}, den{}, t{};
        num[0] = 121665;
        zero(t);
        sub(num, t, num);  // -121665
        den[0] = 121666 & 0xffff;
        den[1] = 121666 >> 16;
        invert(t, den);
        mul(d, num, t);
        add(d2, d, d);
        // sqrt(-1) = 2^((p-1)/4); (p-1)/4 = 2^253 - 5: bits 252..0 all set but bit 2.
        gf two{}, r;
        two[0] = 2;
        one(r);
        for (int bit = 252; bit >= 0; --bit) {
            square(r, r);
            if (bit != 2) mul(r, r, two);
        }
        set(i, r);
    }
};
inline const Constants& constants() noexcept {
    static const Constants c;
    return c;
}

using Point = gf[4];  // extended coordinates X, Y, Z, T

inline void point_add(Point p, const Point q) noexcept {
    const auto& k = constants();
    gf a, b, c, d, t, e, f, g, h;
    sub(a, p[1], p[0]);
    sub(t, q[1], q[0]);
    mul(a, a, t);
    add(b, p[0], p[1]);
    add(t, q[0], q[1]);
    mul(b, b, t);
    mul(c, p[3], q[3]);
    mul(c, c, k.d2);
    mul(d, p[2], q[2]);
    add(d, d, d);
    sub(e, b, a);
    sub(f, d, c);
    add(g, d, c);
    add(h, b, a);
    mul(p[0], e, f);
    mul(p[1], h, g);
    mul(p[2], g, f);
    mul(p[3], e, h);
}
inline void point_swap(Point p, Point q, std::int64_t b) noexcept {
    for (int i = 0; i < 4; ++i)
        select(p[i], q[i], b);
}
inline void point_pack(std::uint8_t* r, Point p) noexcept {
    gf tx, ty, zi;
    invert(zi, p[2]);
    mul(tx, p[0], zi);
    mul(ty, p[1], zi);
    pack(r, ty);
    r[31] = static_cast<std::uint8_t>(r[31] ^ (parity(tx) << 7));
}
inline void scalarmult(Point p, Point q, const std::uint8_t* s) noexcept {
    zero(p[0]);
    one(p[1]);
    one(p[2]);
    zero(p[3]);
    for (int i = 255; i >= 0; --i) {
        const std::int64_t b = (s[i / 8] >> (i & 7)) & 1;
        point_swap(p, q, b);
        point_add(q, p);
        point_add(p, p);
        point_swap(p, q, b);
    }
}
// Decodes a point and negates it (TweetNaCl unpackneg); false if invalid.
inline bool unpack_negated(Point r, const std::uint8_t* p) noexcept {
    const auto& k = constants();
    gf t, chk, num, den, den2, den4, den6;
    one(r[2]);
    unpack(r[1], p);
    square(num, r[1]);
    mul(den, num, k.d);
    sub(num, num, r[2]);
    add(den, r[2], den);
    square(den2, den);
    square(den4, den2);
    mul(den6, den4, den2);
    mul(t, den6, num);
    mul(t, t, den);
    pow2523(t, t);
    mul(t, t, num);
    mul(t, t, den);
    mul(t, t, den);
    mul(r[0], t, den);
    square(chk, r[0]);
    mul(chk, chk, den);
    if (!equal(chk, num)) mul(r[0], r[0], k.i);
    square(chk, r[0]);
    mul(chk, chk, den);
    if (!equal(chk, num)) return false;
    if (parity(r[0]) == (p[31] >> 7)) {
        gf z{};
        sub(r[0], z, r[0]);
    }
    mul(r[3], r[0], r[1]);
    return true;
}
inline void base_point(Point b) noexcept {
    static const struct Base {
        gf x, y;
        Base() noexcept {
            std::uint8_t enc[32];
            enc[0] = 0x58;
            for (int i = 1; i < 32; ++i)
                enc[i] = 0x66;
            Point n;
            (void)unpack_negated(n, enc);
            gf z{};
            sub(x, z, n[0]);  // undo the negation
            set(y, n[1]);
        }
    } base;
    set(b[0], base.x);
    set(b[1], base.y);
    one(b[2]);
    mul(b[3], base.x, base.y);
}
inline void scalarbase(Point p, const std::uint8_t* s) noexcept {
    Point q;
    base_point(q);
    scalarmult(p, q, s);
}

inline constexpr std::int64_t L[32] = {
    0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58, 0xd6, 0x9c, 0xf7, 0xa2, 0xde, 0xf9, 0xde, 0x14,
    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0x10};
inline void mod_l(std::uint8_t* r, std::int64_t x[64]) noexcept {
    std::int64_t carry;
    int i, j;
    for (i = 63; i >= 32; --i) {
        carry = 0;
        for (j = i - 32; j < i - 12; ++j) {
            x[j] += carry - 16 * x[i] * L[j - (i - 32)];
            carry = (x[j] + 128) >> 8;
            x[j] -= carry * 256;
        }
        x[j] += carry;
        x[i] = 0;
    }
    carry = 0;
    for (j = 0; j < 32; ++j) {
        x[j] += carry - (x[31] >> 4) * L[j];
        carry = x[j] >> 8;
        x[j] &= 255;
    }
    for (j = 0; j < 32; ++j)
        x[j] -= carry * L[j];
    for (i = 0; i < 32; ++i) {
        x[i + 1] += x[i] >> 8;
        r[i] = static_cast<std::uint8_t>(x[i] & 255);
    }
}
inline void reduce(std::uint8_t* r) noexcept {
    std::int64_t x[64];
    for (int i = 0; i < 64; ++i)
        x[i] = r[i];
    for (int i = 0; i < 64; ++i)
        r[i] = 0;
    mod_l(r, x);
}
inline Sha512::Digest hash(
    std::initializer_list<std::pair<const std::uint8_t*, std::size_t>> parts) noexcept {
    Sha512 h;
    for (const auto& p : parts)
        h.update(p.first, p.second);
    return h.finish();
}
}  // namespace detail

// MeshCore's keypair from a 32-byte seed (orlp ed25519_create_keypair).
inline void keypair(const Seed& seed, PublicKey& pub, PrivateKey& prv) noexcept {
    const auto h = detail::hash({{seed.data(), seed.size()}});
    std::memcpy(prv.data(), h.data(), 64);
    prv[0] &= 248;
    prv[31] &= 63;
    prv[31] |= 64;
    detail::Point a;
    detail::scalarbase(a, prv.data());
    detail::point_pack(pub.data(), a);
}

inline Signature sign(const PrivateKey& prv, const PublicKey& pub, const std::uint8_t* msg,
                      std::size_t size) noexcept {
    using namespace detail;
    auto r = hash({{prv.data() + 32, 32}, {msg, size}});
    reduce(r.data());
    Point p;
    scalarbase(p, r.data());
    Signature sig{};
    point_pack(sig.data(), p);
    auto h = hash({{sig.data(), 32}, {pub.data(), 32}, {msg, size}});
    reduce(h.data());
    std::int64_t x[64]{};
    for (int i = 0; i < 32; ++i)
        x[i] = r[static_cast<std::size_t>(i)];
    for (int i = 0; i < 32; ++i)
        for (int j = 0; j < 32; ++j)
            x[i + j] +=
                h[static_cast<std::size_t>(i)] * std::int64_t{prv[static_cast<std::size_t>(j)]};
    mod_l(sig.data() + 32, x);
    return sig;
}

inline bool verify(const PublicKey& pub, const std::uint8_t* msg, std::size_t size,
                   const std::uint8_t* sig) noexcept {
    using namespace detail;
    if (sig[63] & 0xe0) return false;  // S must be below 2^253 (reject the obvious malleability)
    Point q;
    if (!unpack_negated(q, pub.data())) return false;
    auto h = hash({{sig, 32}, {pub.data(), 32}, {msg, size}});
    reduce(h.data());
    Point p;
    scalarmult(p, q, h.data());
    Point s;
    scalarbase(s, sig + 32);
    point_add(p, s);
    std::uint8_t t[32];
    point_pack(t, p);
    return std::memcmp(t, sig, 32) == 0;
}

// MeshCore's shared secret (orlp ed25519_key_exchange): the other node's
// Edwards y becomes the Montgomery u = (1 + y) / (1 - y), then X25519 with
// our clamped private scalar. False for an all-zero result.
inline bool key_exchange(const PrivateKey& prv, const PublicKey& other, x25519::Key& out) noexcept {
    using namespace detail;
    gf y, num, den, u, o;
    unpack(y, other.data());
    one(o);
    add(num, o, y);
    sub(den, o, y);
    invert(den, den);
    mul(u, num, den);
    x25519::Key ub{}, e{};
    pack(ub.data(), u);
    std::memcpy(e.data(), prv.data(), 32);
    e[0] &= 248;
    e[31] = static_cast<std::uint8_t>((e[31] & 63) | 64);
    out = x25519::scalarmult(e, ub);
    std::uint8_t any = 0;
    for (auto b : out)
        any |= b;
    return any != 0;
}

}  // namespace ed25519
}  // namespace meshable::mesh
