#pragma once
// SX1262 LoRa radio for the T-Deck Plus (experimental, v0.1.216).
//
// Implements mesh::LoRaRadio for the Meshtastic node: reset, TCXO on DIO3
// (1.8 V), RF switch on DIO2, DC-DC regulator, calibration, LoRa modem and
// packet parameters, continuous receive, one transmission at a time.
//
// Pins from the Meshtastic t-deck variant (CS 9, RESET 17, BUSY 13, DIO1 45,
// shared SPI2 with the display and SD card; peripherals powered by GPIO 10).
// Opcodes, register addresses, sync-word layout and PA settings follow the
// Semtech SX126x datasheet as used by RadioLib 7 (MIT). No vendor code linked.
//
// One owner task, synchronous SPI between display updates. Every BUSY wait
// is bounded; a timeout, a chip that does not identify as SX126x or a failed
// SPI call latches a fault and holds the radio in reset.
#include "meshable/mesh/node.hpp"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <cstring>

namespace meshable::native_radio {

class Sx1262Board {
public:
    virtual bool radio_ready() noexcept = 0;
    virtual spi_device_handle_t radio_spi() noexcept = 0;

protected:
    ~Sx1262Board() = default;
};

class IdfSx1262 final : public mesh::LoRaRadio {
public:
    static constexpr int reset_pin = 17, busy_pin = 13, irq_pin = 45;

    explicit IdfSx1262(Sx1262Board& board) noexcept : board_(board) {}

    bool configure(const mesh::meshtastic::LoRaParams& p) noexcept override {
        if (fault_) {
            fault_ = fault_reported_ = false;
            powered_ = configured_ = transmitting_ = false;
        }
        if (!powered_ && !power_up()) return fail();
        const auto bw = bandwidth_code(p.bandwidth_hz);
        // Sub-GHz only (150-960 MHz); no 2.4 GHz on this chip.
        if (p.wide || !bw || p.frequency_hz < 150000000u || p.frequency_hz > 960000000u || p.spreading_factor < 5 ||
            p.spreading_factor > 12 || p.coding_rate < 5 || p.coding_rate > 8)
            return false;
        if (!standby()) return fail();
        const std::uint8_t cal[2] = {static_cast<std::uint8_t>((p.frequency_hz - 4000000u - 1000000u) / 4000000u),
                                     static_cast<std::uint8_t>((p.frequency_hz + 4000000u + 1000000u - 1) / 4000000u + 1)};
        if (!command(0x98, cal, 2) || !wait_busy(100)) return fail();
        // Frequency word = f * 2^25 / 32 MHz.
        const std::uint32_t word = static_cast<std::uint32_t>((std::uint64_t{p.frequency_hz} << 25) / 32000000u);
        std::uint8_t f[4];
        be32(f, word);
        const std::uint8_t mod[4] = {p.spreading_factor, bw, static_cast<std::uint8_t>(p.coding_rate - 4),
                                     static_cast<std::uint8_t>(p.low_data_rate ? 1 : 0)};
        // Sync word 0x2B with control bits 0x44 (registers 0x0740/0x0741).
        const std::uint8_t sync[4] = {0x07, 0x40, static_cast<std::uint8_t>((p.sync_word & 0xf0) | 0x04),
                                      static_cast<std::uint8_t>(((p.sync_word & 0x0f) << 4) | 0x04)};
        if (!command(0x86, f, 4) || !command(0x8B, mod, 4) || !packet_params(p.preamble, 0xff) ||
            !command(0x0D, sync, 4))
            return fail();
        std::int8_t power = p.power_dbm;
        if (power > 22) power = 22;
        if (power < -9) power = -9;
        const std::uint8_t pa[4] = {0x04, 0x07, 0x00, 0x01};    // SX1262 high-power PA, up to +22 dBm
        const std::uint8_t tx[2] = {static_cast<std::uint8_t>(power), 0x04};  // 200 us ramp
        const std::uint8_t ocp[3] = {0x08, 0xE7, 0x38};          // over-current limit 140 mA
        if (!command(0x95, pa, 4) || !command(0x8E, tx, 2) || !command(0x0D, ocp, 3)) return fail();
        // DIO1: TX done, RX done, preamble, header valid, header error, CRC error, timeout.
        constexpr std::uint16_t mask = 0x0001 | 0x0002 | 0x0004 | 0x0010 | 0x0020 | 0x0040 | 0x0200;
        const std::uint8_t irq[8] = {mask >> 8, mask & 0xff, mask >> 8, mask & 0xff, 0, 0, 0, 0};
        if (!command(0x08, irq, 8) || !clear_irq() || !receive()) return fail();
        params_ = p;
        configured_ = true;
        return true;
    }

