#pragma once
// Simulated LoRa chips for the radio driver tests (v0.1.241). Each answers SPI
// transactions the way its Semtech datasheet describes and drives the BUSY
// and IRQ pins through the GPIO stub. They log every command, can fail the
// Nth transaction, and can hold BUSY high. The drivers under test reach them
// through sdk_spi_stub::polling_hook (see attach()).
#include "../native-idf/main/idf_lr1121.hpp"
#include "../native-idf/main/idf_sx1262.hpp"
#include "meshable/mesh/meshcore_node.hpp"
#include <cstring>
#include <map>
#include <vector>

namespace meshable_sim {
using namespace meshable;

// SX1262 (SX126x): 8-bit opcodes, status byte in every answer, registers.
struct SimSx1262 {
    native_radio::Sx1262Pins pins;
    std::map<std::uint16_t, std::uint8_t> reg;
    std::uint8_t buffer[256]{};
    std::uint16_t irq{}, errors{};
    std::uint8_t rx_len{}, rx_offset{}, rssi_raw{}, snr_raw{};
    enum class Mode { standby, rx, tx } mode{Mode::standby};
    std::vector<std::vector<std::uint8_t>> log;  // every transaction sent
    bool busy_stuck{};
    int fail_at{-1}, calls{};

    explicit SimSx1262(native_radio::Sx1262Pins p = native_radio::tdeck_sx1262) : pins(p) {
        const char* version = "SX1261 V2D 2D02";  // what an SX1262 reports at 0x0320
        for (std::uint16_t i = 0; i < 16; ++i)
            reg[0x0320 + i] = static_cast<std::uint8_t>(version[i]);
        reg[0x08D8] = 0xC0;  // TX clamp before the errata fix
        reg[0x0889] = 0x00;
        reg[0x0736] = 0x09;
        pins_idle();
    }
    void pins_idle() {
        sdk_gpio_stub::levels[pins.busy] = busy_stuck ? 1 : 0;
        sdk_gpio_stub::levels[pins.irq] = irq ? 1 : 0;
    }
    esp_err_t transact(spi_transaction_t* t) {
        if (calls++ == fail_at) return ESP_ERR_INVALID_STATE;
        const auto* tx = static_cast<const std::uint8_t*>(t->tx_buffer);
        auto* rx = static_cast<std::uint8_t*>(t->rx_buffer);
        const std::size_t n = t->length / 8;
        log.emplace_back(tx, tx + n);
        std::memset(rx, 0, n);
        const std::uint16_t addr = n >= 3 ? static_cast<std::uint16_t>(tx[1] << 8 | tx[2]) : 0;
        switch (tx[0]) {
            case 0x1D:  // ReadRegister: op, addr, status, data
                for (std::size_t i = 4; i < n; ++i)
                    rx[i] = reg[static_cast<std::uint16_t>(addr + i - 4)];
                break;
            case 0x0D:  // WriteRegister
                for (std::size_t i = 3; i < n; ++i)
                    reg[static_cast<std::uint16_t>(addr + i - 3)] = tx[i];
                break;
            case 0x0E:  // WriteBuffer: op, offset, data
                for (std::size_t i = 2; i < n; ++i)
                    buffer[(tx[1] + i - 2) & 0xff] = tx[i];
                break;
            case 0x1E:  // ReadBuffer: op, offset, status, data
                for (std::size_t i = 3; i < n; ++i)
                    rx[i] = buffer[(tx[1] + i - 3) & 0xff];
                break;
            case 0x12:  // GetIrqStatus
                rx[2] = static_cast<std::uint8_t>(irq >> 8);
                rx[3] = static_cast<std::uint8_t>(irq);
                break;
            case 0x02:  // ClearIrqStatus
                irq = static_cast<std::uint16_t>(irq & ~(tx[1] << 8 | tx[2]));
                break;
            case 0x13:  // GetRxBufferStatus
                rx[2] = rx_len;
                rx[3] = rx_offset;
                break;
            case 0x14:  // GetPacketStatus
                rx[2] = rssi_raw;
                rx[3] = snr_raw;
                break;
            case 0x17:  // GetDeviceErrors
                rx[2] = static_cast<std::uint8_t>(errors >> 8);
                rx[3] = static_cast<std::uint8_t>(errors);
                break;
            case 0x80:
                mode = Mode::standby;
                break;
            case 0x82:
                mode = Mode::rx;
                break;
            case 0x83:
                mode = Mode::tx;
                break;
            default:
                break;
        }
        pins_idle();
        return ESP_OK;
    }
    // The last transaction that began with `op`.
    const std::vector<std::uint8_t>* last(std::uint8_t op) const {
        for (auto it = log.rbegin(); it != log.rend(); ++it)
            if (!it->empty() && (*it)[0] == op) return &*it;
        return nullptr;
    }
    bool sent(std::vector<std::uint8_t> want) const {
        for (const auto& t : log)
            if (t == want) return true;
        return false;
    }
    void finish_tx() {
        mode = Mode::standby;  // fallback after TX
        irq |= 0x0001;
        pins_idle();
    }
    void deliver(const std::vector<std::uint8_t>& frame, std::uint8_t rssi, std::uint8_t snr,
                 std::uint16_t extra = 0) {
        rx_offset = 0x40;
        rx_len = static_cast<std::uint8_t>(frame.size());
        for (std::size_t i = 0; i < frame.size(); ++i)
            buffer[(rx_offset + i) & 0xff] = frame[i];
        rssi_raw = rssi;
        snr_raw = snr;
        irq |= 0x0002 | 0x0010 | extra;
        pins_idle();
    }
};

// LR1121 (LR11xx): 16-bit opcodes, answers in a second transaction behind
// Stat1, the IRQ status returned while GetStatus is sent.
struct SimLr1121 {
    std::uint8_t buffer[256]{};
    std::uint32_t irq{};
    std::uint16_t errors{};
    std::uint8_t use_case{0x03}, fw_major{0x01}, fw_minor{0x03};  // LR1121, firmware 0x0103
    std::uint8_t rx_len{}, rx_offset{}, rssi_raw{}, snr_raw{};
    enum class Mode { standby, rx, tx } mode{Mode::standby};
    std::vector<std::vector<std::uint8_t>> log;
    std::vector<std::uint8_t> answer;  // what the next read phase returns after Stat1
    bool busy_stuck{};
    int fail_at{-1}, calls{};

