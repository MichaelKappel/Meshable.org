#pragma once
// Random numbers for keys, message numbers and nonces (v0.1.247).
//
// HMAC_DRBG with SHA-256 (NIST SP 800-90A Rev. 1, section 10.1.2). The device
// seeds it once at the very start from the chip's true random source, before
// any radio runs, and mixes in more whenever Bluetooth runs. From then on
// random numbers do not depend on a radio being on: until v0.1.246 they did,
// and with Bluetooth off no LoRa message could be sent and no key be made.
//
// Without a seed fill() refuses; it never makes numbers up. Not for use from
// more than one task.
#include "sha256.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace meshable::mesh {

class Drbg {
public:
    static constexpr std::size_t seed_min = 32;  // 256 bits of real randomness

    // Starts over from `n` truly random bytes. False, and still without a
    // seed, if they are too few or plainly not random.
    bool seed(const std::uint8_t* bytes, std::size_t n) noexcept {
        seeded_ = false;
        if (!plausible(bytes, n)) return false;
        key_.fill(0);
        value_.fill(1);
        update(bytes, n);
        seeded_ = true;
        return true;
    }
    // Adds randomness to what is there; never makes it worse.
    bool mix(const std::uint8_t* bytes, std::size_t n) noexcept {
        if (!seeded_) return seed(bytes, n);
        if (bytes && n) update(bytes, n);
        return true;
    }
    bool seeded() const noexcept { return seeded_; }
    bool fill(std::uint8_t* out, std::size_t n) noexcept {
        if (!seeded_ || !out) return false;
        while (n) {
            value_ = hmac_sha256(key_.data(), key_.size(), {{value_.data(), value_.size()}});
            const std::size_t take = n < value_.size() ? n : value_.size();
            std::memcpy(out, value_.data(), take);
            out += take;
            n -= take;
        }
        update(nullptr, 0);  // what was handed out cannot be worked out later
        return true;
    }

private:
    // A source that is stuck repeats itself: no two neighbouring words may be
    // equal (by chance: once in 2^32 starts per pair).
    static bool plausible(const std::uint8_t* bytes, std::size_t n) noexcept {
        if (!bytes || n < seed_min) return false;
        for (std::size_t i = 4; i + 4 <= n; i += 4)
            if (!std::memcmp(bytes + i, bytes + i - 4, 4)) return false;
        return true;
    }
    void update(const std::uint8_t* bytes, std::size_t n) noexcept {
        for (std::uint8_t round = 0; round < (n ? 2 : 1); ++round) {
            key_ = hmac_sha256(key_.data(), key_.size(),
                               {{value_.data(), value_.size()}, {&round, 1}, {bytes, n}});
            value_ = hmac_sha256(key_.data(), key_.size(), {{value_.data(), value_.size()}});
        }
    }
    Sha256::Digest key_{}, value_{};
    bool seeded_{};
};

}  // namespace meshable::mesh