    bool transmit(const std::uint8_t* data, std::size_t size) noexcept override {
        if (fault_ || !configured_ || transmitting_ || !data || !size || size > 255) return false;
        std::uint8_t buf[1 + 255];
        buf[0] = 0x00;  // buffer offset
        std::memcpy(buf + 1, data, size);
        if (!standby() || !packet_params(params_.preamble, static_cast<std::uint8_t>(size)) ||
            !command(0x0E, buf, 1 + size) || !clear_irq())
            return fail();
        const std::uint8_t timeout[3] = {0, 0, 0};
        if (!command(0x83, timeout, 3)) return fail();
        transmitting_ = true;
        busy_since_ = 0;
        tx_deadline_ = esp_timer_get_time() + static_cast<std::int64_t>(mesh::meshtastic::airtime_us(params_, size)) * 2 +
                       2000000;
        return true;
    }

    bool channel_busy() noexcept override {
        if (!configured_ || transmitting_) return transmitting_;
        refresh();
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
            if (!standby() || !clear_irq() || !packet_params(params_.preamble, 0xff) || !receive()) fail();
            return Event::tx_failed;
        }
        const auto irq = refresh();
        if (!irq) return Event::none;
        if (transmitting_ && (irq & 0x0001)) {
            transmitting_ = false;
            if (!clear_irq() || !packet_params(params_.preamble, 0xff) || !receive()) {
                fail();
                return Event::fault;
            }
            return Event::tx_done;
        }
        if (!(irq & 0x0002)) return Event::none;
        busy_since_ = 0;
        if (irq & (0x0020 | 0x0040)) {
            clear_irq();
            return Event::none;
        }
        std::uint8_t status[2]{}, pkt[3]{};
        if (!query(0x13, status, 2) || !query(0x14, pkt, 3)) {
            fail();
            return Event::fault;
        }
        const std::uint8_t len = status[0], offset = status[1];
        if (len && !read_buffer(offset, out.data.data(), len)) {
            fail();
            return Event::fault;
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
            gpio_set_level(static_cast<gpio_num_t>(reset_pin), 0);
        }
        powered_ = configured_ = transmitting_ = false;
    }
    std::int8_t max_power_dbm(bool) const noexcept override { return 22; }
    bool faulted() const noexcept { return fault_; }

private:
    static void be32(std::uint8_t* p, std::uint32_t v) noexcept {
        p[0] = static_cast<std::uint8_t>(v >> 24);
        p[1] = static_cast<std::uint8_t>(v >> 16);
        p[2] = static_cast<std::uint8_t>(v >> 8);
        p[3] = static_cast<std::uint8_t>(v);
    }
    static std::uint8_t bandwidth_code(std::uint32_t hz) noexcept {
        switch (hz) {
            case 15600: return 0x01;
            case 62500: return 0x03;
            case 125000: return 0x04;
            case 250000: return 0x05;
            case 500000: return 0x06;
            default: return 0;
        }
    }
    bool fail() noexcept {
        if (!fault_) {
            fault_ = true;
            fault_reported_ = false;
            gpio_set_level(static_cast<gpio_num_t>(reset_pin), 0);
            powered_ = configured_ = transmitting_ = false;
        }
        return false;
    }
    bool wait_busy(unsigned ms) noexcept {
        const auto end = esp_timer_get_time() + static_cast<std::int64_t>(ms) * 1000;
        while (gpio_get_level(static_cast<gpio_num_t>(busy_pin))) {
            if (esp_timer_get_time() > end) return false;
            if (ms > 2) vTaskDelay(1);
        }
        return true;
    }
    bool transfer(const std::uint8_t* tx, std::uint8_t* rx, std::size_t n) noexcept {
        if (!board_.radio_ready() || !n || n > sizeof tx_) return false;
        std::memcpy(tx_, tx, n);
        spi_transaction_t t{};
        t.length = n * 8;
        t.tx_buffer = tx_;
        t.rx_buffer = rx_;
        if (spi_device_polling_transmit(board_.radio_spi(), &t) != ESP_OK) return false;
        if (rx) std::memcpy(rx, rx_, n);
        return true;
    }
    bool command(std::uint8_t op, const std::uint8_t* params, std::size_t n) noexcept {
        if (!wait_busy(20) || n > 256) return false;
        std::uint8_t tx[1 + 256];
        tx[0] = op;
        if (n) std::memcpy(tx + 1, params, n);
        return transfer(tx, nullptr, 1 + n);
    }
    // Opcode, one status byte, then `m` result bytes in the same transaction.
    bool query(std::uint8_t op, std::uint8_t* out, std::size_t m) noexcept {
        if (!wait_busy(20) || m > 16) return false;
        std::uint8_t tx[2 + 16]{}, rx[2 + 16]{};
        tx[0] = op;
        if (!transfer(tx, rx, 2 + m)) return false;
        std::memcpy(out, rx + 2, m);
        return true;
    }
    bool read_buffer(std::uint8_t offset, std::uint8_t* out, std::size_t m) noexcept {
        if (!wait_busy(20) || m > 255) return false;
        std::uint8_t tx[3 + 255]{}, rx[3 + 255]{};
        tx[0] = 0x1E;
        tx[1] = offset;
        if (!transfer(tx, rx, 3 + m)) return false;
        std::memcpy(out, rx + 3, m);
        return true;
    }
    bool read_register(std::uint16_t addr, std::uint8_t* out, std::size_t m) noexcept {
        if (!wait_busy(20) || m > 16) return false;
        std::uint8_t tx[4 + 16]{}, rx[4 + 16]{};
        tx[0] = 0x1D;
        tx[1] = static_cast<std::uint8_t>(addr >> 8);
        tx[2] = static_cast<std::uint8_t>(addr);
        if (!transfer(tx, rx, 4 + m)) return false;
        std::memcpy(out, rx + 4, m);
        return true;
    }
    bool standby() noexcept {
        const std::uint8_t rc[1] = {0x00};
        return command(0x80, rc, 1);
    }
    bool clear_irq() noexcept {
        const std::uint8_t all[2] = {0x03, 0xff};
        return command(0x02, all, 2);
    }
    bool packet_params(std::uint16_t preamble, std::uint8_t length) noexcept {
        const std::uint8_t pp[6] = {static_cast<std::uint8_t>(preamble >> 8), static_cast<std::uint8_t>(preamble),
                                    0x00, length, 0x01, 0x00};  // explicit header, CRC on, standard IQ
        return command(0x8C, pp, 6);
    }
    bool receive() noexcept {
        const std::uint8_t cont[3] = {0xff, 0xff, 0xff};
        return command(0x82, cont, 3);
    }
    std::uint16_t refresh() noexcept {
        if (!gpio_get_level(static_cast<gpio_num_t>(irq_pin))) return 0;
        std::uint8_t r[2]{};
        if (!query(0x12, r, 2)) {
            fail();
            return 0;
        }
        const std::uint16_t irq = static_cast<std::uint16_t>(r[0] << 8 | r[1]);
        if (!transmitting_ && (irq & (0x0004 | 0x0010)) && !(irq & 0x0002)) {
            if (!busy_since_) busy_since_ = esp_timer_get_time();
            const std::uint8_t bits[2] = {0x00, 0x14};
            if (!command(0x02, bits, 2)) fail();
        }
        return irq;
    }
    bool power_up() noexcept {
        for (int pin : {busy_pin, irq_pin}) {
            gpio_config_t in{};
            in.pin_bit_mask = std::uint64_t{1} << pin;
            in.mode = GPIO_MODE_INPUT;
            if (gpio_config(&in) != ESP_OK) return false;
        }
        gpio_config_t out{};
        out.pin_bit_mask = std::uint64_t{1} << reset_pin;
        out.mode = GPIO_MODE_OUTPUT;
        const auto reset = static_cast<gpio_num_t>(reset_pin);
        if (gpio_set_level(reset, 0) != ESP_OK || gpio_config(&out) != ESP_OK) return false;
        vTaskDelay(pdMS_TO_TICKS(2) + 1);
        gpio_set_level(reset, 1);
        vTaskDelay(pdMS_TO_TICKS(10) + 1);
        if (!wait_busy(500)) return false;
        powered_ = true;
        char version[16]{};
        if (!read_register(0x0320, reinterpret_cast<std::uint8_t*>(version), 15) ||
            std::strncmp(version, "SX126", 5) != 0)
            return false;
        const std::uint8_t tcxo[4] = {0x02, 0x00, 0x01, 0x40};  // DIO3 1.8 V, 5 ms in 15.625 us steps
        const std::uint8_t one[1] = {0x01}, all[1] = {0x7f}, zero2[2] = {0, 0}, base[2] = {0, 0};
        const std::uint8_t gain[3] = {0x08, 0xAC, 0x96};       // boosted receive gain
        // Clear the oscillator error left from before the TCXO was enabled, then calibrate.
        if (!standby() || !command(0x97, tcxo, 4) || !command(0x07, zero2, 2) || !command(0x89, all, 1)) return false;
        vTaskDelay(pdMS_TO_TICKS(5) + 1);
        if (!wait_busy(200)) return false;
        std::uint8_t errors[2]{};
        if (!query(0x17, errors, 2)) return false;
        // XOSC start failure (bit 5) means no working TCXO: stop.
        if (errors[1] & 0x20) return false;
        if (!command(0x07, zero2, 2) || !command(0x9D, one, 1) || !command(0x96, one, 1) ||
            !command(0x8A, one, 1) || !command(0x8F, base, 2) || !command(0x0D, gain, 3))
            return false;
        return true;
    }

    Sx1262Board& board_;
    mesh::meshtastic::LoRaParams params_{};
    bool powered_{}, configured_{}, transmitting_{}, fault_{}, fault_reported_{};
    std::int64_t tx_deadline_{}, busy_since_{};
    std::uint8_t tx_[4 + 256]{}, rx_[4 + 256]{};
};

}  // namespace meshable::native_radio
