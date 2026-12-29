#pragma once
// LR1121 LoRa radio for the stock T-LoRa Pager (experimental, v0.1.215; chip
// selection with the SX1262 driver in idf_pager_radio.hpp from v0.1.217).
//
// Reset, TCXO (3.0 V), RF switch on DIO5/DIO6, DC-DC regulator, calibration,
// modem and packet parameters. What it shares with the SX1262 is in
// idf_lora_chip.hpp.
//
// Command bytes, IRQ bits, TCXO delay, RF switch table and PA selection
// follow Semtech's LR1121 command set as used by RadioLib 7 (MIT) and the
// Meshtastic tlora-pager variant (TCXO 3.0 V, DIO5/DIO6 switch: RX = DIO6,
// TX and TX_HP = DIO5). No vendor code is linked.
#include "bus/pager_pins.hpp"
#include "idf_lora_chip.hpp"

namespace meshable::native_radio {

class IdfLr1121 final : public IdfLoRaChip {
public:
    explicit IdfLr1121(RadioBoard& board) noexcept
        : IdfLoRaChip(board,
                      {pager_board::radio_reset, pager_board::radio_busy, pager_board::radio_irq},
                      chip) {}

    std::int8_t max_power_dbm(bool wide) const noexcept override { return wide ? 13 : 22; }
    // 150-960 MHz and 2.4 GHz, in the bandwidths the chip has.
    bool can(const mesh::meshtastic::LoRaParams& p) const noexcept override {
        const bool in_band = p.wide ? p.frequency_hz >= 2400000000u && p.frequency_hz <= 2500000000u
                                    : below_1_ghz(p);
        return in_band && bandwidth(p) && usual(p);
    }
    std::uint16_t firmware() const noexcept { return firmware_; }

private:
    static constexpr LoRaChip chip{
        2, 0x011C, 0x020B, 0x020F, 0x0210, 0x020A, 0x0209,  // command numbers have two bytes
        0x0100, 0, 0x0114, 0x0113, 4,                       // GetStatus: the answer follows at once
        // TX done; RX done; preamble, header valid; header error, CRC error
        1u << 2, 1u << 3, 1u << 4 | 1u << 5, 1u << 6 | 1u << 7, 0xffffffffu, 0x0109, 0, 0x0203,
        0x0204, 0x010A, 2};

    static std::uint8_t bandwidth(const mesh::meshtastic::LoRaParams& p) noexcept {
        // 15.6 kHz ham presets and 1625 kHz are not available.
        if (!p.wide) return bandwidth_code(p.bandwidth_hz);
        switch (p.bandwidth_hz) {
            case 203125:
                return 0x0d;
            case 406250:
                return 0x0e;
            case 812500:
                return 0x0f;
            default:
                return 0;
        }
    }
    // Command phase, then a read phase whose first byte is status (dropped).
    bool read(std::uint16_t op, const std::uint8_t* params, std::size_t n, std::uint8_t* out,
              std::size_t m) noexcept override {
        return command(op, params, n) && wait_busy(20) && fetch(0, 1, out, m);
    }

    bool tune(const mesh::meshtastic::LoRaParams& p) noexcept override {
        if (!p.wide) {
            // Image calibration for +/- 4 MHz around the channel, in 4 MHz units.
            const std::uint8_t cal[2] = {
                static_cast<std::uint8_t>((p.frequency_hz - 4000000u - 1000000u) / 4000000u),
                static_cast<std::uint8_t>((p.frequency_hz + 4000000u + 1000000u - 1) / 4000000u +
                                          1)};
            if (!command(0x0111, cal, 2) || !wait_busy(100)) return false;
        }
        const std::uint8_t sync[1] = {p.sync_word};
        if (!set_frequency(p.frequency_hz) || !set_modulation(p, bandwidth(p)) ||
            !packet_params(p.preamble, 0xff) || !command(0x022B, sync, 1))
            return false;
        // PA: high-frequency PA at 2.4 GHz; above 14 dBm the high-power PA on VBAT.
        std::int8_t power = p.power_dbm;
        std::uint8_t pa[4] = {0x00, 0x00, 0x04, 0x07};
        if (p.wide) {
            pa[0] = 0x02;
            if (power > 13) power = 13;
            if (power < -18) power = -18;
        } else if (power > 14) {
            pa[0] = 0x01;
            pa[1] = 0x01;
            if (power > 22) power = 22;
        } else if (power < -17) {
            power = -17;
        }
        const std::uint8_t tx[2] = {static_cast<std::uint8_t>(power), 0x02};  // 48 us ramp
        // DIO9 (GPIO 14): what the driver looks for, and the timeout.
        std::uint8_t irq[8]{};
        put_bits(irq, chip.tx_done | chip.rx_done | chip.hearing | chip.bad | 1u << 10);
        return command(0x0215, pa, 4) && command(0x0211, tx, 2) && command(chip.set_irq, irq, 8);
    }

    bool power_up() noexcept override {
        if (!answer_pins() || !board_.radio_power(true)) return false;
        pause(10);
        const auto reset = pin(pins_.reset);
        gpio_set_level(reset, 0);
        pause(2);
        gpio_set_level(reset, 1);
        pause(20);
        if (!wait_busy(500)) return false;
        powered_ = true;
        std::uint8_t version[4]{};
        if (!read(0x0101, nullptr, 0, version, 4)) return false;
        if (version[1] != 0x03) return not_ours();  // 0x03 = LR1121
        firmware_ = base::big<std::uint16_t>(version + 2);
        std::uint8_t errors[2]{};
        const std::uint8_t tcxo[4] = {0x06, 0x00, 0x00, 163};  // 3.0 V, 5 ms in 30.52 us steps
        const std::uint8_t one[1] = {0x01}, lora[1] = {0x02}, all[1] = {0x3f};
        const std::uint8_t none[8] = {};
        // DIO5 and DIO6 drive the RF switch: standby off, RX DIO6, TX/TX_HP DIO5.
        const std::uint8_t rfsw[8] = {0x03, 0x00, 0x02, 0x01, 0x01, 0x00, 0x00, 0x00};
        if (!standby() || !read(0x010D, nullptr, 0, errors, 2) || !command(0x010E, nullptr, 0) ||
            !command(0x0117, tcxo, 4) || !command(0x012A, one, 1) || !command(0x020E, lora, 1) ||
            !command(0x0213, one, 1) || !clear(chip.all) || !command(chip.set_irq, none, 8) ||
            !command(0x010F, all, 1))
            return false;
        pause(5);
        if (!wait_busy(200) || !read(0x010D, nullptr, 0, errors, 2)) return false;
        // The TCXO must start (HF_XOSC_START_ERR, bit 5). Other calibration
        // flags (such as the absent 32 kHz crystal) do not stop LoRa use.
        if (errors[1] & 0x20) return false;
        return command(0x0112, rfsw, 8) && command(0x0110, one, 1) && command(0x0227, one, 1);
    }

    std::uint16_t firmware_{};
};

}  // namespace meshable::native_radio
