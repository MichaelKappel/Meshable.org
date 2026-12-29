// LR1121 driver against a simulated chip (v0.1.241). The simulation follows
// the Semtech LR11xx SPI protocol: 16-bit opcodes, IRQ status returned during
// GetStatus, and reads answered in a second transaction whose first byte is
// Stat1. It drives BUSY and the IRQ pin (DIO9), so the real driver is checked
// end to end: power-up, the configuration it writes for sub-GHz and 2.4 GHz,
// transmit, receive, CRC errors, timeouts, another chip, and faults.
#include "check.hpp"
#include "sim_radio_chips.hpp"
#include <cstring>
#include <vector>

using namespace meshable;
using namespace meshable_sim;
using native_radio::IdfLr1121;
namespace pins = meshable::pager_board;

namespace {
std::int64_t clock_us = 1000000;
}
extern "C" std::int64_t esp_timer_get_time() {
    return clock_us += 50;
}

namespace {

mesh::meshtastic::LoRaParams lora_24() {
    auto p = long_fast_us();
    p.wide = true;
    p.frequency_hz = 2403000000u;
    p.bandwidth_hz = 812500;
    p.power_dbm = 20;
    return p;
}

struct Rig {
    SimLr1121 chip;
    SimBoard board;
    IdfLr1121 radio{board};
    Rig() { attach(nullptr, &chip); }
    ~Rig() { attach(nullptr, nullptr); }
};
}  // namespace

