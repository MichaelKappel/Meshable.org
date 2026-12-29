#pragma once
// SHA-256 and SHA-512 (FIPS 180-4). Portable C++17, no allocation. They are one
// method with words of 32 and of 64 bits; only the numbers differ (v0.1.262).
// Meshtastic PKI uses SHA-256 once per peer: the AES-256 key is SHA-256 of the
// X25519 shared secret. MeshCore's Ed25519 keys and signatures use SHA-512.
#include "meshable/base/bytes.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <utility>

namespace meshable::mesh {

namespace sha2 {
struct Of256 {
    using Word = std::uint32_t;
    static constexpr int rounds = 64;
    // How far words are turned: two sums of the round, two of the schedule,
    // whose last number is a shift.
    static constexpr int a[3] = {2, 13, 22}, e[3] = {6, 11, 25}, w15[3] = {7, 18, 3},
                         w2[3] = {17, 19, 10};
    static constexpr Word start[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                      0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    static constexpr Word k[rounds] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4,
        0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe,
        0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f,
        0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7,
        0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc,
        0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b,
        0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116,
        0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7,
        0xc67178f2};
};
struct Of512 {
    using Word = std::uint64_t;
    static constexpr int rounds = 80;
    static constexpr int a[3] = {28, 34, 39}, e[3] = {14, 18, 41}, w15[3] = {1, 8, 7},
                         w2[3] = {19, 61, 6};
    static constexpr Word start[8] = {
        0x6a09e667f3bcc908ULL, 0xbb67ae8584caa73bULL, 0x3c6ef372fe94f82bULL, 0xa54ff53a5f1d36f1ULL,
        0x510e527fade682d1ULL, 0x9b05688c2b3e6c1fULL, 0x1f83d9abfb41bd6bULL, 0x5be0cd19137e2179ULL};
    static constexpr Word k[rounds] = {
        0x428a2f98d728ae22ULL, 0x7137449123ef65cdULL, 0xb5c0fbcfec4d3b2fULL, 0xe9b5dba58189dbbcULL,
        0x3956c25bf348b538ULL, 0x59f111f1b605d019ULL, 0x923f82a4af194f9bULL, 0xab1c5ed5da6d8118ULL,
        0xd807aa98a3030242ULL, 0x12835b0145706fbeULL, 0x243185be4ee4b28cULL, 0x550c7dc3d5ffb4e2ULL,
        0x72be5d74f27b896fULL, 0x80deb1fe3b1696b1ULL, 0x9bdc06a725c71235ULL, 0xc19bf174cf692694ULL,
        0xe49b69c19ef14ad2ULL, 0xefbe4786384f25e3ULL, 0x0fc19dc68b8cd5b5ULL, 0x240ca1cc77ac9c65ULL,
        0x2de92c6f592b0275ULL, 0x4a7484aa6ea6e483ULL, 0x5cb0a9dcbd41fbd4ULL, 0x76f988da831153b5ULL,
        0x983e5152ee66dfabULL, 0xa831c66d2db43210ULL, 0xb00327c898fb213fULL, 0xbf597fc7beef0ee4ULL,
        0xc6e00bf33da88fc2ULL, 0xd5a79147930aa725ULL, 0x06ca6351e003826fULL, 0x142929670a0e6e70ULL,
        0x27b70a8546d22ffcULL, 0x2e1b21385c26c926ULL, 0x4d2c6dfc5ac42aedULL, 0x53380d139d95b3dfULL,
        0x650a73548baf63deULL, 0x766a0abb3c77b2a8ULL, 0x81c2c92e47edaee6ULL, 0x92722c851482353bULL,
        0xa2bfe8a14cf10364ULL, 0xa81a664bbc423001ULL, 0xc24b8b70d0f89791ULL, 0xc76c51a30654be30ULL,
        0xd192e819d6ef5218ULL, 0xd69906245565a910ULL, 0xf40e35855771202aULL, 0x106aa07032bbd1b8ULL,
        0x19a4c116b8d2d0c8ULL, 0x1e376c085141ab53ULL, 0x2748774cdf8eeb99ULL, 0x34b0bcb5e19b48a8ULL,
        0x391c0cb3c5c95a63ULL, 0x4ed8aa4ae3418acbULL, 0x5b9cca4f7763e373ULL, 0x682e6ff3d6b2b8a3ULL,
        0x748f82ee5defb2fcULL, 0x78a5636f43172f60ULL, 0x84c87814a1f0ab72ULL, 0x8cc702081a6439ecULL,
        0x90befffa23631e28ULL, 0xa4506cebde82bde9ULL, 0xbef9a3f7b2c67915ULL, 0xc67178f2e372532bULL,
        0xca273eceea26619cULL, 0xd186b8c721c0c207ULL, 0xeada7dd6cde0eb1eULL, 0xf57d4f7fee6ed178ULL,
        0x06f067aa72176fbaULL, 0x0a637dc5a2c898a6ULL, 0x113f9804bef90daeULL, 0x1b710b35131c471bULL,
        0x28db77f523047d84ULL, 0x32caab7b40c72493ULL, 0x3c9ebe0a15c9bebcULL, 0x431d67c49c100d4cULL,
        0x4cc5d4becb3e42b6ULL, 0x597f299cfc657e2aULL, 0x5fcb6fab3ad6faecULL, 0x6c44198c4a475817ULL};
};

template <class Kind>
class Hash {
    using Word = typename Kind::Word;
    static constexpr std::size_t word = sizeof(Word), block = 16 * word;

public:
    using Digest = std::array<std::uint8_t, 8 * word>;

