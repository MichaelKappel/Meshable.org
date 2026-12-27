#pragma once
// Unpacks what PNG pictures and map archives are packed with (v0.1.255):
// deflate, RFC 1951, in its zlib and gzip wrappers. The whole result goes into
// one buffer, so nothing is kept beside it but two tables, 3 KB for as long as
// it runs: too much for the stack of the task that reads the card.
//
// A map file comes from anywhere, so every length is checked: a damaged one
// ends in "no", never beyond a buffer.
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>

namespace meshable::map {

class Inflate {
public:
    // Bytes written, or 0: damaged, cut short, or more than `capacity`.
    static std::size_t raw(const std::uint8_t* in, std::size_t n, std::uint8_t* out,
                           std::size_t capacity) noexcept {
        const std::unique_ptr<Inflate> z(new (std::nothrow) Inflate{in, n, out, capacity});
        return z && z->run() ? z->used_ : 0;
    }
    static std::size_t zlib(const std::uint8_t* in, std::size_t n, std::uint8_t* out,
                            std::size_t capacity) noexcept {
        if (n < 6 || (in[0] & 15) != 8 || (in[0] * 256u + in[1]) % 31 || (in[1] & 32)) return 0;
        return raw(in + 2, n - 2, out, capacity);
    }
    static std::size_t gzip(const std::uint8_t* in, std::size_t n, std::uint8_t* out,
                            std::size_t capacity) noexcept {
        if (n < 18 || in[0] != 0x1f || in[1] != 0x8b || in[2] != 8 || (in[3] & 0xe0)) return 0;
        const unsigned flags = in[3];
        std::size_t at = 10;
        if (flags & 4) at += 2u + in[at] + in[at + 1] * 256u;
        for (const unsigned text : {8u, 16u})  // a file name, a comment
            if (flags & text) {
                while (at < n && in[at])
                    ++at;
                ++at;
            }
        if (flags & 2) at += 2;
        return at < n ? raw(in + at, n - at, out, capacity) : 0;
    }

private:
    static constexpr unsigned longest = 15;
    // Codes by length, as the format defines them, and a table for the short
    // ones, which are nearly all: up to nine bits in one step.
    static constexpr unsigned quick_bits = 9;
    template <std::size_t N>
    struct Codes {
        std::array<std::uint16_t, longest + 1> count{};
        std::array<std::uint16_t, N> symbol{};
        std::array<std::uint16_t, 1u << quick_bits> quick{};  // symbol * 16 + length; 0: longer
        bool make(const std::uint8_t* lengths, std::size_t n, bool may_be_short) noexcept {
            count.fill(0);
            quick.fill(0);
            for (std::size_t i = 0; i < n; ++i)
                ++count[lengths[i]];
            const bool none = count[0] == n;
            count[0] = 0;
            int left = 1;
            for (unsigned l = 1; l <= longest; ++l) {
                left = left * 2 - count[l];
                if (left < 0) return false;  // more codes than that length has
            }
            std::array<std::uint16_t, longest + 2> at{};
            for (unsigned l = 1; l <= longest; ++l)
                at[l + 1] = static_cast<std::uint16_t>(at[l] + count[l]);
            for (std::size_t i = 0; i < n; ++i)
                if (lengths[i]) symbol[at[lengths[i]]++] = static_cast<std::uint16_t>(i);
            fill_quick();
            return left == 0 || (may_be_short && (none || count[1] == 1));
        }
        void fill_quick() noexcept {
            unsigned code = 0, first = 0;
            for (unsigned l = 1; l <= quick_bits; ++l) {
                for (unsigned i = 0; i < count[l]; ++i, ++code) {
                    unsigned turned = 0;  // the stream has the first bit lowest
                    for (unsigned b = 0; b < l; ++b)
                        turned |= (code >> b & 1u) << (l - 1 - b);
                    for (unsigned v = turned; v < quick.size(); v += 1u << l)
                        quick[v] = static_cast<std::uint16_t>(unsigned{symbol[first + i]} << 4 | l);
                }
                first += count[l];
                code <<= 1;
            }
        }
    };

    Inflate(const std::uint8_t* in, std::size_t n, std::uint8_t* out, std::size_t cap) noexcept
        : in_(in), end_(in + n), out_(out), cap_(cap) {}

