#pragma once
// What the drivers of both LoRa chips have in common (v0.1.262): Semtech's
// SX1262 and LR1121 work the same way and differ in their command numbers and
// in how a reply comes back. idf_sx1262.hpp and idf_lr1121.hpp add what is
// their own: starting the chip and its modem settings.
//
// Implements mesh::LoRaRadio for the mesh nodes: continuous receive and one
// transmission at a time. One owner task, synchronous SPI. Every BUSY wait is
// bounded; a timeout or a failed SPI call latches a fault, holds the radio in
// reset and removes its power. Another chip than the driver's is reported by
// absent(), not as a fault.
#include "meshable/base/bytes.hpp"
#include "meshable/mesh/node.hpp"
#include "idf_radio_board.hpp"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <cstring>

namespace meshable::native_radio {

struct LoRaPins {
    int reset, busy, irq;
};
// The numbers of one chip.
struct LoRaChip {
    std::size_t op_size;  // bytes of a command number
    std::uint16_t standby, frequency, modulation, packet, transmit, receive;
    std::uint16_t interrupts;      // asks what happened,
    std::size_t interrupts_gap;    // with this many bytes before the answer
    std::uint16_t clear, set_irq;  // ... and answers it, and chooses what counts
    std::size_t irq_size;          // bytes of a set of interrupts
    std::uint32_t tx_done, rx_done, hearing, bad, all;
    std::uint16_t load;                      // puts a frame into the chip,
    std::size_t load_head;                   // after this many zeros
    std::uint16_t received, strength, take;  // its size and place, how strong, its bytes
    std::size_t take_size;                   // take(place) or take(place, size)
};

class IdfLoRaChip : public mesh::LoRaRadio {
public:
    IdfLoRaChip(const IdfLoRaChip&) = delete;
    IdfLoRaChip& operator=(const IdfLoRaChip&) = delete;

    // Each call after a fault starts again from a fresh reset; the contacts
    // app limits retries (a failed start waits for a settings change or the
    // user turning LoRa off and on).
    bool configure(const mesh::meshtastic::LoRaParams& p) noexcept final {
        if (fault_) {
            fault_ = fault_reported_ = false;
            powered_ = configured_ = transmitting_ = false;
        }
        if (!powered_) {
            absent_ = false;
            if (!power_up()) return absent_ ? false : fail();
        }
        if (!can(p)) return false;  // not a fault: this chip cannot do it
        if (!standby() || !tune(p) || !clear(chip_.all) || !receive()) return fail();
        params_ = p;
        configured_ = true;
        return true;
    }

    bool transmit(const std::uint8_t* data, std::size_t size) noexcept final {
        if (fault_ || !configured_ || transmitting_ || !data || !size || size > 255) return false;
        static constexpr std::uint8_t no_timeout[3]{};
        // Standby before loading the frame (the radio may be receiving).
        if (!standby() || !packet_params(params_.preamble, static_cast<std::uint8_t>(size)) ||
            !command(chip_.load, no_timeout, chip_.load_head, data, size) || !clear(chip_.all) ||
            !command(chip_.transmit, no_timeout, 3))
            return fail();
        transmitting_ = true;
        busy_since_ = 0;
        tx_deadline_ = esp_timer_get_time() +
                       static_cast<std::int64_t>(mesh::meshtastic::airtime_us(params_, size)) * 2 +
                       2000000;
        return true;
    }

    bool channel_busy() noexcept final {
        if (!configured_ || transmitting_) return transmitting_;
        refresh();
        // A preamble that never became a packet stops counting after 3 s.
        if (busy_since_ && esp_timer_get_time() - busy_since_ > 3000000) busy_since_ = 0;
        return busy_since_ != 0;
    }

    Event poll(Frame& out) noexcept final {
        if (fault_) {
            if (fault_reported_) return Event::none;
            fault_reported_ = true;
            return Event::fault;
        }
        if (!configured_) return Event::none;
        if (transmitting_ && esp_timer_get_time() > tx_deadline_) {
            transmitting_ = false;
            if (!standby() || !listen_again()) fail();
            return Event::tx_failed;
        }
        const auto irq = refresh();
        if (transmitting_ && (irq & chip_.tx_done)) {
            transmitting_ = false;
            return listen_again() ? Event::tx_done : broken();
        }
        if (!(irq & chip_.rx_done)) return Event::none;
        busy_since_ = 0;
        // Never trust "received" alone: drop frames with a header or CRC error.
        if (irq & chip_.bad) {
            // From standby, not only cleared: after a bad header an LR11x0 puts the
            // frames that follow at the wrong place in its memory (v0.1.264, as
            // MeshCore found).
            if (!standby() || !listen_again()) fail();
            return Event::none;
        }
        std::uint8_t place[2]{}, strength[3]{};  // size and offset; rssi, snr, rssi of the signal
        if (!read(chip_.received, nullptr, 0, place, 2) ||
            !read(chip_.strength, nullptr, 0, strength, 3))
            return broken();
        const std::uint8_t size = place[0], from[2] = {place[1], size};
        if (size && !read(chip_.take, from, chip_.take_size, out.data.data(), size))
            return broken();
        if (!clear(chip_.all)) return broken();
        if (!size) return Event::none;
        out.size = size;
        out.rssi_dbm = static_cast<std::int16_t>(-static_cast<int>(strength[0]) / 2);
        out.snr_db = static_cast<std::int8_t>(static_cast<std::int8_t>(strength[1]) / 4);
        return Event::received;
    }

