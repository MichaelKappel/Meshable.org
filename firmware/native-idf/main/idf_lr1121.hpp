#pragma once
// LR1121 LoRa radio for the stock T-LoRa Pager (experimental, v0.1.215; chip
// selection with the SX1262 driver in idf_pager_radio.hpp from v0.1.217).
//
// Implements mesh::LoRaRadio for the Meshtastic node: reset, TCXO (3.0 V),
// RF switch on DIO5/DIO6, DC-DC regulator, calibration, LoRa modem and packet
// parameters, continuous receive, one transmission at a time.
//
// Command bytes, IRQ bits, TCXO delay, RF switch table and PA selection
// follow Semtech's LR1121 command set as used by RadioLib 7 (MIT) and the
// Meshtastic tlora-pager variant (TCXO 3.0 V, DIO5/DIO6 switch: RX = DIO6,
// TX and TX_HP = DIO5). No vendor code is linked.
//
// Bus discipline: one owner task, synchronous SPI on the shared SPI2 bus
// between display strips. Every BUSY wait is bounded; any timeout, an
// unexpected chip type or a failed SPI call latches a fault, puts the
// radio to standby and removes its power rail.
#include "meshable/mesh/node.hpp"
#include "bus/pager_pins.hpp"
#include "idf_radio_board.hpp"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <cstring>

namespace meshable::native_radio {

class IdfLr1121 final : public mesh::LoRaRadio {
public:
    explicit IdfLr1121(RadioBoard& board) noexcept : board_(board) {}

