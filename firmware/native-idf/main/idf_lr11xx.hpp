#pragma once
// LoRa radios of Semtech's LR11x0 family: the LR1121 of the stock T-LoRa Pager
// (experimental, v0.1.215) and the LR1110 of the SenseCAP T1000-E (v0.1.264).
//
// Reset, TCXO, RF switch, DC-DC regulator, calibration, modem and packet
// parameters. What they share with the SX1262 is in idf_lora_chip.hpp; what a
// board has of its own is an Lr11xxBoard.
//
// Command bytes, IRQ bits, TCXO delay, RF switch table and PA selection
// follow Semtech's LR1121 command set as used by RadioLib 7 (MIT). No vendor code
// is linked.
#include "idf_lora_chip.hpp"

namespace meshable::native_radio {

struct Lr11xxBoard {
    LoRaPins pins;
    std::uint8_t kind;        // what the chip calls itself: 1 LR1110, 3 LR1121
    std::uint8_t clock;       // the voltage of its crystal: 0 is 1.6 V, 6 is 3.0 V
    std::uint8_t antenna[8];  // which DIO switch it: used, standby, RX, TX, TX_HP, ...
    bool high_band;           // 2.4 GHz, too
};

class IdfLr11xx : public IdfLoRaChip {
public:
    IdfLr11xx(RadioBoard& board, const Lr11xxBoard& own) noexcept
        : IdfLoRaChip(board, own.pins, chip), own_(own) {}

    std::int8_t max_power_dbm(bool wide) const noexcept override { return wide ? 13 : 22; }
    // 150-960 MHz and 2.4 GHz, in the bandwidths the chip has.
    bool can(const mesh::meshtastic::LoRaParams& p) const noexcept override {
        if (p.wide && !own_.high_band) return false;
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
        if (version[1] != own_.kind) return not_ours();
        firmware_ = base::big<std::uint16_t>(version + 2);
        std::uint8_t errors[2]{};
        const std::uint8_t tcxo[4] = {own_.clock, 0x00, 0x00, 163};  // 5 ms in 30.52 us steps
        const std::uint8_t one[1] = {0x01}, lora[1] = {0x02}, all[1] = {0x3f};
        const std::uint8_t none[8] = {};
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
        return command(0x0112, own_.antenna, 8) && command(0x0110, one, 1) &&
               command(0x0227, one, 1);
    }

    const Lr11xxBoard& own_;
    std::uint16_t firmware_{};
};

}  // namespace meshable::native_radio
