#pragma once
// SX1262 LoRa radio (experimental): T-Deck Plus from v0.1.216, Pager SX1262
// editions from v0.1.217 (selected by idf_pager_radio.hpp).
//
// Reset, TCXO on DIO3, RF switch on DIO2, DC-DC regulator, calibration, chip
// errata fixes, modem and packet parameters. What it shares with the LR1121 is
// in idf_lora_chip.hpp.
//
// Pins and TCXO voltages from the Meshtastic variants (555ebe41):
//   t-deck:      CS 9,  RESET 17, BUSY 13, DIO1 45, TCXO 1.8 V
//   tlora-pager: CS 36, RESET 47, BUSY 48, DIO1 14, TCXO 3.0 V (rail on expander bit 3)
// Opcodes, registers, sync-word layout, PA settings, image-calibration bands
// and the datasheet errata (TX clamp 0x08D8, IQ polarity 0x0736, 500 kHz
// sensitivity 0x0889) follow the Semtech SX126x datasheet as used by
// RadioLib 7 (MIT). No vendor code is linked.
#include "idf_lora_chip.hpp"

namespace meshable::native_radio {

struct Sx1262Pins : LoRaPins {
    std::uint8_t tcxo;  // DIO3 voltage code: 0x02 = 1.8 V, 0x06 = 3.0 V
};
inline constexpr Sx1262Pins tdeck_sx1262{{17, 13, 45}, 0x02};
inline constexpr Sx1262Pins pager_sx1262{{47, 48, 14}, 0x06};

class IdfSx1262 final : public IdfLoRaChip {
public:
    IdfSx1262(RadioBoard& board, Sx1262Pins pins) noexcept
        : IdfLoRaChip(board, pins, chip), tcxo_(pins.tcxo) {}

    std::int8_t max_power_dbm(bool) const noexcept override { return 22; }
    // Sub-GHz only (150-960 MHz); no 2.4 GHz on this chip.
    bool can(const mesh::meshtastic::LoRaParams& p) const noexcept override {
        return !p.wide && below_1_ghz(p) && bandwidth(p) && usual(p);
    }

private:
    static constexpr LoRaChip chip{
        1, 0x80, 0x86, 0x8B, 0x8C, 0x83, 0x82,  // command numbers have one byte
        0x12, 1, 0x02, 0x08, 2,                 // a status byte comes before the answer
        // TX done; RX done; preamble, header valid; header error, CRC error
        0x0001, 0x0002, 0x0004 | 0x0010, 0x0020 | 0x0040, 0x03ff, 0x0E, 1, 0x13, 0x14, 0x1E, 1};

    static std::uint8_t bandwidth(const mesh::meshtastic::LoRaParams& p) noexcept {
        return p.bandwidth_hz == 15600 ? std::uint8_t{0x01} : bandwidth_code(p.bandwidth_hz);
    }
    bool read(std::uint16_t op, const std::uint8_t* params, std::size_t n, std::uint8_t* out,
              std::size_t m) noexcept override {
        return ask(op, params, n, 1, out, m);
    }
    bool read_register(std::uint16_t address, std::uint8_t* out, std::size_t m) noexcept {
        std::uint8_t a[2];
        base::put_big(a, address);
        return read(0x1D, a, 2, out, m);
    }
    bool write_register(std::uint16_t address, const std::uint8_t* data, std::size_t m) noexcept {
        std::uint8_t a[2];
        base::put_big(a, address);
        return command(0x0D, a, 2, data, m);
    }
    // Sets and clears bits of a register.
    bool change_register(std::uint16_t address, std::uint8_t set, std::uint8_t reset) noexcept {
        std::uint8_t v = 0;
        if (!read_register(address, &v, 1)) return false;
        v = static_cast<std::uint8_t>((v & ~reset) | set);
        return write_register(address, &v, 1);
    }

