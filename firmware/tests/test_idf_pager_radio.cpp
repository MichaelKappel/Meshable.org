// The Pager's radio selector (v0.1.241) against simulated chips: one firmware
// drives the LR1121 and SX1262 editions. Checks which driver it settles on
// for each chip on the bus, that an LR1121 fault never falls through to the
// SX1262 driver, that "no radio" reports LORA ERROR once, and that the choice
// stays for the boot.
#include "check.hpp"
#include "sim_radio_chips.hpp"
#include "../native-idf/main/idf_pager_radio.hpp"
#include <string>

using namespace meshable;
using namespace meshable_sim;
using native_radio::IdfPagerRadio;
using Kind = IdfPagerRadio::Kind;
using Event = mesh::LoRaRadio::Event;

namespace {
std::int64_t clock_us = 1000000;
std::string last_log;
}  // namespace
void stub_log(const char*, const char*, const char* msg) {
    last_log = msg;
}
extern "C" std::int64_t esp_timer_get_time() {
    return clock_us += 50;
}

int main() {
    const auto p = long_fast_us();
    mesh::LoRaRadio::Frame f{};
    {
        // LR1121 edition: the LR1121 driver, wide (2.4 GHz) supported, 22 dBm.
        SimLr1121 lr;
        SimBoard board;
        attach(nullptr, &lr);
        IdfPagerRadio radio{board};
        CHECK(radio.kind() == Kind::unknown);
        CHECK(radio.configure(p) && radio.kind() == Kind::lr1121 && last_log == "LR1121");
        auto wide = p;
        wide.wide = true;
        wide.frequency_hz = 2403000000u;
        wide.bandwidth_hz = 812500;
        CHECK(radio.can(p) && radio.can(wide) && radio.max_power_dbm(false) == 22 &&
              radio.max_power_dbm(true) == 13);
        CHECK(lr.mode == SimLr1121::Mode::rx);
        const std::uint8_t one[] = {1};
        CHECK(radio.transmit(one, 1) && lr.mode == SimLr1121::Mode::tx);
        lr.finish_tx();
        CHECK(radio.poll(f) == Event::tx_done);
        // The choice stays: later configures go straight to the LR1121 driver.
        const auto before = lr.log.size();
        CHECK(radio.configure(p) && lr.log[before].size() >= 2);
        radio.sleep();
        CHECK(!board.powered);
    }
    {
        // SX1262 edition: the LR1121 identity read fails, the SX1262 driver runs
        // with the Pager's pins and 3.0 V TCXO, and wide is refused.
        SimSx1262 sx{native_radio::pager_sx1262};
        SimBoard board;
        attach(&sx, nullptr);
        IdfPagerRadio radio{board};
        CHECK(radio.configure(p) && radio.kind() == Kind::sx1262 && last_log == "SX1262");
        auto wide = p;
        wide.wide = true;
        wide.frequency_hz = 2403000000u;
        wide.bandwidth_hz = 812500;
        CHECK(radio.can(p) && !radio.can(wide) && radio.max_power_dbm(false) == 22);
        CHECK(sx.sent({0x97, 0x06, 0x00, 0x01, 0x40}) && sx.mode == SimSx1262::Mode::rx);
        CHECK(radio.poll(f) ==
              Event::none);  // the LR1121 driver's wrong-chip result is not a fault
        sx.deliver({5, 6, 7}, 180, 12);
        CHECK(radio.poll(f) == Event::received && f.size == 3 && f.data[2] == 7);
        const std::uint8_t one[] = {1};
        CHECK(radio.transmit(one, 1) && sx.mode == SimSx1262::Mode::tx);
        radio.sleep();
        CHECK(!board.powered);
    }
    {
        // An LR1121 that fails (no TCXO): its fault stands, the SX1262 driver
        // is never tried, and the next configure probes again.
        SimLr1121 lr;
        lr.errors = 0x0020;
        SimBoard board;
        attach(nullptr, &lr);
        IdfPagerRadio radio{board};
        CHECK(!radio.configure(p) && radio.kind() == Kind::unknown);
        CHECK(radio.poll(f) == Event::fault && radio.poll(f) == Event::none);
        for (const auto& t : lr.log)
            CHECK(t.empty() || t[0] != 0x1D);  // no SX126x register reads
        lr.errors = 0;
        CHECK(radio.configure(p) && radio.kind() == Kind::lr1121);
    }
    {
        // An SX126x that answers, then fails: identified, its fault stands.
        SimSx1262 sx{native_radio::pager_sx1262};
        SimBoard board;
        attach(&sx, nullptr);
        int total = 0;
        {
            IdfPagerRadio clean{board};
            CHECK(clean.configure(p));
            total = sx.calls;
        }
        SimSx1262 failing{native_radio::pager_sx1262};
        failing.fail_at = total - 2;  // late in the SX1262 configuration
        attach(&failing, nullptr);
        IdfPagerRadio radio{board};
        CHECK(!radio.configure(p) && radio.kind() == Kind::sx1262);
        CHECK(radio.poll(f) == Event::fault);
    }
    {
        // No radio answers: LoRa stays off, LORA ERROR once, a later
        // configure probes both again.
        SimBoard board;
        attach(nullptr, nullptr);
        IdfPagerRadio radio{board};
        CHECK(!radio.configure(p) && radio.kind() == Kind::unknown);
        CHECK(last_log.find("neither LR1121 nor SX1262") == 0);
        CHECK(radio.poll(f) == Event::fault && radio.poll(f) == Event::none);
        CHECK(!board.powered);
        radio.sleep();  // sleeping an unidentified radio touches both drivers safely
        SimLr1121 lr;
        attach(nullptr, &lr);
        CHECK(radio.configure(p) && radio.kind() == Kind::lr1121);
    }
    sdk_spi_stub::polling_hook = nullptr;
    return meshable_test::summary("idf_pager_radio");
}
