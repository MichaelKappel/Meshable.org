#pragma once
// ESP-IDF's switch for the ADC noise source: counts, and notes whether random
// bytes were read while it was on.
namespace bootloader_random_stub {
inline unsigned enabled = 0, disabled = 0;
inline bool on = false;
}  // namespace bootloader_random_stub
inline void bootloader_random_enable() {
    ++bootloader_random_stub::enabled;
    bootloader_random_stub::on = true;
}
inline void bootloader_random_disable() {
    ++bootloader_random_stub::disabled;
    bootloader_random_stub::on = false;
}