    void fill() noexcept {
        while (have_ <= 24 && in_ < end_) {
            bits_ |= std::uint32_t{*in_++} << have_;
            have_ += 8;
        }
    }
    bool take(unsigned n, unsigned& v) noexcept {
        fill();
        if (have_ < n) return false;
        v = bits_ & ((1u << n) - 1);
        bits_ >>= n;
        have_ -= n;
        return true;
    }
    template <std::size_t N>
    bool symbol(const Codes<N>& c, unsigned& v) noexcept {
        fill();
        if (const unsigned q = c.quick[bits_ & ((1u << quick_bits) - 1)]) {
            const unsigned l = q & 15;
            if (l > have_) return false;
            bits_ >>= l;
            have_ -= l;
            v = q >> 4;
            return true;
        }
        unsigned code = 0, first = 0, index = 0;
        for (unsigned l = 1; l <= longest; ++l) {
            if (l > have_) return false;
            code |= bits_ >> (l - 1) & 1u;
            const unsigned n = c.count[l];
            if (code < first + n) {
                bits_ >>= l;
                have_ -= l;
                v = c.symbol[index + code - first];
                return true;
            }
            index += n;
            first = (first + n) << 1;
            code <<= 1;
        }
        return false;
    }
    bool run() noexcept {
        for (;;) {
            unsigned last = 0, kind = 0;
            if (!take(1, last) || !take(2, kind)) return false;
            if (kind == 0 ? !stored() : kind == 1 ? !fixed() : kind == 2 ? !dynamic() : true)
                return false;
            if (last) return true;
        }
    }
    bool stored() noexcept {
        unsigned drop = 0, n = 0, check = 0;
        if (!take(have_ & 7, drop) || !take(16, n) || !take(16, check) || (n ^ 0xffffu) != check)
            return false;
        while (have_ && n) {  // what was already taken in
            if (used_ == cap_) return false;
            out_[used_++] = static_cast<std::uint8_t>(bits_);
            bits_ >>= 8;
            have_ -= 8;
            --n;
        }
        if (n > static_cast<std::size_t>(end_ - in_) || n > cap_ - used_) return false;
        if (n) std::memcpy(out_ + used_, in_, n);
        in_ += n;
        used_ += n;
        return true;
    }
    bool fixed() noexcept {
        std::uint8_t l[320];
        std::memset(l, 8, 144);
        std::memset(l + 144, 9, 112);
        std::memset(l + 256, 7, 24);
        std::memset(l + 280, 8, 8);
        std::memset(l + 288, 5, 32);
        (void)words_.make(l, 288, false);
        (void)distances_.make(l + 288, 32, false);
        return packed();
    }
    bool dynamic() noexcept {
        constexpr std::uint8_t order[19] = {16, 17, 18, 0, 8,  7, 9,  6, 10, 5,
                                            11, 4,  12, 3, 13, 2, 14, 1, 15};
        unsigned words = 0, distances = 0, n = 0;
        if (!take(5, words) || !take(5, distances) || !take(4, n)) return false;
        words += 257;
        distances += 1;
        n += 4;
        if (words > 286 || distances > 30) return false;
        std::uint8_t l[320]{};
        for (unsigned i = 0; i < n; ++i) {
            unsigned v = 0;
            if (!take(3, v)) return false;
            l[order[i]] = static_cast<std::uint8_t>(v);
        }
        if (!words_.make(l, 19, false)) return false;
        std::memset(l, 0, 19);
        for (unsigned i = 0; i < words + distances;) {
            unsigned s = 0, extra = 0;
            if (!symbol(words_, s)) return false;
            if (s < 16) {
                l[i++] = static_cast<std::uint8_t>(s);
                continue;
            }
            std::uint8_t v = 0;
            if (s == 16) {
                if (!i || !take(2, extra)) return false;
                v = l[i - 1];
                extra += 3;
            } else if (!take(s == 17 ? 3 : 7, extra)) {
                return false;
            } else {
                extra += s == 17 ? 3 : 11;
            }
            if (i + extra > words + distances) return false;
            while (extra--)
                l[i++] = v;
        }
        return l[256] && words_.make(l, words, true) &&
               distances_.make(l + words, distances, true) && packed();
    }
    bool packed() noexcept {
        constexpr std::uint16_t length[29] = {3,  4,  5,  6,   7,   8,   9,   10,  11, 13,
                                              15, 17, 19, 23,  27,  31,  35,  43,  51, 59,
                                              67, 83, 99, 115, 131, 163, 195, 227, 258};
        constexpr std::uint8_t length_bits[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                                  2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
        constexpr std::uint16_t back[30] = {
            1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
            193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
        for (;;) {
            unsigned s = 0, more = 0;
            if (!symbol(words_, s)) return false;
            if (s < 256) {
                if (used_ == cap_) return false;
                out_[used_++] = static_cast<std::uint8_t>(s);
                continue;
            }
            if (s == 256) return true;
            s -= 257;
            if (s >= 29 || !take(length_bits[s], more)) return false;
            std::size_t n = length[s] + more;
            if (!symbol(distances_, s) || s >= 30 || !take(s < 2 ? 0 : s / 2 - 1, more))
                return false;
            const std::size_t d = back[s] + more;
            if (d > used_ || n > cap_ - used_) return false;
            for (const std::uint8_t* from = out_ + used_ - d; n; --n)
                out_[used_++] = *from++;
        }
    }

    const std::uint8_t *in_, *end_;
    std::uint8_t* out_;
    std::size_t cap_, used_{};
    std::uint32_t bits_{};
    unsigned have_{};
    Codes<288> words_{};
    Codes<32> distances_{};
};

}  // namespace meshable::map
