// SX1262 driver against a simulated chip (v0.1.241). The simulation answers
// SPI transactions as the Semtech SX126x datasheet describes them (opcodes,
// register reads with a status byte, buffer access, IRQ status) and drives the
// BUSY and DIO1 pins, so the real driver is checked end to end: power-up and
// calibration, the configuration it writes, transmit, receive, CRC errors,
// timeouts, a missing or wrong chip, and faults.
#include "check.hpp"
#include "sim_radio_chips.hpp"
#include <cstring>
#include <map>
#include <string>
#include <vector>

using namespace meshable;
using namespace meshable_sim;
using native_radio::IdfSx1262;

namespace {
std::int64_t clock_us = 1000000;
}
extern "C" std::int64_t esp_timer_get_time() {
    return clock_us += 50;  // every look at the clock takes a little time
}

namespace {
constexpr native_radio::Sx1262Pins pins = native_radio::tdeck_sx1262;  // reset 17, busy 13, DIO1 45

struct Rig {
    SimSx1262 chip;
    SimBoard board;
    IdfSx1262 radio{board, pins};
    Rig() { attach(&chip, nullptr); }
    ~Rig() { attach(nullptr, nullptr); }
};
}  // namespace

int main() {
    {
        // Power-up and configuration write what the datasheet asks for.
        Rig r;
        CHECK(r.radio.configure(long_fast_us()));
        CHECK(!r.radio.faulted() && !r.radio.absent() && r.board.powered);
        CHECK(sdk_gpio_stub::levels[pins.reset] == 1);
        CHECK(r.chip.sent({0x97, 0x02, 0x00, 0x01, 0x40}));  // TCXO 1.8 V, 5 ms
        CHECK(r.chip.sent({0x89, 0x7F}));                    // calibrate all blocks
        CHECK(r.chip.reg[0x08D8] == (0xC0 | 0x1E));          // errata 15.2 TX clamp
        CHECK(r.chip.sent({0x9D, 0x01}) && r.chip.sent({0x96, 0x01}) && r.chip.sent({0x8A, 0x01}));
        CHECK(r.chip.sent({0x8F, 0x00, 0x00}) && r.chip.sent({0x93, 0x20}));
        CHECK(r.chip.reg[0x08AC] == 0x96);       // boosted RX gain
        CHECK(r.chip.sent({0x98, 0xE1, 0xE9}));  // image calibration 902-928 MHz
        // RF frequency word = f x 2^25 / 32 MHz, computed independently here.
        const std::uint64_t word = (906875000ull * 33554432ull) / 32000000ull;
        CHECK(r.chip.sent({0x86, std::uint8_t(word >> 24), std::uint8_t(word >> 16),
                           std::uint8_t(word >> 8), std::uint8_t(word)}));
        CHECK(word == 0x38AE0000u);                        // 906.875 MHz
        CHECK(r.chip.sent({0x8B, 11, 0x05, 0x01, 0x00}));  // SF11, 250 kHz, CR 4/5, no LDRO
        CHECK(r.chip.sent({0x8C, 0x00, 16, 0x00, 0xFF, 0x01, 0x00}));     // preamble 16, CRC on
        CHECK(r.chip.reg[0x0740] == 0x24 && r.chip.reg[0x0741] == 0xB4);  // sync word 0x2B
        CHECK((r.chip.reg[0x0889] & 0x04) == 0x04);          // errata 15.1, not 500 kHz
        CHECK((r.chip.reg[0x0736] & 0x04) == 0x04);          // errata 15.4, standard IQ
        CHECK(r.chip.sent({0x95, 0x04, 0x07, 0x00, 0x01}));  // high-power PA
        CHECK(r.chip.sent({0x8E, 22, 0x04}));                // clamped to +22 dBm, 200 us ramp
        CHECK(r.chip.reg[0x08E7] == 0x38);                   // OCP 140 mA, after SetPaConfig
        CHECK(r.chip.sent({0x08, 0x02, 0x77, 0x02, 0x77, 0, 0, 0, 0}));  // IRQ mask on DIO1
        CHECK(r.chip.mode == SimSx1262::Mode::rx && r.chip.sent({0x82, 0xFF, 0xFF, 0xFF}));
    }
    {
        // Every region and preset below 1 GHz starts, is calibrated for a band
        // around its channel, in odd steps as in the datasheet's table, and
        // gets the frequency and bandwidth it asked for. 2.4 GHz and the 2 m
        // amateur bands are refused, and the pickers know it.
        unsigned tried = 0, bands = 0;
        std::map<std::vector<std::uint8_t>, unsigned> seen;
        every_setting([&](unsigned, unsigned, const auto& p) {
            REQUIRE(p.has_value());
            Rig r;
            if (p->wide || p->frequency_hz < 150000000u) {
                CHECK(!r.radio.can(*p) && !r.radio.configure(*p) && !r.radio.faulted());
                return;
            }
            ++tried;
            CHECK(r.radio.can(*p) && r.radio.configure(*p));
            const auto* cal = r.chip.last(0x98);
            const auto* f = r.chip.last(0x86);
            const auto* mod = r.chip.last(0x8B);
            REQUIRE(cal && f && mod && cal->size() == 3 && f->size() == 5 && mod->size() == 5);
            const double mhz = p->frequency_hz / 1e6;
            CHECK((*cal)[1] % 2 == 1 && (*cal)[2] % 2 == 1);
            CHECK((*cal)[1] * 4.0 < mhz && (*cal)[2] * 4.0 > mhz);
            bands += !seen[{(*cal)[1], (*cal)[2]}]++;
            const std::uint32_t word = std::uint32_t{(*f)[1]} << 24 | std::uint32_t{(*f)[2]} << 16 |
                                       std::uint32_t{(*f)[3]} << 8 | (*f)[4];
            const double off = word * 32e6 / 33554432.0 - p->frequency_hz;
            CHECK(off > -1.0 && off < 1.0);
            // Table 13-47: 0x01 is 15.63 kHz, 0x03 62.5, then doubling.
            const std::map<std::uint32_t, unsigned> width = {
                {15600, 1}, {62500, 3}, {125000, 4}, {250000, 5}, {500000, 6}};
            CHECK(width.count(p->bandwidth_hz) && width.at(p->bandwidth_hz) == (*mod)[2]);
            CHECK((*mod)[1] == p->spreading_factor && (*mod)[3] + 4 == p->coding_rate &&
                  (*mod)[4] == p->low_data_rate);
        });
        CHECK(tried > 100 && bands >= 5);
    }
    {
        // 500 kHz clears the sensitivity bit; low power is kept, not clamped up.
        Rig r;
        auto p = long_fast_us();
        p.bandwidth_hz = 500000;
        p.power_dbm = -20;
        r.chip.reg[0x0889] = 0x04;
        CHECK(r.radio.configure(p));
        CHECK((r.chip.reg[0x0889] & 0x04) == 0);
        CHECK(r.chip.last(0x8E) && (*r.chip.last(0x8E))[1] == static_cast<std::uint8_t>(-9));
    }
    {
        // Parameters this chip cannot do are refused without a fault.
        Rig r;
        for (int k = 0; k < 4; ++k) {
            auto p = long_fast_us();
            if (k == 0) p.wide = true;
            if (k == 1) p.spreading_factor = 13;
            if (k == 2) p.frequency_hz = 2400000000u;
            if (k == 3) p.bandwidth_hz = 300000;
            CHECK(!r.radio.configure(p) && !r.radio.faulted());
        }
        CHECK(r.radio.configure(long_fast_us()));
    }
    {
        // Transmit, then back to receive on TX done.
        Rig r;
        CHECK(r.radio.configure(long_fast_us()));
        const std::uint8_t hello[] = {'h', 'e', 'l', 'l', 'o'};
        CHECK(r.radio.transmit(hello, sizeof hello));
        CHECK(std::memcmp(r.chip.buffer, hello, sizeof hello) == 0);
        CHECK(r.chip.sent({0x8C, 0x00, 16, 0x00, 5, 0x01, 0x00}) && r.chip.sent({0x83, 0, 0, 0}));
        CHECK(r.chip.mode == SimSx1262::Mode::tx && r.radio.channel_busy());
        CHECK(!r.radio.transmit(hello, sizeof hello));  // one at a time
        mesh::LoRaRadio::Frame f{};
        CHECK(r.radio.poll(f) == mesh::LoRaRadio::Event::none);
        r.chip.finish_tx();
        CHECK(r.radio.poll(f) == mesh::LoRaRadio::Event::tx_done);
        CHECK(r.chip.irq == 0 && r.chip.mode == SimSx1262::Mode::rx);
        CHECK((*r.chip.last(0x8C))[4] == 0xFF);  // receive any length again
        CHECK(!r.radio.transmit(hello, 0) && !r.radio.transmit(nullptr, 3));
        std::uint8_t big[256]{};
        CHECK(!r.radio.transmit(big, sizeof big));
    }
    {
        // A transmission that never finishes fails after twice its airtime plus 2 s.
        Rig r;
        CHECK(r.radio.configure(long_fast_us()));
        const std::uint8_t one[] = {1};
        CHECK(r.radio.transmit(one, 1));
        mesh::LoRaRadio::Frame f{};
        clock_us += 1000000;
        CHECK(r.radio.poll(f) == mesh::LoRaRadio::Event::none);
        clock_us += 10000000;
        CHECK(r.radio.poll(f) == mesh::LoRaRadio::Event::tx_failed);
        CHECK(r.chip.mode == SimSx1262::Mode::rx && !r.radio.faulted());
        CHECK(r.radio.transmit(one, 1));
    }
    {
        // A received frame with its RSSI and SNR (datasheet: -raw/2 dBm, signed raw/4 dB).
        Rig r;
        CHECK(r.radio.configure(long_fast_us()));
        mesh::LoRaRadio::Frame f{};
        r.chip.deliver({0xAA, 0xBB, 0xCC}, 180, static_cast<std::uint8_t>(-20));
        CHECK(r.radio.poll(f) == mesh::LoRaRadio::Event::received);
        CHECK(f.size == 3 && f.data[0] == 0xAA && f.data[2] == 0xCC);
        CHECK(f.rssi_dbm == -90 && f.snr_db == -5 && r.chip.irq == 0);
        r.chip.deliver({0x01}, 60, 40);
        CHECK(r.radio.poll(f) == mesh::LoRaRadio::Event::received && f.rssi_dbm == -30 &&
              f.snr_db == 10);
        // CRC or header errors are dropped, never delivered.
        r.chip.deliver({0x99, 0x98}, 100, 0, 0x0040);
        CHECK(r.radio.poll(f) == mesh::LoRaRadio::Event::none && r.chip.irq == 0);
        r.chip.deliver({0x99}, 100, 0, 0x0020);
        CHECK(r.radio.poll(f) == mesh::LoRaRadio::Event::none && r.chip.irq == 0);
        // An empty frame is not a frame.
        r.chip.deliver({}, 100, 0);
        CHECK(r.radio.poll(f) == mesh::LoRaRadio::Event::none && r.chip.irq == 0);
        CHECK(r.radio.poll(f) == mesh::LoRaRadio::Event::none);  // DIO1 low: no SPI
    }
    {
        // A preamble or header without RX done marks the channel busy, for 3 s at most.
        Rig r;
        CHECK(r.radio.configure(long_fast_us()));
        CHECK(!r.radio.channel_busy());
        r.chip.irq = 0x0004;
        r.chip.pins_idle();
        CHECK(r.radio.channel_busy() && r.chip.irq == 0);
        CHECK(r.radio.channel_busy());
        clock_us += 3100000;
        CHECK(!r.radio.channel_busy());
    }
    {
        // Another chip (or none): absent, not a fault, rail dropped, reset held.
        Rig r;
        r.chip.reg[0x0320] = 'L';
        CHECK(!r.radio.configure(long_fast_us()));
        CHECK(r.radio.absent() && !r.radio.faulted() && !r.board.powered);
        CHECK(sdk_gpio_stub::levels[pins.reset] == 0);
    }
    {
        // No working TCXO: a fault, reported once; it clears when configured again.
        Rig r;
        r.chip.errors = 0x0020;
        CHECK(!r.radio.configure(long_fast_us()) && r.radio.faulted() && !r.radio.absent());
        CHECK(sdk_gpio_stub::levels[pins.reset] == 0 && !r.board.powered);
        mesh::LoRaRadio::Frame f{};
        CHECK(r.radio.poll(f) == mesh::LoRaRadio::Event::fault);
        CHECK(r.radio.poll(f) == mesh::LoRaRadio::Event::none);
        r.chip.errors = 0;
        CHECK(r.radio.configure(long_fast_us()) && !r.radio.faulted());
    }
    {
        // BUSY stuck high: every wait is bounded. At identification no chip has
        // answered (absent, so the Pager can try its other radio); after a good
        // configuration it is a fault.
        Rig r;
        r.chip.busy_stuck = true;
        r.chip.pins_idle();
        auto before = clock_us;
        CHECK(!r.radio.configure(long_fast_us()) && r.radio.absent() && !r.radio.faulted());
        CHECK(clock_us - before < 2000000);
        r.chip.busy_stuck = false;
        r.chip.pins_idle();
        CHECK(r.radio.configure(long_fast_us()));
        r.chip.busy_stuck = true;
        r.chip.pins_idle();
        before = clock_us;
        const std::uint8_t one[] = {1};
        CHECK(!r.radio.transmit(one, 1) && r.radio.faulted() && !r.board.powered);
        CHECK(clock_us - before < 100000);
    }
    {
        // An SPI failure at any step of power-up or configuration stops the radio:
        // during identification it counts as no chip, afterwards as a fault.
        int total = 0;
        {
            Rig clean;
            CHECK(clean.radio.configure(long_fast_us()));
            total = clean.chip.calls;
        }
        CHECK(total > 30);
        for (int at = 0; at < total; ++at) {
            Rig r;
            r.chip.fail_at = at;
            CHECK(!r.radio.configure(long_fast_us()));
            CHECK((r.radio.faulted() || r.radio.absent()) && !r.board.powered);
            CHECK(sdk_gpio_stub::levels[pins.reset] == 0);
        }
    }
    {
        // Sleep: standby, reset held, rail off; nothing is sent until configured again.
        Rig r;
        CHECK(r.radio.configure(long_fast_us()));
        r.radio.sleep();
        CHECK(sdk_gpio_stub::levels[pins.reset] == 0 && !r.board.powered);
        const std::uint8_t one[] = {1};
        CHECK(!r.radio.transmit(one, 1));
        mesh::LoRaRadio::Frame f{};
        const auto n = r.chip.log.size();
        CHECK(r.radio.poll(f) == mesh::LoRaRadio::Event::none && r.chip.log.size() == n);
        CHECK(r.radio.configure(long_fast_us()));
    }
    {
        // The board's bus down: no SPI at all, a fault.
        Rig r;
        r.board.ready = false;
        CHECK(!r.radio.configure(long_fast_us()));
        CHECK(r.chip.log.empty());
    }
    failures_on_the_air<Rig>(0x0040);
    sdk_spi_stub::polling_hook = nullptr;
    return meshable_test::summary("idf_sx1262");
}