int main() {
    using Event = mesh::LoRaRadio::Event;
    {
        // Power-up and sub-GHz configuration.
        Rig r;
        CHECK(r.radio.configure(long_fast_us()));
        CHECK(!r.radio.faulted() && !r.radio.absent() && r.radio.firmware() == 0x0103);
        CHECK(r.board.powered && sdk_gpio_stub::levels[pins::radio_reset] == 1);
        CHECK(r.chip.sent({0x01, 0x17, 0x06, 0x00, 0x00, 163}));  // TCXO 3.0 V, 5 ms
        CHECK(r.chip.sent({0x01, 0x0F, 0x3F}));                   // calibrate all blocks
        CHECK(r.chip.sent({0x02, 0x0E, 0x02}));                   // LoRa packet type
        CHECK(r.chip.sent(
            {0x01, 0x12, 0x03, 0x00, 0x02, 0x01, 0x01, 0x00, 0x00, 0x00}));  // RF switch
        CHECK(r.chip.sent({0x01, 0x10, 0x01}) &&
              r.chip.sent({0x02, 0x27, 0x01}));      // DC-DC, RX boost
        CHECK(r.chip.sent({0x01, 0x11, 225, 228}));  // image calibration around 906.875 MHz
        const auto f = SimLr1121::be32(906875000u);  // LR11xx takes the frequency in Hz
        CHECK(r.chip.sent({0x02, 0x0B, f[0], f[1], f[2], f[3]}));
        CHECK(r.chip.sent({0x02, 0x0F, 11, 0x05, 0x01, 0x00}));
        CHECK(r.chip.sent({0x02, 0x10, 0x00, 16, 0x00, 0xFF, 0x01, 0x00}));
        CHECK(r.chip.sent({0x02, 0x2B, 0x2B}));                    // sync word
        CHECK(r.chip.sent({0x02, 0x15, 0x01, 0x01, 0x04, 0x07}));  // high-power PA on VBAT
        CHECK(r.chip.sent({0x02, 0x11, 22, 0x02}));                // clamped to +22 dBm
        const auto mask = SimLr1121::be32((1u << 2) | (1u << 3) | (1u << 4) | (1u << 5) |
                                          (1u << 6) | (1u << 7) | (1u << 10));
        CHECK(r.chip.sent({0x01, 0x13, mask[0], mask[1], mask[2], mask[3], 0, 0, 0, 0}));
        CHECK(r.chip.mode == SimLr1121::Mode::rx && r.chip.sent({0x02, 0x09, 0xFF, 0xFF, 0xFF}));
    }
    {
        // Every region and preset starts, but for the bandwidths this chip does
        // not have: 15.6 kHz (amateur presets) and 1625 kHz (2.4 GHz turbo).
        // Those are refused as settings, not reported as a fault.
        unsigned tried = 0, refused = 0;
        every_setting([&](unsigned, unsigned, const auto& p) {
            REQUIRE(p.has_value());
            Rig r;
            if (p->bandwidth_hz == 15600 || p->bandwidth_hz == 1625000) {
                ++refused;
                CHECK(!r.radio.can(*p) && !r.radio.configure(*p) && !r.radio.faulted());
                return;
            }
            ++tried;
            CHECK(r.radio.can(*p) && r.radio.configure(*p));
            const auto f = SimLr1121::be32(p->frequency_hz);
            CHECK(r.chip.sent({0x02, 0x0B, f[0], f[1], f[2], f[3]}));
            const auto* cal = r.chip.last(0x0111);
            if (p->wide) {
                CHECK(!cal);
            } else {
                REQUIRE(cal && cal->size() == 4);
                CHECK((*cal)[2] * 4000000u < p->frequency_hz &&
                      (*cal)[3] * 4000000u > p->frequency_hz);
            }
        });
        CHECK(tried > 100 && refused > 0);
    }
    {
        // Low power uses the low-power PA; 2.4 GHz uses the high-frequency PA and no image
        // calibration.
        Rig r;
        auto p = long_fast_us();
        p.power_dbm = 10;
        CHECK(r.radio.configure(p));
        CHECK((*r.chip.last(0x0215))[2] == 0x00 && (*r.chip.last(0x0211))[2] == 10);
        p.power_dbm = -30;
        CHECK(r.radio.configure(p) && (*r.chip.last(0x0211))[2] == static_cast<std::uint8_t>(-17));
        Rig w;
        CHECK(w.radio.configure(lora_24()));
        CHECK(w.chip.last(0x0111) == nullptr);
        CHECK((*w.chip.last(0x0215))[2] == 0x02 && (*w.chip.last(0x0211))[2] == 13);
        CHECK((*w.chip.last(0x020F))[3] == 0x0F);  // 812.5 kHz
        CHECK(w.radio.max_power_dbm(true) == 13 && w.radio.max_power_dbm(false) == 22);
    }
    {
        // Settings the chip cannot do are refused without a fault.
        Rig r;
        for (int k = 0; k < 4; ++k) {
            auto p = long_fast_us();
            if (k == 0) p.bandwidth_hz = 15600;  // ham narrow presets
            if (k == 1) p.spreading_factor = 4;
            if (k == 2) p.wide = true;                 // wide flag on a sub-GHz frequency
            if (k == 3) p.frequency_hz = 2403000000u;  // 2.4 GHz without the wide flag
            CHECK(!r.radio.configure(p) && !r.radio.faulted());
        }
        CHECK(r.radio.configure(long_fast_us()));
    }
    {
        // Transmit and TX done.
        Rig r;
        CHECK(r.radio.configure(long_fast_us()));
        const std::uint8_t hi[] = {'h', 'i'};
        CHECK(r.radio.transmit(hi, 2));
        CHECK(r.chip.buffer[0] == 'h' && r.chip.buffer[1] == 'i');
        CHECK(r.chip.sent({0x02, 0x10, 0x00, 16, 0x00, 2, 0x01, 0x00}) &&
              r.chip.sent({0x02, 0x0A, 0, 0, 0}));
        CHECK(r.chip.mode == SimLr1121::Mode::tx && r.radio.channel_busy() &&
              !r.radio.transmit(hi, 2));
        mesh::LoRaRadio::Frame fr{};
        CHECK(r.radio.poll(fr) == Event::none);
        r.chip.finish_tx();
        CHECK(r.radio.poll(fr) == Event::tx_done && r.chip.irq == 0 &&
              r.chip.mode == SimLr1121::Mode::rx);
        // TX that never completes.
        CHECK(r.radio.transmit(hi, 2));
        clock_us += 12000000;
        CHECK(r.radio.poll(fr) == Event::tx_failed && r.chip.mode == SimLr1121::Mode::rx);
    }
    {
        // Receive: payload from the reported offset, RSSI and SNR.
        Rig r;
        CHECK(r.radio.configure(long_fast_us()));
        mesh::LoRaRadio::Frame fr{};
        r.chip.deliver({7, 8, 9, 10}, 200, static_cast<std::uint8_t>(-8));
        CHECK(r.radio.poll(fr) == Event::received && fr.size == 4 && fr.data[0] == 7 &&
              fr.data[3] == 10);
        CHECK(fr.rssi_dbm == -100 && fr.snr_db == -2 && r.chip.irq == 0);
        r.chip.deliver({1, 2}, 100, 0, 1u << 7);  // CRC error
        CHECK(r.radio.poll(fr) == Event::none && r.chip.irq == 0);
        r.chip.deliver({1, 2}, 100, 0, 1u << 6);  // header error
        CHECK(r.radio.poll(fr) == Event::none && r.chip.irq == 0);
        r.chip.deliver({}, 100, 0);
        CHECK(r.radio.poll(fr) == Event::none);
        // Preamble without a packet: busy for 3 s at most.
        r.chip.irq = 1u << 4;
        r.chip.pins_idle();
        CHECK(r.radio.channel_busy() && r.chip.irq == 0);
        clock_us += 3100000;
        CHECK(!r.radio.channel_busy());
    }
    {
        // Another chip type: not ours, reported as absent (the Pager then
        // tries the SX1262 driver), configure fails.
        Rig r;
        r.chip.use_case = 0x01;
        CHECK(!r.radio.configure(long_fast_us()) && r.radio.absent());
        CHECK(!r.board.powered && sdk_gpio_stub::levels[pins::radio_reset] == 0);
    }
    {
        // No working TCXO: a fault, reported once; cleared by configuring again.
        Rig r;
        r.chip.errors = 0x0020;
        CHECK(!r.radio.configure(long_fast_us()) && r.radio.faulted());
        mesh::LoRaRadio::Frame fr{};
        CHECK(r.radio.poll(fr) == Event::fault && r.radio.poll(fr) == Event::none);
        r.chip.errors = 0x0001;  // a missing 32 kHz crystal does not stop LoRa
        CHECK(r.radio.configure(long_fast_us()) && !r.radio.faulted());
    }
    {
        // BUSY stuck: bounded waits, a fault, no hang.
        Rig r;
        r.chip.busy_stuck = true;
        r.chip.pins_idle();
        const auto before = clock_us;
        CHECK(!r.radio.configure(long_fast_us()) && r.radio.faulted());
        CHECK(clock_us - before < 2000000 && !r.board.powered);
    }
    {
        // An SPI failure at any step: a fault, reset held, rail off.
        int total = 0;
        {
            Rig clean;
            CHECK(clean.radio.configure(long_fast_us()));
            total = clean.chip.calls;
        }
        CHECK(total > 25);
        for (int at = 0; at < total; ++at) {
            Rig r;
            r.chip.fail_at = at;
            CHECK(!r.radio.configure(long_fast_us()) && r.radio.faulted() && !r.board.powered);
            CHECK(sdk_gpio_stub::levels[pins::radio_reset] == 0);
        }
    }
    {
        // Sleep, and the bus down.
        Rig r;
        CHECK(r.radio.configure(long_fast_us()));
        r.radio.sleep();
        CHECK(!r.board.powered && sdk_gpio_stub::levels[pins::radio_reset] == 0);
        const std::uint8_t one[] = {1};
        CHECK(!r.radio.transmit(one, 1));
        Rig d;
        d.board.ready = false;
        CHECK(!d.radio.configure(long_fast_us()) && d.radio.faulted() && d.chip.log.empty());
    }
    failures_on_the_air<Rig>(1u << 7);
    sdk_spi_stub::polling_hook = nullptr;
    return meshable_test::summary("idf_lr1121");
}
