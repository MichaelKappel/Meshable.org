#pragma once
// ST25R3916 NFC reader on the stock T-LoRa Pager (experimental, v0.1.215):
// reads and writes NFC Forum Type 2 tags (NTAG213/215/216) for join tags.
//
// ISO 14443-A at 106 kbit/s only: REQA, anticollision and select for 4- or
// 7-byte UIDs with one tag in the field, then NTAG READ (16 bytes) and WRITE
// (one 4-byte page). Register addresses, direct commands and the NFC-A
// receiver settings come from the ST25R3916 datasheet values used by ST's
// RFAL; no ST code is linked. IRQ status is polled over SPI (the NFC IRQ pin
// assignment differs between LilyGO sources), and the reader is powered only
// while a read or write is in progress.
#include "meshable/contacts/nfc.hpp"
#include "bus/pager_pins.hpp"
#include "driver/spi_master.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <algorithm>
#include <array>
#include <cstring>

namespace meshable::native_nfc {

class NfcBoard {
public:
    virtual bool nfc_ready() noexcept = 0;
    virtual bool nfc_power(bool on) noexcept = 0;
    virtual spi_device_handle_t nfc_spi() noexcept = 0;

protected:
    ~NfcBoard() = default;
};

class IdfSt25r3916 final : public contacts::Nfc {
public:
    explicit IdfSt25r3916(NfcBoard& board) noexcept : board_(board) {}

    bool start_read() noexcept override { return start(false, nullptr, 0); }
    bool start_write(const std::uint8_t* area, std::size_t size) noexcept override {
        if (!area || !size || size % 4 || size > data_.size()) return false;
        return start(true, area, size);
    }

    Result poll(std::uint8_t* out, std::size_t capacity, std::size_t& size) noexcept override {
        size = 0;
        switch (state_) {
            case State::off:
                return Result::unavailable;
            case State::done_read: {
                const auto n = read_size_ < capacity ? read_size_ : capacity;
                std::memcpy(out, data_.data(), n);
                size = n;
                return Result::read;
            }
            case State::done_write:
                return Result::written;
            case State::too_small:
                return Result::too_small;
            case State::locked:
                return Result::locked;
            case State::failed:
                return Result::failed;
            case State::broken:
                return Result::unavailable;
            case State::searching:
                break;
        }
        // One tag attempt every 150 ms; a whole read or write runs in this
        // call once a tag answers (a few milliseconds per page).
        const auto now = esp_timer_get_time();
        if (now < next_try_) return Result::pending;
        next_try_ = now + 150000;
        if (!select_tag()) return Result::pending;
        if (writing_)
            write_tag();
        else
            read_tag();
        field(false);
        return Result::pending;
    }

    void stop() noexcept override {
        if (state_ != State::off) {
            field(false);
            (void)write_reg(0x02, 0x00);  // oscillator and receiver off
            (void)board_.nfc_power(false);
        }
        state_ = State::off;
    }

private:
    enum class State : std::uint8_t {
        off,
        searching,
        done_read,
        done_write,
        too_small,
        locked,
        failed,
        broken
    };

    bool start(bool write, const std::uint8_t* area, std::size_t size) noexcept {
        stop();
        writing_ = write;
        if (write) {
            std::memcpy(data_.data(), area, size);
            write_size_ = size;
        }
        if (!board_.nfc_power(true)) return false;
        vTaskDelay(pdMS_TO_TICKS(10) + 1);
        if (!init()) {
            (void)board_.nfc_power(false);
            state_ = State::off;
            return false;
        }
        state_ = State::searching;
        next_try_ = 0;
        return true;
    }

    // ---- SPI: mode 1, address byte then data -----------------------------------
    bool transfer(const std::uint8_t* tx, std::uint8_t* rx, std::size_t n) noexcept {
        if (!board_.nfc_ready() || !n || n > sizeof tx_) return false;
        std::memcpy(tx_, tx, n);
        spi_transaction_t t{};
        t.length = n * 8;
        t.tx_buffer = tx_;
        t.rx_buffer = rx_;
        if (spi_device_polling_transmit(board_.nfc_spi(), &t) != ESP_OK) return false;
        if (rx) std::memcpy(rx, rx_, n);
        return true;
    }
    bool write_reg(std::uint8_t reg, std::uint8_t v) noexcept {
        if (reg & 0x40) {  // space B
            const std::uint8_t tx[3] = {0xfb, static_cast<std::uint8_t>(reg & 0x3f), v};
            return transfer(tx, nullptr, 3);
        }
        const std::uint8_t tx[2] = {reg, v};
        return transfer(tx, nullptr, 2);
    }
    bool read_regs(std::uint8_t reg, std::uint8_t* out, std::size_t n) noexcept {
        std::uint8_t tx[8]{}, rx[8]{};
        if (n > 6) return false;
        tx[0] = static_cast<std::uint8_t>(0x40 | reg);
        if (!transfer(tx, rx, n + 1)) return false;
        std::memcpy(out, rx + 1, n);
        return true;
    }
    bool command(std::uint8_t cmd) noexcept { return transfer(&cmd, nullptr, 1); }
    bool set_bits(std::uint8_t reg, std::uint8_t mask, std::uint8_t value) noexcept {
        std::uint8_t v{};
        return read_regs(reg, &v, 1) &&
               write_reg(reg, static_cast<std::uint8_t>((v & ~mask) | (value & mask)));
    }

