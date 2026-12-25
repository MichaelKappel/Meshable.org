#pragma once
// The device's random numbers (v0.1.247). ESP32-S3 random numbers are only
// guaranteed to be random while Wi-Fi or Bluetooth runs, or while the chip
// samples its own ADC noise (ESP-IDF, "Random Number Generation"). The second
// needs no radio, but no other use of the ADC either: it is switched on for
// under a millisecond as the first thing in app_main, to seed one generator.
#include "bootloader_random.h"
#include "esp_log.h"
#include "esp_random.h"
#include "meshable/mesh/drbg.hpp"

namespace meshable::native_random {

// Used by the main task only.
inline mesh::Drbg& pool() noexcept {
    static mesh::Drbg drbg;
    return drbg;
}

// Call before anything starts a radio or the ADC.
inline bool seed_at_start() noexcept {
    std::array<std::uint8_t, 48> bytes{};
    bootloader_random_enable();
    esp_fill_random(bytes.data(), bytes.size());
    bootloader_random_disable();
    const bool ok = pool().seed(bytes.data(), bytes.size());
    if (!ok) ESP_LOGW("meshable", "Random numbers: %s", "no start value; need Bluetooth");
    bytes.fill(0);
    return ok;
}

// `radio_on`: Bluetooth runs, so the chip has fresh randomness to add.
inline bool fill(std::uint8_t* out, std::size_t n, bool radio_on) noexcept {
    if (radio_on) {
        std::array<std::uint8_t, 32> fresh{};
        esp_fill_random(fresh.data(), fresh.size());
        (void)pool().mix(fresh.data(), fresh.size());
        fresh.fill(0);
    }
    return pool().fill(out, n);
}

}  // namespace meshable::native_random