    void sleep() noexcept final {
        if (powered_) (void)standby();
        off(powered_);
    }

    bool faulted() const noexcept { return fault_; }
    // True after another chip than this driver's (or none) answered.
    bool absent() const noexcept { return absent_; }

protected:
    IdfLoRaChip(RadioBoard& board, LoRaPins pins, const LoRaChip& chip) noexcept
        : board_(board), pins_(pins), chip_(chip) {}
    ~IdfLoRaChip() = default;

    // Powers the chip, resets it, makes sure it is the right one (not_ours()
    // when it is not) and prepares it for LoRa.
    virtual bool power_up() noexcept = 0;
    // Frequency, modem, power and interrupts, in standby.
    virtual bool tune(const mesh::meshtastic::LoRaParams& p) noexcept = 0;
    // Asks for `m` bytes, at most 255.
    virtual bool read(std::uint16_t op, const std::uint8_t* params, std::size_t n,
                      std::uint8_t* out, std::size_t m) noexcept = 0;

    // The modems of both chips have these in common.
    static bool usual(const mesh::meshtastic::LoRaParams& p) noexcept {
        return p.spreading_factor >= 5 && p.spreading_factor <= 12 && p.coding_rate >= 5 &&
               p.coding_rate <= 8;
    }
    static bool below_1_ghz(const mesh::meshtastic::LoRaParams& p) noexcept {
        return p.frequency_hz >= 150000000u && p.frequency_hz <= 960000000u;
    }
    static std::uint8_t bandwidth_code(std::uint32_t hz) noexcept {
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
                return 0;
        }
    }
    bool set_frequency(std::uint32_t word) noexcept {
        std::uint8_t f[4];
        base::put_big(f, word);
        return command(chip_.frequency, f, 4);
    }
    bool set_modulation(const mesh::meshtastic::LoRaParams& p, std::uint8_t bandwidth) noexcept {
        const std::uint8_t m[4] = {
            p.spreading_factor, bandwidth,
            static_cast<std::uint8_t>(p.coding_rate - 4),  // 4/5 .. 4/8 short interleaver
            static_cast<std::uint8_t>(p.low_data_rate ? 1 : 0)};
        return command(chip_.modulation, m, 4);
    }
    // Explicit header, CRC on, standard IQ.
    bool packet_params(std::uint16_t preamble, std::uint8_t length) noexcept {
        std::uint8_t pp[6] = {0, 0, 0x00, length, 0x01, 0x00};
        base::put_big(pp, preamble);
        return command(chip_.packet, pp, 6);
    }