    bool init() noexcept {
        std::uint8_t id{}, aux{};
        if (!command(0xc1) ||          // set default
            !write_reg(0x01, 0x98) ||  // IO_CONF2: 3 V supply, MISO pull-downs
            !read_regs(0x3f, &id, 1))
            return false;
        const auto type = id & 0xf8;
        if (type != 0x28 && type != 0x30) return false;  // ST25R3916 or ST25R3916B
        if (!write_reg(0x16, 0) || !write_reg(0x17, 0) || !write_reg(0x18, 0) ||
            !write_reg(0x19, 0))
            return false;
        if (!set_bits(0x02, 0x80, 0x80)) return false;  // oscillator on
        const auto end = esp_timer_get_time() + 20000;
        do {
            if (!read_regs(0x31, &aux, 1)) return false;
            if (aux & 0x10) break;
        } while (esp_timer_get_time() < end);
        if (!(aux & 0x10)) return false;
        std::uint8_t irq[4];
        // Regulators, NFC-A poller, 106 kbit/s, correlator receiver settings.
        return command(0xd6) && (vTaskDelay(pdMS_TO_TICKS(5) + 1), true) &&
               read_regs(0x1a, irq, 4) && write_reg(0x03, 0x08) && write_reg(0x04, 0x00) &&
               write_reg(0x05, 0x00) && write_reg(0x0b, 0x08) && write_reg(0x0c, 0x2d) &&
               write_reg(0x0d, 0x00) && write_reg(0x0e, 0x00) && write_reg(0x40 | 0x0c, 0x51) &&
               write_reg(0x40 | 0x0d, 0x00) && write_reg(0x40 | 0x30, 0x40) &&
               write_reg(0x40 | 0x31, 0x03) && write_reg(0x40 | 0x32, 0x40) &&
               write_reg(0x40 | 0x33, 0x03) && set_bits(0x0a, 0x04, 0x00) &&  // correlator receiver
               write_reg(0x12, 0x00) &&                         // no-response timer in 64/fc steps
               write_reg(0x10, 0x04) && write_reg(0x11, 0x23);  // about 5 ms
    }

    void field(bool on) noexcept {
        if (on) {
            (void)set_bits(0x02, 0x48, 0x48);  // receiver and transmitter on
            vTaskDelay(pdMS_TO_TICKS(5) + 1);  // guard time before the first command
        } else {
            (void)set_bits(0x02, 0x48, 0x00);
        }
    }

    // One frame out and the response back. `bits` = valid bits in the last
    // transmitted byte (0 = whole byte). Returns received byte count or -1.
    int transceive(const std::uint8_t* tx, std::size_t n, bool crc_out, bool crc_in,
                   bool anticollision, std::uint8_t* rx, std::size_t cap,
                   std::uint8_t command_code = 0) noexcept {
        std::uint8_t irq[4];
        if (!command(0xdb) || !read_regs(0x1a, irq, 4) ||
            !set_bits(0x0a, 0x80, crc_in ? 0x00 : 0x80) ||
            !write_reg(0x05, anticollision ? 0x01 : 0x00))
            return -1;
        if (command_code) {
            if (!command(command_code)) return -1;  // REQA: the chip builds the short frame
        } else {
            if (!write_reg(0x22, static_cast<std::uint8_t>(n >> 5)) ||
                !write_reg(0x23, static_cast<std::uint8_t>((n & 0x1f) << 3)))
                return -1;
            std::uint8_t load[1 + 32];
            if (n > 32) return -1;
            load[0] = 0x80;
            std::memcpy(load + 1, tx, n);
            if (!transfer(load, nullptr, 1 + n) || !command(crc_out ? 0xc4 : 0xc5)) return -1;
        }
        const auto end = esp_timer_get_time() + 20000;
        std::uint32_t seen = 0;
        while (esp_timer_get_time() < end) {
            if (!read_regs(0x1a, irq, 4)) return -1;
            seen |=
                std::uint32_t{irq[0]} | std::uint32_t{irq[1]} << 8 | std::uint32_t{irq[2]} << 16;
            if (seen & 0x10) break;        // end of receive
            if (seen & 0x4000) return -1;  // no response
        }
        if (!(seen & 0x10)) return -1;
        if (seen & (0x800000 | 0x400000 | 0x200000 | 0x100000)) return -1;  // CRC, parity, framing
        if (!anticollision && (seen & 0x04)) return -1;                     // collision
        std::uint8_t fs[2]{};
        if (!read_regs(0x1e, fs, 2)) return -1;
        std::size_t count = fs[0] | std::size_t{(fs[1] >> 6) & 3u} << 8;
        if (count > cap) return -1;
        if (count) {
            std::uint8_t cmd[1 + 32]{}, data[1 + 32]{};
            if (count > 32) return -1;
            cmd[0] = 0x9f;
            if (!transfer(cmd, data, 1 + count)) return -1;
            std::memcpy(rx, data + 1, count);
        }
        return static_cast<int>(count);
    }

