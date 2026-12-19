// Portable tests for the Pager power layer: charge policy, charger status
// decoding, BQ27220 capacity provisioning and the displayed battery level.
#include "check.hpp"
#include "fake_bq27220.hpp"
#include "power/battery_level.hpp"
#include "power/bq25896.hpp"
#include "power/charge_policy.hpp"
#include "power/gauge_capacity.hpp"

#include <array>
#include <vector>

using namespace meshable;

namespace {

// BQ25896 register model with power-on defaults (TI SLUSC76C 9.5).
class FakeCharger final : public pager_power::RegisterIo {
public:
    std::array<std::uint8_t, 0x15> regs{};
    std::vector<std::uint8_t> write_order;
    unsigned reads{}, writes{}, fail_at{}, ignore_write_at{};
    bool detached{};

    FakeCharger() noexcept { power_on_reset(); }
    void power_on_reset() noexcept {
        regs = {};
        regs[0x03] = 0x1a;  // CHG_CONFIG=1, SYS_MIN=3.5 V
        regs[0x04] = 0x20;  // ICHG 2048 mA
        regs[0x06] = 0x5e;  // VREG 4208 mV, BATLOWV
        regs[0x07] = 0x9d;  // EN_TERM, WATCHDOG 40 s, EN_TIMER, 12 h, JEITA
        regs[0x14] = 0x02;  // PN 000, DEV_REV 10
    }
    bool observation_current() noexcept override { return !detached; }
    bool read(std::uint8_t reg, std::uint8_t& value) noexcept override {
        if (++reads + writes == fail_at || reg >= regs.size()) return false;
        value = regs[reg];
        return true;
    }
    bool write(std::uint8_t reg, std::uint8_t value) noexcept override {
        ++writes;
        if (reads + writes == fail_at || !pager_power::permitted_policy_write(reg, value))
            return false;
        write_order.push_back(reg);
        if (writes != ignore_write_at) regs[reg] = value;
        return true;
    }
};

class GaugePort final : public pager_gauge::GaugeBus {
public:
    FakeBq27220 chip;
    unsigned delayed_ms{}, ops{}, fail_at{};
    bool read_word(std::uint8_t command, std::uint16_t& out) noexcept override {
        if (++ops == fail_at) return false;
        out = chip.read(command);
        return true;
    }
    bool write(std::uint8_t reg, const std::uint8_t* data, std::size_t count) noexcept override {
        if (++ops == fail_at) return false;
        std::array<std::uint8_t, 3> frame{reg, count > 0 ? data[0] : std::uint8_t{},
                                          count > 1 ? data[1] : std::uint8_t{}};
        return chip.write(frame.data(), count + 1);
    }
    void delay_ms(unsigned ms) noexcept override { delayed_ms += ms; }
};

void charge_policy_from_power_on() {
    FakeCharger c;
    pager_power::ChargePolicy policy;
    REQUIRE(policy.apply(c) == pager_power::PolicyResult::applied);
    CHECK(policy.applied());
    CHECK(c.regs[0x07] == 0x8d);  // watchdog off, termination and safety timer kept
    CHECK(c.regs[0x04] == 0x0a);  // 640 mA
    CHECK(c.regs[0x06] == 0x5e);  // 4208 mV, low bits preserved
    CHECK(c.regs[0x03] == 0x1a);  // charging enabled, SYS_MIN preserved
    // Watchdog off first; charging is (re)enabled only after the limits.
    REQUIRE(c.write_order.size() == 4);
    CHECK(c.write_order.front() == pager_power::timer_register);
    CHECK(c.write_order.back() == pager_power::control_register);
    CHECK(policy.verify(c) == pager_power::PolicyResult::applied);
}

void charge_policy_over_foreign_settings() {
    FakeCharger c;
    c.regs[0x03] = 0x3a;  // OTG boost on, as another firmware might leave it
    c.regs[0x04] = 0x10;  // 1024 mA (Meshtastic)
    c.regs[0x06] = 0x72;  // 4288 mV (vendor)
    c.regs[0x07] = 0x9d;
    pager_power::ChargePolicy policy;
    REQUIRE(policy.apply(c) == pager_power::PolicyResult::applied);
    CHECK(c.regs[0x03] == 0x1a);
    CHECK(c.regs[0x04] == 0x0a);
    CHECK(c.regs[0x06] == 0x5e);
}

void charge_policy_detects_reset_and_reapplies() {
    FakeCharger c;
    pager_power::ChargePolicy policy;
    REQUIRE(policy.apply(c) == pager_power::PolicyResult::applied);
    c.power_on_reset();
    CHECK(pager_power::is_mismatch(policy.verify(c)));
    CHECK(policy.apply(c) == pager_power::PolicyResult::applied);
    CHECK(c.regs[0x04] == 0x0a);
    c.regs[0x06] = 0x72;
    CHECK(policy.verify(c) == pager_power::PolicyResult::voltage_mismatch);
}

void charge_policy_failures_never_claim_success() {
    for (unsigned n = 1; n <= 20; ++n) {
        FakeCharger c;
        c.fail_at = n;
        pager_power::ChargePolicy policy;
        const auto r = policy.apply(c);
        if (r != pager_power::PolicyResult::applied) CHECK(!policy.applied());
    }
    for (unsigned n = 1; n <= 4; ++n) {
        FakeCharger c;
        c.ignore_write_at = n;
        c.regs[0x04] = 0x20;
        pager_power::ChargePolicy policy;
        const auto r = policy.apply(c);
        // An ignored write is only harmless if the chip already had that value.
        if (r == pager_power::PolicyResult::applied)
            CHECK(c.regs[0x04] == 0x0a && c.regs[0x07] == 0x8d);
    }
    FakeCharger wrong;
    wrong.regs[0x14] = 0xff;
    pager_power::ChargePolicy policy;
    CHECK(policy.apply(wrong) == pager_power::PolicyResult::wrong_chip);
    CHECK(wrong.writes == 0);
    FakeCharger gone;
    gone.detached = true;
    CHECK(policy.apply(gone) == pager_power::PolicyResult::transport_fault);
    CHECK(gone.writes == 0);
}

void permitted_writes_are_narrow() {
    using pager_power::permitted_policy_write;
    CHECK(permitted_policy_write(0x03, 0x1a));
    CHECK(!permitted_policy_write(0x03, 0x3a));  // OTG
    CHECK(!permitted_policy_write(0x03, 0x9a));  // battery load
    CHECK(!permitted_policy_write(0x03, 0x5a));  // watchdog reset
    CHECK(!permitted_policy_write(0x04, 0x20));  // 2048 mA
    CHECK(!permitted_policy_write(0x06, 0x72));  // 4288 mV
    CHECK(!permitted_policy_write(0x07, 0x9d));  // watchdog on
    CHECK(!permitted_policy_write(0x07, 0x05));  // termination/timer off
    CHECK(!permitted_policy_write(0x00, 0x00));
    CHECK(!permitted_policy_write(0x09, 0x00));  // ship mode register
}

void charger_status_decoding() {
    using namespace pager_power;
    const auto charging = decode_status(0x54, 0x00);  // adapter, fast charge, power good
    CHECK(charging.external_power() && charging.charging() && !charging.faulted());
    CHECK(charging.input == Input::adapter && charging.power_good);
    const auto full = decode_status(0x3c, 0x00);  // USB host, done, power good
    CHECK(full.external_power() && full.charge_complete() && !full.charging());
    const auto battery = decode_status(0x00, 0x00);
    CHECK(!battery.external_power() && !battery.charging());
    CHECK(!decode_status(0xe0, 0x00).external_power());  // OTG output is not input
    const auto hot = decode_status(0x44, 0x26);          // thermal shutdown, TS hot
    CHECK(hot.faulted() && hot.charge_fault == ChargeFault::thermal_shutdown &&
          hot.thermistor == Thermistor::hot);
    CHECK(!decode_status(0x54, 0x02).faulted());  // TS warm only reduces current
    CHECK(decode_status(0x54, 0x30).charge_fault == ChargeFault::safety_timer);
    CHECK(decode_status(0x54, 0x08).battery_overvoltage);
    CHECK(decode_status(0x54, 0x80).watchdog_fault && !decode_status(0x54, 0x80).faulted());

    FakeCharger c;
    c.regs[0x0b] = 0x54;
    Telemetry t;
    unsigned steps = 0;
    while (!t.step(c))
        ++steps;
    CHECK(steps == Telemetry::steps - 1);
    REQUIRE(t.result() && t.result()->status);
    CHECK(t.result()->status->charging());
    CHECK(c.writes == 0);
    FakeCharger wrong;
    wrong.regs[0x14] = 0;
    Telemetry w;
    while (!w.step(wrong)) {
    }
    CHECK(w.result()->error == TelemetryError::unexpected_identity && !w.result()->status);
}

void gauge_provisioning_from_sealed_default() {
    GaugePort g;
    REQUIRE(pager_gauge::CapacityProvisioner(g).run() == pager_gauge::CapacityResult::configured);
    CHECK(g.chip.design == 1500 && g.chip.full_charge == 1500 && g.chip.commits == 2);
    CHECK(g.chip.security == 3 && g.chip.seals == 1);  // resealed
    CHECK(!g.chip.cfg_update);
    CHECK(g.delayed_ms < 6000);
    // Second boot: already provisioned, nothing written.
    const auto writes = g.chip.writes;
    CHECK(pager_gauge::CapacityProvisioner(g).run() ==
          pager_gauge::CapacityResult::already_configured);
    CHECK(g.chip.writes == writes);
}

void gauge_provisioning_variants() {
    using R = pager_gauge::CapacityResult;
    {
        GaugePort g;
        g.chip.security = 2;  // unsealed: not resealed afterwards
        CHECK(pager_gauge::CapacityProvisioner(g).run() == R::configured);
        CHECK(g.chip.seals == 0 && g.chip.design == 1500);
    }
    {
        GaugePort g;
        g.chip.enter_delay = 5;
        g.chip.exit_delay = 7;
        CHECK(pager_gauge::CapacityProvisioner(g).run() == R::configured);
        CHECK(!g.chip.cfg_update);
    }
    {
        GaugePort g;
        g.chip.refuse_full_access = true;
        CHECK(pager_gauge::CapacityProvisioner(g).run() == R::access_denied);
        CHECK(g.chip.commits == 0 && g.chip.security == 3 && !g.chip.cfg_update);
    }
    {
        GaugePort g;
        g.chip.never_enter = true;
        CHECK(pager_gauge::CapacityProvisioner(g).run() == R::enter_timeout);
        CHECK(g.chip.commits == 0 && !g.chip.cfg_update && g.chip.security == 3);
    }
    {
        GaugePort g;
        g.chip.never_exit = true;
        CHECK(pager_gauge::CapacityProvisioner(g).run() == R::exit_timeout);
    }
    {
        GaugePort g;
        g.chip.corrupt_checksum = true;
        CHECK(pager_gauge::CapacityProvisioner(g).run() == R::verify_failed);
        CHECK(!g.chip.cfg_update && g.chip.design == 3000);
    }
    {
        GaugePort g;  // an interrupted earlier session is finished first
        g.chip.security = 1;
        g.chip.cfg_update = true;
        g.chip.sync();
        CHECK(pager_gauge::CapacityProvisioner(g).run() == R::configured);
        CHECK(!g.chip.cfg_update && g.chip.design == 1500);
    }
    // A transfer failure at any point is reported and never leaves the gauge
    // in configuration mode unless the failure is the exit itself.
    for (unsigned n = 1; n <= 40; ++n) {
        GaugePort g;
        g.fail_at = n;
        const auto r = pager_gauge::CapacityProvisioner(g).run();
        if (!pager_gauge::capacity_ok(r)) CHECK(!g.chip.cfg_update || r == R::exit_timeout);
        if (r == R::configured) CHECK(g.chip.design == 1500);
    }
}

void displayed_level() {
    pager_gauge::Snapshot s{};
    s.millivolts = 3800;
    s.percent = 91;
    s.design_mah = 3000;  // unprovisioned gauge: its SOC is not trusted
    auto l = pager_battery::level(s);
    CHECK(l.estimated() && l.percent == 60);
    s.design_mah = 1500;
    l = pager_battery::level(s);
    CHECK(!l.estimated() && l.percent == 91);
    CHECK(pager_battery::percent_from_voltage(4000) == 82);
    // Data-memory checksum: complement of the byte sum 0x9f+0x92+0x05+0xdc.
    CHECK(pager_gauge::dm_checksum(0x929f, 1500) == 0xed);
}

}  // namespace

int main() {
    charge_policy_from_power_on();
    charge_policy_over_foreign_settings();
    charge_policy_detects_reset_and_reapplies();
    charge_policy_failures_never_claim_success();
    permitted_writes_are_narrow();
    charger_status_decoding();
    gauge_provisioning_from_sealed_default();
    gauge_provisioning_variants();
    displayed_level();
    return meshable_test::summary("power_policy");
}
