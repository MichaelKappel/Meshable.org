#pragma once
// AES-CCM (RFC 3610 / NIST SP 800-38C) with a 13-byte nonce (L = 2, so up to
// 65535 bytes of message) and an even tag length of 4 to 16 bytes. Meshtastic
// PKI direct messages use AES-256-CCM with an 8-byte tag and no associated
// data; associated data is supported for other uses. Built on Aes.
#include "aes.hpp"

namespace meshable::mesh::ccm {

inline constexpr std::size_t nonce_size = 13;

namespace detail {
inline bool valid(std::size_t tag_size, std::size_t size, std::size_t aad_size) noexcept {
    return tag_size >= 4 && tag_size <= 16 && tag_size % 2 == 0 && size <= 0xffff &&
           aad_size < 0xff00;
}
// CBC-MAC over B0, the associated data (with its 2-byte length) and the
// message, each zero-padded to whole blocks.
inline void mac(const Aes& aes, const std::uint8_t* nonce, const std::uint8_t* aad,
                std::size_t aad_size, const std::uint8_t* msg, std::size_t size,
                std::size_t tag_size, std::uint8_t x[16]) noexcept {
    std::uint8_t b[16];
    b[0] = static_cast<std::uint8_t>((aad_size ? 0x40 : 0) | (((tag_size - 2) / 2) << 3) | 1);
    std::memcpy(b + 1, nonce, nonce_size);
    b[14] = static_cast<std::uint8_t>(size >> 8);
    b[15] = static_cast<std::uint8_t>(size);
    aes.encrypt_block(b, x);
    auto absorb = [&](const std::uint8_t* p, std::size_t n, std::size_t lead) noexcept {
        // `lead` bytes of the first block are already filled (the AAD length).
        std::size_t at = lead;
        for (std::size_t i = 0; i < n; ++i) {
            b[at++] = p[i];
            if (at == 16) {
                for (int k = 0; k < 16; ++k)
                    b[k] ^= x[k];
                aes.encrypt_block(b, x);
                at = 0;
            }
        }
        if (at) {
            for (std::size_t k = at; k < 16; ++k)
                b[k] = 0;
            for (int k = 0; k < 16; ++k)
                b[k] ^= x[k];
            aes.encrypt_block(b, x);
        }
    };
    if (aad_size) {
        b[0] = static_cast<std::uint8_t>(aad_size >> 8);
        b[1] = static_cast<std::uint8_t>(aad_size);
        absorb(aad, aad_size, 2);
    }
    if (size) absorb(msg, size, 0);
}
inline void counter(const std::uint8_t* nonce, std::uint16_t i, std::uint8_t a[16]) noexcept {
    a[0] = 1;  // L - 1
    std::memcpy(a + 1, nonce, nonce_size);
    a[14] = static_cast<std::uint8_t>(i >> 8);
    a[15] = static_cast<std::uint8_t>(i);
}
// XORs the key stream from counter 1 onwards into data.
inline void stream(const Aes& aes, const std::uint8_t* nonce, std::uint8_t* data,
                   std::size_t size) noexcept {
    std::uint8_t a[16], s[16];
    for (std::size_t done = 0, i = 1; done < size; done += 16, ++i) {
        counter(nonce, static_cast<std::uint16_t>(i), a);
        aes.encrypt_block(a, s);
        const std::size_t n = size - done < 16 ? size - done : 16;
        for (std::size_t k = 0; k < n; ++k)
            data[done + k] ^= s[k];
    }
}
}  // namespace detail

// Encrypts `size` bytes from `in` to `out` (may be the same buffer) and
// writes `tag_size` tag bytes to `tag`.
inline bool encrypt(const Aes& aes, const std::uint8_t* nonce, const std::uint8_t* aad,
                    std::size_t aad_size, const std::uint8_t* in, std::size_t size,
                    std::uint8_t* out, std::uint8_t* tag, std::size_t tag_size) noexcept {
    if (!aes.ready() || !nonce || !tag || !detail::valid(tag_size, size, aad_size) ||
        (size && (!in || !out)) || (aad_size && !aad))
        return false;
    std::uint8_t x[16], a[16], s0[16];
    detail::mac(aes, nonce, aad, aad_size, in, size, tag_size, x);
    if (out != in && size) std::memmove(out, in, size);
    detail::stream(aes, nonce, out, size);
    detail::counter(nonce, 0, a);
    aes.encrypt_block(a, s0);
    for (std::size_t k = 0; k < tag_size; ++k)
        tag[k] = static_cast<std::uint8_t>(x[k] ^ s0[k]);
    return true;
}

// Decrypts and checks the tag; on a mismatch `out` is wiped and false is
// returned. The comparison takes the same time whatever differs.
inline bool decrypt(const Aes& aes, const std::uint8_t* nonce, const std::uint8_t* aad,
                    std::size_t aad_size, const std::uint8_t* in, std::size_t size,
                    const std::uint8_t* tag, std::size_t tag_size, std::uint8_t* out) noexcept {
    if (!aes.ready() || !nonce || !tag || !detail::valid(tag_size, size, aad_size) ||
        (size && (!in || !out)) || (aad_size && !aad))
        return false;
    if (out != in && size) std::memmove(out, in, size);
    detail::stream(aes, nonce, out, size);
    std::uint8_t x[16], a[16], s0[16];
    detail::mac(aes, nonce, aad, aad_size, out, size, tag_size, x);
    detail::counter(nonce, 0, a);
    aes.encrypt_block(a, s0);
    std::uint8_t diff = 0;
    for (std::size_t k = 0; k < tag_size; ++k)
        diff = static_cast<std::uint8_t>(diff | (tag[k] ^ x[k] ^ s0[k]));
    if (diff) {
        if (size) std::memset(out, 0, size);
        return false;
    }
    return true;
}

}  // namespace meshable::mesh::ccm