    bool command(std::uint16_t op, const std::uint8_t* params, std::size_t n) noexcept {
        return command(op, params, n, nullptr, 0);
    }
    bool command(std::uint16_t op, const std::uint8_t* a, std::size_t an, const std::uint8_t* b,
                 std::size_t bn) noexcept {
        std::size_t at = 0;
        return wait_busy(20) && put_op(op, at) && put(a, an, at) && put(b, bn, at) && transfer(at);
    }
    // The answer comes while the question is still being sent, `gap` bytes
    // after it.
    bool ask(std::uint16_t op, const std::uint8_t* params, std::size_t n, std::size_t gap,
             std::uint8_t* out, std::size_t m) noexcept {
        std::size_t at = 0;
        return wait_busy(20) && put_op(op, at) && put(params, n, at) && fetch(at, gap, out, m);
    }
    // Sends `asked` bytes that are ready and zeros after them; takes the `m`
    // bytes that come after a gap.
    bool fetch(std::size_t asked, std::size_t gap, std::uint8_t* out, std::size_t m) noexcept {
        const auto from = asked + gap;
        if (from + m > sizeof tx_) return false;
        std::memset(tx_ + asked, 0, gap + m);
        if (!transfer(from + m)) return false;
        std::memcpy(out, rx_ + from, m);
        return true;
    }
    bool wait_busy(unsigned ms) noexcept {
        const auto end = esp_timer_get_time() + static_cast<std::int64_t>(ms) * 1000;
        while (gpio_get_level(pin(pins_.busy))) {
            if (esp_timer_get_time() > end) return false;
            if (ms > 2) vTaskDelay(1);
        }
        return true;
    }
    bool standby() noexcept {
        static constexpr std::uint8_t rc[1] = {0x00};
        return command(chip_.standby, rc, 1);
    }
    bool clear(std::uint32_t bits) noexcept {
        std::uint8_t b[4];
        put_bits(b, bits);
        return command(chip_.clear, b, chip_.irq_size);
    }
    void put_bits(std::uint8_t* out, std::uint32_t bits) const noexcept {
        std::uint8_t b[4];
        base::put_big(b, bits);
        std::memcpy(out, b + 4 - chip_.irq_size, chip_.irq_size);
    }
    bool answer_pins() noexcept {
        for (const int p : {pins_.busy, pins_.irq}) {
            gpio_config_t in{};
            in.pin_bit_mask = std::uint64_t{1} << p;
            in.mode = GPIO_MODE_INPUT;
            if (gpio_config(&in) != ESP_OK) return false;
        }
        return true;
    }
    static void pause(unsigned ms) noexcept { vTaskDelay(pdMS_TO_TICKS(ms) + 1); }
    static gpio_num_t pin(int n) noexcept { return static_cast<gpio_num_t>(n); }
    // Another chip answered, or none: hold reset and drop the power.
    bool not_ours() noexcept {
        absent_ = true;
        off(true);
        return false;
    }

    RadioBoard& board_;
    const LoRaPins pins_;
    bool powered_{};

private:
    bool fail() noexcept {
        if (!fault_) {
            fault_ = true;
            fault_reported_ = false;
            off(true);
        }
        return false;
    }
    Event broken() noexcept {
        fail();
        return Event::fault;
    }
    void off(bool power) noexcept {
        if (power) {
            gpio_set_level(pin(pins_.reset), 0);
            (void)board_.radio_power(false);
        }
        powered_ = configured_ = transmitting_ = false;
    }
    bool receive() noexcept {
        static constexpr std::uint8_t until_told[3] = {0xff, 0xff, 0xff};
        return command(chip_.receive, until_told, 3);
    }
    bool listen_again() noexcept {
        return clear(chip_.all) && packet_params(params_.preamble, 0xff) && receive();
    }
    // What happened, read only while the IRQ line is high. Notes "busy" on a
    // preamble or valid header and clears those two.
    std::uint32_t refresh() noexcept {
        if (!gpio_get_level(pin(pins_.irq))) return 0;
        std::uint8_t b[4]{};
        if (!ask(chip_.interrupts, nullptr, 0, chip_.interrupts_gap, b + 4 - chip_.irq_size,
                 chip_.irq_size)) {
            fail();
            return 0;
        }
        const auto irq = base::big<std::uint32_t>(b);
        if (!transmitting_ && (irq & chip_.hearing) && !(irq & chip_.rx_done)) {
            if (!busy_since_) busy_since_ = esp_timer_get_time();
            if (!clear(chip_.hearing)) fail();
        }
        return irq;
    }

    bool put_op(std::uint16_t op, std::size_t& at) noexcept {
        std::uint8_t b[2];
        base::put_big(b, op);
        return put(b + 2 - chip_.op_size, chip_.op_size, at);
    }
    bool put(const std::uint8_t* data, std::size_t n, std::size_t& at) noexcept {
        if (n > sizeof tx_ - at) return false;
        if (n) std::memcpy(tx_ + at, data, n);
        at += n;
        return true;
    }
    // Sends the first n bytes of tx_; what comes back lands in rx_.
    bool transfer(std::size_t n) noexcept {
        if (!board_.radio_ready() || !n) return false;
        spi_transaction_t t{};
        t.length = n * 8;
        t.tx_buffer = tx_;
        t.rx_buffer = rx_;
        return spi_device_polling_transmit(board_.radio_spi(), &t) == ESP_OK;
    }

    const LoRaChip& chip_;
    mesh::meshtastic::LoRaParams params_{};
    bool configured_{}, transmitting_{}, fault_{}, fault_reported_{}, absent_{};
    std::int64_t tx_deadline_{}, busy_since_{};
    std::uint8_t tx_[4 + 256]{}, rx_[4 + 256]{};
};

}  // namespace meshable::native_radio