    // REQA, then anticollision and select through up to three cascade levels.
    bool select_tag() noexcept {
        field(true);
        std::uint8_t atqa[2];
        if (transceive(nullptr, 0, false, false, false, atqa, sizeof atqa, 0xc6) != 2) {
            field(false);
            return false;
        }
        static constexpr std::uint8_t levels[3] = {0x93, 0x95, 0x97};
        for (unsigned level = 0; level < 3; ++level) {
            std::uint8_t ac[2] = {levels[level], 0x20}, uid[5];
            if (transceive(ac, 2, false, false, true, uid, sizeof uid) != 5 ||
                static_cast<std::uint8_t>(uid[0] ^ uid[1] ^ uid[2] ^ uid[3]) != uid[4]) {
                field(false);
                return false;
            }
            std::uint8_t sel[7] = {levels[level], 0x70, uid[0], uid[1], uid[2], uid[3], uid[4]},
                         sak[1];
            if (transceive(sel, 7, true, true, false, sak, sizeof sak) != 1) {
                field(false);
                return false;
            }
            if (!(sak[0] & 0x04)) return true;  // UID complete
        }
        field(false);
        return false;
    }

    bool read_page4(std::uint8_t page, std::uint8_t* out16) noexcept {
        const std::uint8_t cmd[2] = {0x30, page};
        return transceive(cmd, 2, true, true, false, out16, 16) == 16;
    }

    void read_tag() noexcept {
        std::uint8_t cc[16];
        if (!read_page4(3, cc)) return;  // tag moved away: keep looking
        const std::size_t capacity = cc[0] == 0xe1 ? std::size_t{cc[2]} * 8 : 0;
        if (!capacity) {
            state_ = State::failed;
            return;
        }
        std::size_t n = 0;
        while (n < capacity && n < data_.size()) {
            std::uint8_t block[16];
            if (!read_page4(static_cast<std::uint8_t>(4 + n / 4), block)) {
                state_ = State::failed;
                return;
            }
            // Never past the buffer, whatever size the tag claims (v0.1.242: a
            // capability container above 888 bytes overran it by up to 8 bytes).
            const std::size_t room = std::min(capacity, data_.size()) - n;
            const auto take = room < 16 ? room : std::size_t{16};
            std::memcpy(data_.data() + n, block, take);
            n += take;
            // Stop at the terminator TLV once the NDEF TLV is complete.
            if (data_[0] == 0x03 && n >= 2) {
                const std::size_t len =
                    data_[1] == 0xff
                        ? (n >= 4 ? (std::size_t{data_[2]} << 8 | data_[3]) + 4 : capacity)
                        : std::size_t{data_[1]} + 2;
                if (n >= len + 1) break;
            }
        }
        read_size_ = n;
        state_ = State::done_read;
    }

    void write_tag() noexcept {
        std::uint8_t cc[16];
        if (!read_page4(3, cc)) return;
        const std::size_t capacity = cc[0] == 0xe1 ? std::size_t{cc[2]} * 8 : 0;
        // Capability container byte 3: read access in the high nibble, write
        // access in the low nibble (0x0F marks a read-only tag; v0.1.242, was
        // the high nibble, so a locked tag failed instead of saying locked).
        if (cc[0] == 0xe1 && (cc[3] & 0x0f)) {
            state_ = State::locked;
            return;
        }
        if (write_size_ > capacity) {
            state_ = capacity ? State::too_small : State::failed;
            return;
        }
        for (std::size_t at = 0; at < write_size_; at += 4) {
            std::uint8_t cmd[6] = {0xa2,          static_cast<std::uint8_t>(4 + at / 4),
                                   data_[at],     data_[at + 1],
                                   data_[at + 2], data_[at + 3]};
            std::uint8_t ack[1]{};
            // 4-bit ACK (0xA), no CRC.
            if (transceive(cmd, 6, true, false, false, ack, sizeof ack) != 1 ||
                (ack[0] & 0x0f) != 0x0a) {
                state_ = State::failed;
                return;
            }
        }
        for (std::size_t at = 0; at < write_size_; at += 16) {
            std::uint8_t block[16];
            if (!read_page4(static_cast<std::uint8_t>(4 + at / 4), block)) {
                state_ = State::failed;
                return;
            }
            const auto n = write_size_ - at < 16 ? write_size_ - at : 16;
            if (std::memcmp(block, data_.data() + at, n) != 0) {
                state_ = State::failed;
                return;
            }
        }
        state_ = State::done_write;
    }

    NfcBoard& board_;
    State state_{State::off};
    bool writing_{};
    std::array<std::uint8_t, 888> data_{};
    std::size_t read_size_{}, write_size_{};
    std::int64_t next_try_{};
    std::uint8_t tx_[40]{}, rx_[40]{};
};

}  // namespace meshable::native_nfc
