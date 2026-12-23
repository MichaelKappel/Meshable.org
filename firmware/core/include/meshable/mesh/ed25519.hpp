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
#include "meshable/mesh/x25519.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace meshable::mesh {

class Sha512 {
public:
    using Digest = std::array<std::uint8_t, 64>;
    Sha512() noexcept { reset(); }
    void reset() noexcept {
        static constexpr std::uint64_t init[8] = {0x6a09e667f3bcc908ULL, 0xbb67ae8584caa73bULL,
                                                  0x3c6ef372fe94f82bULL, 0xa54ff53a5f1d36f1ULL,
                                                  0x510e527fade682d1ULL, 0x9b05688c2b3e6c1fULL,
                                                  0x1f83d9abfb41bd6bULL, 0x5be0cd19137e2179ULL};
        std::memcpy(h_, init, sizeof h_);
        used_ = 0;
        total_ = 0;
    }
    void update(const std::uint8_t* data, std::size_t size) noexcept {
        total_ += size;
        while (size) {
            const std::size_t n = size < 128 - used_ ? size : 128 - used_;
            std::memcpy(block_ + used_, data, n);
            used_ += n;
            data += n;
            size -= n;
            if (used_ == 128) {
                compress(block_);
                used_ = 0;
            }
        }
    }
    Digest finish() noexcept {
        const std::uint64_t bits = total_ * 8;
        const std::uint8_t one = 0x80;
        update(&one, 1);
        const std::uint8_t zero = 0;
        while (used_ != 112)
            update(&zero, 1);
        std::uint8_t len[16]{};
        for (int i = 0; i < 8; ++i)
            len[15 - i] = static_cast<std::uint8_t>(bits >> (8 * i));
        update(len, 16);
        Digest out{};
        for (int i = 0; i < 8; ++i)
            for (int j = 0; j < 8; ++j)
                out[static_cast<std::size_t>(i * 8 + j)] =
                    static_cast<std::uint8_t>(h_[i] >> (56 - 8 * j));
        return out;
    }

private:
    static std::uint64_t ror(std::uint64_t x, int n) noexcept { return (x >> n) | (x << (64 - n)); }
    void compress(const std::uint8_t* b) noexcept {
        static constexpr std::uint64_t k[80] = {
            0x428a2f98d728ae22ULL, 0x7137449123ef65cdULL, 0xb5c0fbcfec4d3b2fULL,
            0xe9b5dba58189dbbcULL, 0x3956c25bf348b538ULL, 0x59f111f1b605d019ULL,
            0x923f82a4af194f9bULL, 0xab1c5ed5da6d8118ULL, 0xd807aa98a3030242ULL,
            0x12835b0145706fbeULL, 0x243185be4ee4b28cULL, 0x550c7dc3d5ffb4e2ULL,
            0x72be5d74f27b896fULL, 0x80deb1fe3b1696b1ULL, 0x9bdc06a725c71235ULL,
            0xc19bf174cf692694ULL, 0xe49b69c19ef14ad2ULL, 0xefbe4786384f25e3ULL,
            0x0fc19dc68b8cd5b5ULL, 0x240ca1cc77ac9c65ULL, 0x2de92c6f592b0275ULL,
            0x4a7484aa6ea6e483ULL, 0x5cb0a9dcbd41fbd4ULL, 0x76f988da831153b5ULL,
            0x983e5152ee66dfabULL, 0xa831c66d2db43210ULL, 0xb00327c898fb213fULL,
            0xbf597fc7beef0ee4ULL, 0xc6e00bf33da88fc2ULL, 0xd5a79147930aa725ULL,
            0x06ca6351e003826fULL, 0x142929670a0e6e70ULL, 0x27b70a8546d22ffcULL,
            0x2e1b21385c26c926ULL, 0x4d2c6dfc5ac42aedULL, 0x53380d139d95b3dfULL,
            0x650a73548baf63deULL, 0x766a0abb3c77b2a8ULL, 0x81c2c92e47edaee6ULL,
            0x92722c851482353bULL, 0xa2bfe8a14cf10364ULL, 0xa81a664bbc423001ULL,
            0xc24b8b70d0f89791ULL, 0xc76c51a30654be30ULL, 0xd192e819d6ef5218ULL,
            0xd69906245565a910ULL, 0xf40e35855771202aULL, 0x106aa07032bbd1b8ULL,
            0x19a4c116b8d2d0c8ULL, 0x1e376c085141ab53ULL, 0x2748774cdf8eeb99ULL,
            0x34b0bcb5e19b48a8ULL, 0x391c0cb3c5c95a63ULL, 0x4ed8aa4ae3418acbULL,
            0x5b9cca4f7763e373ULL, 0x682e6ff3d6b2b8a3ULL, 0x748f82ee5defb2fcULL,
            0x78a5636f43172f60ULL, 0x84c87814a1f0ab72ULL, 0x8cc702081a6439ecULL,
            0x90befffa23631e28ULL, 0xa4506cebde82bde9ULL, 0xbef9a3f7b2c67915ULL,
            0xc67178f2e372532bULL, 0xca273eceea26619cULL, 0xd186b8c721c0c207ULL,
            0xeada7dd6cde0eb1eULL, 0xf57d4f7fee6ed178ULL, 0x06f067aa72176fbaULL,
            0x0a637dc5a2c898a6ULL, 0x113f9804bef90daeULL, 0x1b710b35131c471bULL,
            0x28db77f523047d84ULL, 0x32caab7b40c72493ULL, 0x3c9ebe0a15c9bebcULL,
            0x431d67c49c100d4cULL, 0x4cc5d4becb3e42b6ULL, 0x597f299cfc657e2aULL,
            0x5fcb6fab3ad6faecULL, 0x6c44198c4a475817ULL};
        std::uint64_t w[80];
        for (int i = 0; i < 16; ++i) {
            w[i] = 0;
            for (int j = 0; j < 8; ++j)
                w[i] = (w[i] << 8) | b[i * 8 + j];
        }
        for (int i = 16; i < 80; ++i) {
            const std::uint64_t s0 = ror(w[i - 15], 1) ^ ror(w[i - 15], 8) ^ (w[i - 15] >> 7);
            const std::uint64_t s1 = ror(w[i - 2], 19) ^ ror(w[i - 2], 61) ^ (w[i - 2] >> 6);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        std::uint64_t a = h_[0], bb = h_[1], c = h_[2], d = h_[3], e = h_[4], f = h_[5], g = h_[6],
                      h = h_[7];
        for (int i = 0; i < 80; ++i) {
            const std::uint64_t t1 =
                h + (ror(e, 14) ^ ror(e, 18) ^ ror(e, 41)) + ((e & f) ^ (~e & g)) + k[i] + w[i];
            const std::uint64_t t2 =
                (ror(a, 28) ^ ror(a, 34) ^ ror(a, 39)) + ((a & bb) ^ (a & c) ^ (bb & c));
            h = g;
            g = f;
            f = e;
            e = d + t1;
            d = c;
            c = bb;
            bb = a;
            a = t1 + t2;
        }
        h_[0] += a;
        h_[1] += bb;
        h_[2] += c;
        h_[3] += d;
        h_[4] += e;
        h_[5] += f;
        h_[6] += g;
        h_[7] += h;
    }
    std::uint64_t h_[8];
    std::uint8_t block_[128];
    std::size_t used_{};
    std::uint64_t total_{};
};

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