    SimLr1121() { pins_idle(); }
    void pins_idle() {
        sdk_gpio_stub::levels[pager_board::radio_busy] = busy_stuck ? 1 : 0;
        sdk_gpio_stub::levels[pager_board::radio_irq] = irq ? 1 : 0;
    }
    static std::vector<std::uint8_t> be32(std::uint32_t v) {
        return {std::uint8_t(v >> 24), std::uint8_t(v >> 16), std::uint8_t(v >> 8),
                std::uint8_t(v)};
    }
    esp_err_t transact(spi_transaction_t* t) {
        if (calls++ == fail_at) return ESP_ERR_INVALID_STATE;
        const auto* tx = static_cast<const std::uint8_t*>(t->tx_buffer);
        auto* rx = static_cast<std::uint8_t*>(t->rx_buffer);
        const std::size_t n = t->length / 8;
        std::memset(rx, 0, n);
        if (tx[0] == 0x00) {  // read phase: Stat1, then the answer
            for (std::size_t i = 1; i < n && i - 1 < answer.size(); ++i)
                rx[i] = answer[i - 1];
            answer.clear();
            pins_idle();
            return ESP_OK;
        }
        log.emplace_back(tx, tx + n);
        const std::uint16_t op = static_cast<std::uint16_t>(tx[0] << 8 | tx[1]);
        switch (op) {
            case 0x0100: {  // GetStatus: Stat1, Stat2, IrqStatus during the command
                const auto v = be32(irq);
                for (std::size_t i = 0; i < 4 && 2 + i < n; ++i)
                    rx[2 + i] = v[i];
                break;
            }
            case 0x0101:
                answer = {0x22, use_case, fw_major, fw_minor};
                break;
            case 0x010D:
                answer = {std::uint8_t(errors >> 8), std::uint8_t(errors)};
                break;
            case 0x0114:  // ClearIrq
                irq &= ~(std::uint32_t{tx[2]} << 24 | std::uint32_t{tx[3]} << 16 |
                         std::uint32_t{tx[4]} << 8 | tx[5]);
                break;
            case 0x0109:  // WriteBuffer8
                for (std::size_t i = 2; i < n; ++i)
                    buffer[i - 2] = tx[i];
                break;
            case 0x010A:  // ReadBuffer8: offset, length
                answer.assign(tx[3], 0);
                for (std::size_t i = 0; i < tx[3]; ++i)
                    answer[i] = buffer[(tx[2] + i) & 0xff];
                break;
            case 0x0203:
                answer = {rx_len, rx_offset};
                break;
            case 0x0204:
                answer = {rssi_raw, snr_raw, rssi_raw};
                break;
            case 0x011C:
                mode = Mode::standby;
                break;
            case 0x0209:
                mode = Mode::rx;
                break;
            case 0x020A:
                mode = Mode::tx;
                break;
            default:
                break;
        }
        pins_idle();
        return ESP_OK;
    }
    const std::vector<std::uint8_t>* last(std::uint16_t op) const {
        for (auto it = log.rbegin(); it != log.rend(); ++it)
            if (it->size() >= 2 && ((*it)[0] << 8 | (*it)[1]) == op) return &*it;
        return nullptr;
    }
    bool sent(std::vector<std::uint8_t> want) const {
        for (const auto& t : log)
            if (t == want) return true;
        return false;
    }
    void finish_tx() {
        mode = Mode::standby;
        irq |= 1u << 2;
        pins_idle();
    }
    void deliver(const std::vector<std::uint8_t>& frame, std::uint8_t rssi, std::uint8_t snr,
                 std::uint32_t extra = 0) {
        rx_offset = 0x10;
        rx_len = static_cast<std::uint8_t>(frame.size());
        for (std::size_t i = 0; i < frame.size(); ++i)
            buffer[(rx_offset + i) & 0xff] = frame[i];
        rssi_raw = rssi;
        snr_raw = snr;
        irq |= (1u << 3) | (1u << 5) | extra;
        pins_idle();
    }
};

// The chip on the bus: one of the simulations, or nothing (every read zero).
struct Bus {
    SimSx1262* sx{};
    SimLr1121* lr{};
    static Bus& the() {
        static Bus b;
        return b;
    }
    static esp_err_t hook(spi_device_handle_t, spi_transaction_t* t) {
        auto& b = the();
        if (b.sx) return b.sx->transact(t);
        if (b.lr) return b.lr->transact(t);
        std::memset(t->rx_buffer, 0, t->length / 8);
        return ESP_OK;
    }
};
inline void attach(SimSx1262* sx, SimLr1121* lr) {
    Bus::the().sx = sx;
    Bus::the().lr = lr;
    sdk_spi_stub::polling_hook = Bus::hook;
}

struct SimBoard final : native_radio::RadioBoard {
    FakeSpiDevice dev{};
    bool ready{true}, powered{}, power_ok{true};
    unsigned power_offs{};
    bool radio_ready() noexcept override { return ready; }
    bool radio_power(bool on) noexcept override {
        if (!on) ++power_offs;
        powered = on && power_ok;
        return on ? power_ok : true;
    }
    spi_device_handle_t radio_spi() noexcept override { return &dev; }
};

// Meshtastic LongFast on US slot 20, asking for more power than any chip has.
mesh::meshtastic::LoRaParams long_fast_us() {
    mesh::meshtastic::LoRaParams p{};
    p.frequency_hz = 906875000;
    p.bandwidth_hz = 250000;
    p.spreading_factor = 11;
    p.coding_rate = 5;
    p.preamble = 16;
    p.sync_word = 0x2B;
    p.power_dbm = 30;  // above the chip's limit: clamped
    return p;
}

// Every region with every preset it offers, and MeshCore's: what the app can
// ask a radio for (v0.1.250).
template <typename Check>
void every_setting(Check check) {
    namespace mt = contacts::meshtastic;
    for (const auto& region : mt::regions) {
        const auto list = mt::presets(region.profile);
        for (std::size_t i = 0; i < list.size; ++i) {
            const auto p = mesh::meshtastic::params({region.code, list.codes[i], 0}, {});
            check(region.code, list.codes[i], p);
        }
    }
    for (const auto& preset : contacts::meshcore::presets)
        check(0, 0, mesh::core_params(preset.settings));
}

// An SPI failure at any step of receiving or sending is a fault that is said
// once, with the chip in reset and without power (v0.1.262: also while a broken
// frame is cleared, which one of the two drivers had passed over).
template <class Rig>
void failures_on_the_air(std::uint32_t crc_error) {
    using Event = meshable::mesh::LoRaRadio::Event;
    const auto frame_comes = [](Rig& r, std::uint32_t error) {
        r.chip.deliver({1, 2, 3}, 100, 0, error);
        meshable::mesh::LoRaRadio::Frame f{};
        return r.radio.poll(f);
    };
    const auto one_goes = [](Rig& r, std::uint32_t) {
        const std::uint8_t one[] = {1};
        return r.radio.transmit(one, 1) ? Event::none : Event::fault;
    };
    const auto at_every_step = [](auto step, std::uint32_t error, Event normal) {
        int steps = 0;
        for (int fail = -1; fail < steps; ++fail) {
            Rig r;
            CHECK(r.radio.configure(long_fast_us()));
            const int before = r.chip.calls;
            if (fail >= 0) r.chip.fail_at = before + fail;
            const auto got = step(r, error);
            if (fail < 0) {
                CHECK(got == normal && !r.radio.faulted());
                steps = r.chip.calls - before;
                CHECK(steps >= 2);
                continue;
            }
            CHECK(r.radio.faulted() && !r.board.powered);
            meshable::mesh::LoRaRadio::Frame f{};
            if (got != Event::fault) CHECK(r.radio.poll(f) == Event::fault);
        }
    };
    at_every_step(frame_comes, 0, Event::received);
    at_every_step(frame_comes, crc_error, Event::none);
    at_every_step(one_goes, 0, Event::none);
}

}  // namespace meshable_sim