    // Each call after a fault starts again from a fresh reset; the contacts
    // app limits retries (a failed start waits for a settings change or the
    // user turning LoRa off and on).
    bool configure(const mesh::meshtastic::LoRaParams& p) noexcept override {
        if (fault_) {
            fault_ = fault_reported_ = false;
            powered_ = configured_ = transmitting_ = false;
        }
        if (!powered_ && !power_up()) return fail();
        if (!can(p)) return false;  // not a radio fault: not possible on the LR1121
        const auto bw = bandwidth_code(p.bandwidth_hz, p.wide);
        const bool wide = p.wide;
        if (!standby()) return fail();
        if (!wide) {
            // Image calibration for +/- 4 MHz around the channel, in 4 MHz units.
            const std::uint8_t cal[2] = {
                static_cast<std::uint8_t>((p.frequency_hz - 4000000u - 1000000u) / 4000000u),
                static_cast<std::uint8_t>((p.frequency_hz + 4000000u + 1000000u - 1) / 4000000u +
                                          1)};
            if (!command(0x0111, cal, 2) || !wait_busy(100)) return fail();
        }
        std::uint8_t f[4];
        be32(f, p.frequency_hz);
        const std::uint8_t cr =
            static_cast<std::uint8_t>(p.coding_rate - 4);  // 4/5 .. 4/8 short interleaver
        const std::uint8_t mod[4] = {p.spreading_factor, bw, cr,
                                     static_cast<std::uint8_t>(p.low_data_rate ? 1 : 0)};
        const std::uint8_t sync[1] = {p.sync_word};
        if (!command(0x020B, f, 4) || !command(0x020F, mod, 4) ||
            !packet_params(p.preamble, 0xff) || !command(0x022B, sync, 1))
            return fail();
        // PA: high-frequency PA at 2.4 GHz; above 14 dBm the high-power PA on VBAT.
        std::int8_t power = p.power_dbm;
        std::uint8_t pa[4] = {0x00, 0x00, 0x04, 0x07};
        if (wide) {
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
        if (!command(0x0215, pa, 4) || !command(0x0211, tx, 2)) return fail();
        // IRQ on DIO9 (GPIO 14): TX done, RX done, preamble, header valid,
        // header error, CRC error, timeout.
        constexpr std::uint32_t mask =
            (1u << 2) | (1u << 3) | (1u << 4) | (1u << 5) | (1u << 6) | (1u << 7) | (1u << 10);
        std::uint8_t irq[8]{};
        be32(irq, mask);
        if (!command(0x0113, irq, 8) || !clear_irq() || !receive()) return fail();
        params_ = p;
        configured_ = true;
        return true;
    }

    bool transmit(const std::uint8_t* data, std::size_t size) noexcept override {
        if (fault_ || !configured_ || transmitting_ || !data || !size || size > 255) return false;
        if (!standby() || !packet_params(params_.preamble, static_cast<std::uint8_t>(size)) ||
            !command(0x0109, data, size) || !clear_irq())
            return fail();
        const std::uint8_t timeout[3] = {0, 0, 0};
        if (!command(0x020A, timeout, 3)) return fail();
        transmitting_ = true;
        busy_since_ = 0;
        tx_deadline_ = esp_timer_get_time() +
                       static_cast<std::int64_t>(mesh::meshtastic::airtime_us(params_, size)) * 2 +
                       2000000;
        return true;
    }

    bool channel_busy() noexcept override {
        if (!configured_ || transmitting_) return transmitting_;
        refresh();
        // A preamble that never became a packet stops counting after 3 s.
        if (busy_since_ && esp_timer_get_time() - busy_since_ > 3000000) busy_since_ = 0;
        return busy_since_ != 0;
    }

    Event poll(Frame& out) noexcept override {
        if (fault_) {
            if (!fault_reported_) {
                fault_reported_ = true;
                return Event::fault;
            }
            return Event::none;
        }
        if (!configured_) return Event::none;
        if (transmitting_ && esp_timer_get_time() > tx_deadline_) {
            transmitting_ = false;
            if (!standby() || !clear_irq() || !packet_params(params_.preamble, 0xff) || !receive())
                fail();
            return Event::tx_failed;
        }
        const auto irq = refresh();
        if (!irq) return Event::none;
        if (transmitting_ && (irq & (1u << 2))) {
            transmitting_ = false;
            if (!clear_irq() || !packet_params(params_.preamble, 0xff) || !receive()) {
                fail();
                return Event::fault;
            }
            return Event::tx_done;
        }
        if (!(irq & (1u << 3))) return Event::none;
        busy_since_ = 0;
        const bool bad = irq & ((1u << 6) | (1u << 7));
        if (bad) {
            clear_irq();
            return Event::none;
        }
        std::uint8_t status[2]{}, pkt[3]{};
        if (!read(0x0203, nullptr, 0, status, 2) || !read(0x0204, nullptr, 0, pkt, 3)) {
            fail();
            return Event::fault;
        }
        const std::uint8_t len = status[0], offset = status[1];
        if (len) {
            const std::uint8_t req[2] = {offset, len};
            if (!read(0x010A, req, 2, out.data.data(), len)) {
                fail();
                return Event::fault;
            }
        }
        if (!clear_irq()) {
            fail();
            return Event::fault;
        }
        if (!len) return Event::none;
        out.size = len;
        out.rssi_dbm = static_cast<std::int16_t>(-static_cast<int>(pkt[0]) / 2);
        out.snr_db = static_cast<std::int8_t>(static_cast<std::int8_t>(pkt[1]) / 4);
        return Event::received;
    }

    void sleep() noexcept override {
        if (powered_) {
            (void)standby();
            gpio_set_level(static_cast<gpio_num_t>(pager_board::radio_reset), 0);
            (void)board_.radio_power(false);
        }
        powered_ = configured_ = transmitting_ = false;
    }
    std::int8_t max_power_dbm(bool wide) const noexcept override { return wide ? 13 : 22; }

    // 150-960 MHz and 2.4 GHz, in the bandwidths the chip has.
    bool can(const mesh::meshtastic::LoRaParams& p) const noexcept override {
        const bool in_band = p.wide ? p.frequency_hz >= 2400000000u && p.frequency_hz <= 2500000000u
                                    : p.frequency_hz >= 150000000u && p.frequency_hz <= 960000000u;
        return in_band && bandwidth_code(p.bandwidth_hz, p.wide) && p.spreading_factor >= 5 &&
               p.spreading_factor <= 12 && p.coding_rate >= 5 && p.coding_rate <= 8;
    }
    bool faulted() const noexcept { return fault_; }
    // After a fault the owner may try once more later (fresh reset).
    void clear_fault() noexcept { fault_ = fault_reported_ = false; }
    std::uint16_t firmware() const noexcept { return firmware_; }
    // True after GetVersion answered with another chip type (not a fault:
    // the Pager radio selector then tries the SX1262 driver).
    bool wrong_chip() const noexcept { return wrong_chip_; }

private:
    static void be32(std::uint8_t* p, std::uint32_t v) noexcept {
        p[0] = static_cast<std::uint8_t>(v >> 24);
        p[1] = static_cast<std::uint8_t>(v >> 16);
        p[2] = static_cast<std::uint8_t>(v >> 8);
        p[3] = static_cast<std::uint8_t>(v);
    }
    static std::uint8_t bandwidth_code(std::uint32_t hz, bool wide) noexcept {
        if (wide) {
            switch (hz) {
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
        switch (hz) {
            case 62500:
                return 0x03;
            case 125000:
                return 0x04;
            case 250000:
                return 0x05;
            case 500000:
                return 0x06;
            default:
                return 0;  // 15.6 kHz ham presets and 1625 kHz are not available
        }
    }
    bool fail() noexcept {
        if (!fault_) {
            fault_ = true;
            fault_reported_ = false;
            gpio_set_level(static_cast<gpio_num_t>(pager_board::radio_reset), 0);
            (void)board_.radio_power(false);
            powered_ = configured_ = transmitting_ = false;
        }
        return false;
    }
    bool wait_busy(unsigned ms) noexcept {
        const auto end = esp_timer_get_time() + static_cast<std::int64_t>(ms) * 1000;
        while (gpio_get_level(static_cast<gpio_num_t>(pager_board::radio_busy))) {
            if (esp_timer_get_time() > end) return false;
            if (ms > 2) vTaskDelay(1);
        }
        return true;
    }
    bool transfer(const std::uint8_t* tx, std::uint8_t* rx, std::size_t n) noexcept {
        if (!board_.radio_ready() || !n || n > sizeof buffer_) return false;
        spi_transaction_t t{};
        t.length = n * 8;
        std::memcpy(buffer_, tx, n);
        t.tx_buffer = buffer_;
        t.rx_buffer = rx_;
        if (spi_device_polling_transmit(board_.radio_spi(), &t) != ESP_OK) return false;
        if (rx) std::memcpy(rx, rx_, n);
        return true;
    }
    bool command(std::uint16_t op, const std::uint8_t* params, std::size_t n) noexcept {
        if (!wait_busy(20)) return false;
        std::uint8_t tx[2 + 256];
        if (n > 256) return false;
        tx[0] = static_cast<std::uint8_t>(op >> 8);
        tx[1] = static_cast<std::uint8_t>(op);
        if (n) std::memcpy(tx + 2, params, n);
        return transfer(tx, nullptr, 2 + n);
    }
    // Command phase, then a read phase whose first byte is status (dropped).
    bool read(std::uint16_t op, const std::uint8_t* params, std::size_t n, std::uint8_t* out,
              std::size_t m) noexcept {
        if (!command(op, params, n) || !wait_busy(20)) return false;
        std::uint8_t zero[1 + 255]{}, rx[1 + 255];
        if (m > 255 || !transfer(zero, rx, 1 + m)) return false;
        std::memcpy(out, rx + 1, m);
        return true;
    }
    bool standby() noexcept {
        const std::uint8_t rc[1] = {0x00};
        return command(0x011C, rc, 1);
    }
    bool clear_irq() noexcept {
        std::uint8_t all[4];
        be32(all, 0xffffffffu);
        return command(0x0114, all, 4);
    }
    bool packet_params(std::uint16_t preamble, std::uint8_t length) noexcept {
        // Explicit header, CRC on, standard IQ.
        const std::uint8_t pp[6] = {static_cast<std::uint8_t>(preamble >> 8),
                                    static_cast<std::uint8_t>(preamble),
                                    0x00,
                                    length,
                                    0x01,
                                    0x00};
        return command(0x0210, pp, 6);
    }
    bool receive() noexcept {
        const std::uint8_t cont[3] = {0xff, 0xff, 0xff};
        return command(0x0209, cont, 3);
    }
    // Reads IRQ status (GetStatus returns Stat1, Stat2, IrqStatus during the
    // command phase) only when the IRQ line is high. Latches "busy" on a
    // preamble or valid header and clears those two bits.
    std::uint32_t refresh() noexcept {
        if (!gpio_get_level(static_cast<gpio_num_t>(pager_board::radio_irq))) return 0;
        if (!wait_busy(20)) {
            fail();
            return 0;
        }
        const std::uint8_t tx[6] = {0x01, 0x00, 0, 0, 0, 0};
        std::uint8_t rx[6]{};
        if (!transfer(tx, rx, 6)) {
            fail();
            return 0;
        }
        const std::uint32_t irq = std::uint32_t{rx[2]} << 24 | std::uint32_t{rx[3]} << 16 |
                                  std::uint32_t{rx[4]} << 8 | rx[5];
        if (!transmitting_ && (irq & ((1u << 4) | (1u << 5))) && !(irq & (1u << 3))) {
            if (!busy_since_) busy_since_ = esp_timer_get_time();
            std::uint8_t bits[4];
            be32(bits, (1u << 4) | (1u << 5));
            if (!command(0x0114, bits, 4)) fail();
        }
        return irq;
    }
    bool power_up() noexcept {
        wrong_chip_ = false;
        for (int pin : {pager_board::radio_busy, pager_board::radio_irq}) {
            gpio_config_t in{};
            in.pin_bit_mask = std::uint64_t{1} << pin;
            in.mode = GPIO_MODE_INPUT;
            if (gpio_config(&in) != ESP_OK) return false;
        }
        if (!board_.radio_power(true)) return false;
        vTaskDelay(pdMS_TO_TICKS(10) + 1);
        const auto reset = static_cast<gpio_num_t>(pager_board::radio_reset);
        gpio_set_level(reset, 0);
        vTaskDelay(pdMS_TO_TICKS(2) + 1);
        gpio_set_level(reset, 1);
        vTaskDelay(pdMS_TO_TICKS(20) + 1);
        if (!wait_busy(500)) return false;
        powered_ = true;
        std::uint8_t version[4]{};
        if (!read(0x0101, nullptr, 0, version, 4)) return false;
        wrong_chip_ = version[1] != 0x03;  // 0x03 = LR1121
        if (wrong_chip_) return false;
        firmware_ = static_cast<std::uint16_t>(version[2] << 8 | version[3]);
        std::uint8_t errors[2]{};
        const std::uint8_t tcxo[4] = {0x06, 0x00, 0x00, 163};  // 3.0 V, 5 ms in 30.52 us steps
        const std::uint8_t one[1] = {0x01}, lora[1] = {0x02}, all[1] = {0x3f};
        const std::uint8_t none[8] = {};
        // DIO5 and DIO6 drive the RF switch: standby off, RX DIO6, TX/TX_HP DIO5.
        const std::uint8_t rfsw[8] = {0x03, 0x00, 0x02, 0x01, 0x01, 0x00, 0x00, 0x00};
        if (!standby() || !read(0x010D, nullptr, 0, errors, 2) || !command(0x010E, nullptr, 0) ||
            !command(0x0117, tcxo, 4) || !command(0x012A, one, 1) || !command(0x020E, lora, 1) ||
            !command(0x0213, one, 1) || !clear_irq() || !command(0x0113, none, 8) ||
            !command(0x010F, all, 1))
            return false;
        vTaskDelay(pdMS_TO_TICKS(5) + 1);
        if (!wait_busy(200) || !read(0x010D, nullptr, 0, errors, 2)) return false;
        // The TCXO must start (HF_XOSC_START_ERR, bit 5). Other calibration
        // flags (such as the absent 32 kHz crystal) do not stop LoRa use.
        if (errors[1] & 0x20) return false;
        if (!command(0x0112, rfsw, 8) || !command(0x0110, one, 1) || !command(0x0227, one, 1))
            return false;
        return true;
    }

    RadioBoard& board_;
    mesh::meshtastic::LoRaParams params_{};
    bool powered_{}, configured_{}, transmitting_{}, fault_{}, fault_reported_{}, wrong_chip_{};
    std::int64_t tx_deadline_{}, busy_since_{};
    std::uint16_t firmware_{};
    std::uint8_t buffer_[2 + 256]{};
    std::uint8_t rx_[2 + 256]{};
};

}  // namespace meshable::native_radio
