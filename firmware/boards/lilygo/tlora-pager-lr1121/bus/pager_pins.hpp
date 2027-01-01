#pragma once
#include <cstdint>
namespace meshable::pager_board {
// Candidate wiring from Espressif Arduino 3.3.0 lilygo_tlora_pager variant.
// Source-level mapping only; no GPIO configuration or rail polarity implied.
inline constexpr int sda = 3, scl = 2, spi_miso = 33, spi_mosi = 34, spi_sck = 35;
inline constexpr int sd_cs = 21, radio_cs = 36, display_cs = 38, nfc_cs = 39;
inline constexpr int radio_irq = 14, radio_reset = 47, radio_busy = 48;
inline constexpr int keyboard_irq = 6, encoder_a = 40, encoder_b = 41, encoder_push = 7, boot = 0;
inline constexpr int display_dc = 37, display_bl = 42, display_reset = -1;
inline constexpr int keyboard_bl = 46, gnss_tx = 12, gnss_rx = 4, gnss_pps = 13;
inline constexpr int i2s_mclk = 10, i2s_sck = 11, i2s_ws = 18, i2s_out = 45, i2s_in = 17;
inline constexpr int rtc_irq = 1, nfc_irq = 5,
                     imu_irq = 8;  // source candidate; wiki NFC IRQ conflicts
// XL9555 port.bit notation is NOT a decimal pin number (P1.4 -> index 12).
struct ExpanderBit {
    std::uint8_t port, bit;
    constexpr bool valid() const noexcept { return port < 2 && bit < 8; }
    constexpr unsigned index() const noexcept { return valid() ? 8u * port + bit : 16u; }
    constexpr std::uint8_t mask() const noexcept {
        return valid() ? static_cast<std::uint8_t>(1u << bit) : 0;
    }
};
inline constexpr ExpanderBit haptics{0, 0}, amp{0, 1}, keyboard_reset{0, 2}, radio{0, 3},
    gnss{0, 4}, nfc{0, 5};
inline constexpr ExpanderBit gnss_reset{0, 7}, keyboard{1, 0}, expansion{1, 1}, sd_detect{1, 2},
    sd_pull{1, 3}, sd_power{1, 4};
static_assert(sd_detect.index() == 10 && sd_power.index() == 12 && keyboard.index() == 8);
static_assert(sd_power.mask() == 0x10 && sd_detect.mask() == 0x04);
// Display reset bit 6 is deliberately not assigned: absent in pinned variant.
}  // namespace meshable::pager_board