    bool tune(const mesh::meshtastic::LoRaParams& p) noexcept override {
        std::uint8_t cal[2];
        image_band(p.frequency_hz, cal);
        // Frequency word = f * 2^25 / 32 MHz.
        const auto word =
            static_cast<std::uint32_t>((std::uint64_t{p.frequency_hz} << 25) / 32000000u);
        // Sync word 0x2B with control bits 0x44 (registers 0x0740/0x0741).
        const std::uint8_t sync[2] = {
            static_cast<std::uint8_t>((p.sync_word & 0xf0) | 0x04),
            static_cast<std::uint8_t>(((p.sync_word & 0x0f) << 4) | 0x04)};
        if (!command(0x98, cal, 2) || !wait_busy(100) || !set_frequency(word) ||
            !set_modulation(p, bandwidth(p)) || !packet_params(p.preamble, 0xff) ||
            !write_register(0x0740, sync, 2))
            return false;
        // Errata 15.1: receiver sensitivity bit depends on 500 kHz bandwidth.
        // Errata 15.4: with standard IQ, bit 2 of 0x0736 must be set.
        const bool widest = p.bandwidth_hz == 500000;
        if (!change_register(0x0889, widest ? 0 : 0x04, widest ? 0x04 : 0) ||
            !change_register(0x0736, 0x04, 0))
            return false;
        const std::int8_t power = p.power_dbm > 22   ? std::int8_t{22}
                                  : p.power_dbm < -9 ? std::int8_t{-9}
                                                     : p.power_dbm;
        const std::uint8_t pa[4] = {0x04, 0x07, 0x00, 0x01};  // SX1262 high-power PA, up to +22 dBm
        const std::uint8_t tx[2] = {static_cast<std::uint8_t>(power), 0x04};  // 200 us ramp
        const std::uint8_t ocp[1] = {0x38};  // 140 mA; SetPaConfig resets it
        // DIO1: what the driver looks for, and the timeout.
        const std::uint32_t wanted = chip.tx_done | chip.rx_done | chip.hearing | chip.bad | 0x0200;
        std::uint8_t irq[8]{};
        put_bits(irq, wanted);
        put_bits(irq + 2, wanted);
        return command(0x95, pa, 4) && command(0x8E, tx, 2) && write_register(0x08E7, ocp, 1) &&
               command(chip.set_irq, irq, 8);
    }
    // Datasheet image-calibration bands; otherwise about +/- 5 MHz around the
    // channel in 4 MHz units, both values odd as in the datasheet table
    // (the first rounded down to odd, the second up to odd).
    static void image_band(std::uint32_t hz, std::uint8_t* out) noexcept {
        constexpr std::uint32_t mhz = 1000000u;
        if (hz >= 902 * mhz && hz <= 928 * mhz) {
            out[0] = 0xE1;
            out[1] = 0xE9;
            return;
        }
        if (hz >= 863 * mhz && hz <= 870 * mhz) {
            out[0] = 0xD7;
            out[1] = 0xDB;
            return;
        }
        if (hz >= 779 * mhz && hz <= 787 * mhz) {
            out[0] = 0xC1;
            out[1] = 0xC5;
            return;
        }
        if (hz >= 470 * mhz && hz <= 510 * mhz) {
            out[0] = 0x75;
            out[1] = 0x81;
            return;
        }
        if (hz >= 430 * mhz && hz <= 440 * mhz) {
            out[0] = 0x6B;
            out[1] = 0x6F;
            return;
        }
        std::uint8_t lo = static_cast<std::uint8_t>((hz - 4 * mhz - mhz) / (4 * mhz));
        std::uint8_t hi = static_cast<std::uint8_t>((hz + 4 * mhz + mhz) / (4 * mhz));
        out[0] = (lo % 2) ? lo : static_cast<std::uint8_t>(lo - 1);
        out[1] = (hi % 2) ? hi : static_cast<std::uint8_t>(hi + 1);
    }

    bool power_up() noexcept override {
        if (!answer_pins()) return false;
        gpio_config_t out{};
        out.pin_bit_mask = std::uint64_t{1} << pins_.reset;
        out.mode = GPIO_MODE_OUTPUT;
        const auto reset = pin(pins_.reset);
        if (gpio_set_level(reset, 0) != ESP_OK || gpio_config(&out) != ESP_OK) return false;
        if (!board_.radio_power(true)) return false;
        pause(10);
        gpio_set_level(reset, 1);
        pause(10);
        powered_ = true;
        char version[16]{};
        if (!wait_busy(500) ||
            !read_register(0x0320, reinterpret_cast<std::uint8_t*>(version), 15) ||
            std::strncmp(version, "SX126", 5) != 0)
            return not_ours();
        const std::uint8_t tcxo[4] = {tcxo_, 0x00, 0x01, 0x40};  // 5 ms in 15.625 us steps
        const std::uint8_t one[1] = {0x01}, all[1] = {0x7f}, zero2[2] = {0, 0};
        const std::uint8_t gain[1] = {0x96};  // boosted receive gain (0x08AC)
        // Clear the oscillator error left from before the TCXO was powered, then calibrate.
        if (!standby() || !command(0x07, zero2, 2) || !command(0x97, tcxo, 4) ||
            !command(0x89, all, 1))
            return false;
        pause(5);
        std::uint8_t errors[2]{};
        if (!wait_busy(200) || !read(0x17, nullptr, 0, errors, 2)) return false;
        // XOSC start failure (bit 5) means no working TCXO: stop.
        if (errors[1] & 0x20) return false;
        const std::uint8_t fallback[1] = {0x20};  // standby RC after TX/RX
        // Errata 15.2: TX clamp configuration (0x08D8 |= 0x1E).
        return change_register(0x08D8, 0x1E, 0) && command(0x07, zero2, 2) &&
               command(0x9D, one, 1) && command(0x96, one, 1) && command(0x8A, one, 1) &&
               command(0x8F, zero2, 2) && command(0x93, fallback, 1) &&
               write_register(0x08AC, gain, 1);
    }

    const std::uint8_t tcxo_;
};

}  // namespace meshable::native_radio