    Hash() noexcept { reset(); }
    void reset() noexcept {
        std::memcpy(h_, Kind::start, sizeof h_);
        used_ = 0;
        total_ = 0;
    }
    void update(const std::uint8_t* data, std::size_t size) noexcept {
        if (!data) return;
        total_ += size;
        while (size) {
            const std::size_t take = size < block - used_ ? size : block - used_;
            std::memcpy(block_ + used_, data, take);
            used_ += take;
            data += take;
            size -= take;
            if (used_ == block) {
                compress();
                used_ = 0;
            }
        }
    }
    // The hash of all of it; then it starts anew.
    Digest finish() noexcept {
        const std::uint64_t bits = total_ * 8;
        // One bit, zeros, and the length in the last two words.
        block_[used_++] = 0x80;
        if (used_ > block - 2 * word) {
            std::memset(block_ + used_, 0, block - used_);
            compress();
            used_ = 0;
        }
        std::memset(block_ + used_, 0, block - used_);
        base::put_big(block_ + block - sizeof bits, bits);
        compress();
        Digest out{};
        for (std::size_t i = 0; i < 8; ++i)
            base::put_big(out.data() + word * i, h_[i]);
        std::memset(block_, 0, sizeof block_);  // it may have held a secret
        reset();
        return out;
    }
    static Digest of(const std::uint8_t* data, std::size_t size) noexcept {
        Hash s;
        s.update(data, size);
        return s.finish();
    }

private:
    static Word turn(Word x, int n) noexcept {
        return static_cast<Word>(x >> n | x << (8 * static_cast<int>(word) - n));
    }
    static Word sum(Word x, const int (&n)[3]) noexcept {
        return turn(x, n[0]) ^ turn(x, n[1]) ^ turn(x, n[2]);
    }
    static Word mix(Word x, const int (&n)[3]) noexcept {
        return turn(x, n[0]) ^ turn(x, n[1]) ^ x >> n[2];
    }
    void compress() noexcept {
        Word w[Kind::rounds];
        for (int i = 0; i < 16; ++i)
            w[i] = base::big<Word>(block_ + word * static_cast<std::size_t>(i));
        for (int i = 16; i < Kind::rounds; ++i)
            w[i] = w[i - 16] + mix(w[i - 15], Kind::w15) + w[i - 7] + mix(w[i - 2], Kind::w2);
        Word a = h_[0], b = h_[1], c = h_[2], d = h_[3], e = h_[4], f = h_[5], g = h_[6], h = h_[7];
        for (int i = 0; i < Kind::rounds; ++i) {
            const Word t1 = h + sum(e, Kind::e) + ((e & f) ^ (~e & g)) + Kind::k[i] + w[i];
            const Word t2 = sum(a, Kind::a) + ((a & b) ^ (a & c) ^ (b & c));
            h = g;
            g = f;
            f = e;
            e = d + t1;
            d = c;
            c = b;
            b = a;
            a = t1 + t2;
        }
        const Word next[8] = {a, b, c, d, e, f, g, h};
        for (int i = 0; i < 8; ++i)
            h_[i] += next[i];
    }

    Word h_[8];
    std::uint8_t block_[block];
    std::size_t used_{};
    std::uint64_t total_{};
};
}  // namespace sha2

using Sha256 = sha2::Hash<sha2::Of256>;
using Sha512 = sha2::Hash<sha2::Of512>;

// HMAC-SHA256 (RFC 2104) over the concatenation of up to four parts.
inline Sha256::Digest hmac_sha256(
    const std::uint8_t* key, std::size_t key_size,
    std::initializer_list<std::pair<const std::uint8_t*, std::size_t>> parts) noexcept {
    std::uint8_t k[64]{};
    if (key_size > 64) {
        const auto d = Sha256::of(key, key_size);
        std::memcpy(k, d.data(), d.size());
    } else if (key_size) {
        std::memcpy(k, key, key_size);
    }
    std::uint8_t pad[64];
    for (int i = 0; i < 64; ++i)
        pad[i] = static_cast<std::uint8_t>(k[i] ^ 0x36);
    Sha256 inner;
    inner.update(pad, 64);
    for (const auto& p : parts)
        inner.update(p.first, p.second);
    const auto ih = inner.finish();
    for (int i = 0; i < 64; ++i)
        pad[i] = static_cast<std::uint8_t>(k[i] ^ 0x5c);
    Sha256 outer;
    outer.update(pad, 64);
    outer.update(ih.data(), ih.size());
    return outer.finish();
}

}  // namespace meshable::mesh
