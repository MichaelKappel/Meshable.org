// Native stock Pager commissioning: charge policy at boot, periodic
// verification, re-apply after a charger reset, non-fatal transport
// failures, and one-time BQ27220 capacity provisioning.
#include "../native-idf/main/idf_stock_pager.hpp"
#include "check.hpp"

using namespace meshable;
using namespace native_pager;

static std::int64_t time_us = 0;
extern "C" std::int64_t esp_timer_get_time() {
    return time_us += 10;
}

namespace {

// BQ25896 at power-on: charging on at 2048 mA, 4208 mV, 40 s watchdog.
FakeI2cDevice charger() {
    FakeI2cDevice r;
    r.power_registers = r.stock_charger = true;
    r.power_words[0x14] = 2;
    r.power_words[3] = 0x1a;
    r.power_words[4] = 32;
    r.power_words[6] = 0x5e;
    r.power_words[7] = 0x9d;
    return r;
}
FakeI2cDevice gauge() {
    FakeI2cDevice r;
    r.power_registers = r.gauge_model = true;
    return r;
}
void power_on_reset(FakeI2cDevice& d) {
    d.power_words[3] = 0x1a;
    d.power_words[4] = 32;
    d.power_words[6] = 0x5e;
    d.power_words[7] = 0x9d;
}
using State = StockPagerCommissioning::State;
using Health = StockPagerCommissioning::Health;
using P = pager_power::PolicyResult;

void boot_applies_charging_policy() {
    auto d = charger();
    StockPagerCommissioning a;
    REQUIRE(a.prepare_charger(&d, 1));
    CHECK(a.state() == State::observed && a.result() == P::applied && a.health() == Health::ok);
    CHECK(!a.charge_inhibited(1) && a.software_power_ready(1));
    CHECK(d.writes == 4);
    CHECK(d.power_words[3] == 0x1a);  // charging enabled
    CHECK(d.power_words[4] == 10);    // 640 mA
    CHECK(d.power_words[6] == 0x5e);  // 4208 mV
    CHECK(d.power_words[7] == 0x8d);  // watchdog off, termination + safety timer on
    CHECK(a.power_policy_note(1) == nullptr);
    // Checks are rate limited to 250 ms and are read-only when healthy.
    const auto calls = d.calls;
    CHECK(a.service_software_power(1) && d.calls == calls);
    time_us += 250000;
    CHECK(a.service_software_power(1) && d.calls == calls + 5 && d.writes == 4);
}

void charger_reset_is_reapplied_not_fatal() {
    auto d = charger();
    StockPagerCommissioning a;
    REQUIRE(a.prepare_charger(&d, 1));
    power_on_reset(d);
    d.power_words[6] = 0x72;  // and a foreign 4288 mV setting
    time_us += 250000;
    CHECK(a.service_software_power(1) && a.state() == State::observed);
    CHECK(a.reapplications() == 1 && a.health() == Health::reapplied);
    CHECK(d.power_words[4] == 10 && d.power_words[6] == 0x5e && d.power_words[7] == 0x8d);
    CHECK(d.writes == 8);
}

// v0.1.267: the order to take the battery away. Nothing but the user's command
// writes it, and never while the cable feeds the board.
void off_by_command_only() {
    auto d = charger();
    d.power_words[9] = 0xdf;  // everything beside the order itself
    StockPagerCommissioning a;
    REQUIRE(a.prepare_charger(&d, 1));
    d.power_words[0x0b] = 0x24;  // a computer's port
    const auto writes = d.writes;
    CHECK(a.cut_power() == pager_power::Cut::cable && d.writes == writes);
    d.power_words[0x0b] = 0;
    time_us += 250000;
    CHECK(a.service_software_power(1) && d.writes == writes);
    CHECK(a.cut_power() == pager_power::Cut::ordered && d.writes == writes + 1);
    CHECK(d.power_words[9] == 0x74);
    CHECK(a.reapplications() == 0 && a.software_power_ready(1));
    for (unsigned n = 1; n <= 4; ++n) {
        d.power_words[9] = 0;
        d.fail_at = d.calls + n;
        CHECK(a.cut_power() == pager_power::Cut::no_answer && d.power_words[9] == 0);
    }
    d.fail_at = 0;
    d.power_words[0x14] = 0;  // another chip
    CHECK(a.cut_power() == pager_power::Cut::no_answer && d.power_words[9] == 0);
    for (unsigned reg = 0; reg < 0x15; ++reg)
        for (unsigned value = 0; value < 256; ++value) {
            const auto v = static_cast<std::uint8_t>(value);
            CHECK(pager_power::permitted_ship_write(static_cast<std::uint8_t>(reg), v) ==
                  (reg == 9 && (v & 0x20) && !(v & 0x8b)));
            CHECK(!(reg == 9 && pager_power::permitted_policy_write(9, v)));
        }
    // At a start that only looks after the cable: nothing but the charger.
    sdk_i2c_alloc_stub::reset();
    auto& chip = sdk_i2c_alloc_stub::bus.devices[0];
    chip = charger();
    StockPagerCommissioning early;
    CHECK(early.cut_again() == pager_power::Cut::ordered && (chip.power_words[9] & 0x20));
    CHECK(chip.writes == 1 && sdk_i2c_alloc_stub::additions == 1);
    CHECK(early.cut_again() == pager_power::Cut::no_answer);  // once
}

void transport_failures_warn_after_repeats() {
    auto d = charger();
    StockPagerCommissioning a;
    REQUIRE(a.prepare_charger(&d, 1));
    for (unsigned i = 0; i < StockPagerCommissioning::degraded_after; ++i) {
        d.fail_at = d.calls + 1;
        time_us += 250000;
        CHECK(a.service_software_power(1));  // never fatal
        CHECK(a.software_power_ready(1));
    }
    CHECK(a.health() == Health::degraded);
    CHECK(a.power_policy_note(1) != nullptr);
    d.fail_at = 0;
    time_us += 250000;
    CHECK(a.service_software_power(1) && a.health() == Health::reapplied);
    CHECK(a.power_policy_note(1) == nullptr);
}

void boot_failures_are_board_faults() {
    for (unsigned n = 1; n <= 14; ++n) {
        auto d = charger();
        d.fail_at = n;
        StockPagerCommissioning a;
        CHECK(!a.prepare_charger(&d, 1));
        CHECK(a.state() == State::fault && !a.bus_permitted(1));
    }
    auto wrong = charger();
    wrong.power_words[0x14] = 0;
    StockPagerCommissioning a;
    CHECK(!a.prepare_charger(&wrong, 1) && wrong.writes == 0 && a.result() == P::wrong_chip);
}

void clock_regression_is_fatal() {
    auto d = charger();
    StockPagerCommissioning a;
    REQUIRE(a.prepare_charger(&d, 1));
    time_us -= 1000000;
    CHECK(!a.service_software_power(1) && a.state() == State::fault);
    time_us += 2000000;
}

void gauge_is_provisioned_once() {
    auto c = charger();
    auto g = gauge();
    StockPagerCommissioning a;
    REQUIRE(a.prepare_charger(&c, 1));
    CHECK(a.prepare_gauge(&g, 1));
    CHECK(a.gauge_result() == pager_gauge::CapacityResult::configured);
    CHECK(g.gauge.design == 1500 && g.gauge.full_charge == 1500 && g.gauge.security == 3);
    // Already provisioned gauge: no writes at all.
    auto g2 = gauge();
    g2.gauge.design = 1500;
    g2.gauge.sync();
    StockPagerCommissioning b;
    auto c2 = charger();
    REQUIRE(b.prepare_charger(&c2, 1));
    CHECK(b.prepare_gauge(&g2, 1) && g2.writes == 0);
    CHECK(b.gauge_result() == pager_gauge::CapacityResult::already_configured);
    // A refusing gauge is reported but never blocks the board.
    auto g3 = gauge();
    g3.gauge.refuse_full_access = true;
    StockPagerCommissioning d;
    auto c3 = charger();
    REQUIRE(d.prepare_charger(&c3, 1));
    CHECK(d.prepare_gauge(&g3, 1));
    CHECK(d.gauge_result() == pager_gauge::CapacityResult::access_denied &&
          g3.gauge.design == 3000);
    // Not before the charger policy, and never with a wrong epoch.
    StockPagerCommissioning e;
    auto g4 = gauge();
    CHECK(!e.prepare_gauge(&g4, 1) && g4.writes == 0);
}

}  // namespace

int main() {
    off_by_command_only();
    boot_applies_charging_policy();
    charger_reset_is_reapplied_not_fatal();
    transport_failures_warn_after_repeats();
    boot_failures_are_board_faults();
    clock_regression_is_fatal();
    gauge_is_provisioned_once();
    return meshable_test::summary("stock_pager_power");
}
