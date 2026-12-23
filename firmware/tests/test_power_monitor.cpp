#include "../boards/lilygo/tlora-pager-lr1121/power/power_monitor.hpp"
#include <array>
#include <cstdlib>
#include <iostream>
#include <limits>
#include "check.hpp"
using namespace meshable;
using namespace pager_monitor;
class Charger final : public pager_power::RegisterIo {
public:
    unsigned reads{}, writes{};
    bool fail{};
    std::uint8_t status{}, fault{}, identity{2};
    bool read(std::uint8_t reg, std::uint8_t& value) noexcept override {
        ++reads;
        if (fail) return false;
        value = reg == pager_power::identity_register ? identity
                : reg == pager_power::status_register ? status
                : reg == pager_power::fault_register  ? fault
                                                      : 0;
        return true;
    }
    bool write(std::uint8_t, std::uint8_t) noexcept override {
        ++writes;
        return false;
    }
};
class Gauge final : public pager_gauge::WordReader {
public:
    std::array<std::uint16_t, 256> regs{};
    unsigned reads{};
    bool fail{};
    Gauge() {
        using namespace pager_gauge;
        regs[battery_status] = 8;
        regs[operation_status] = 0x20;
        regs[voltage] = 3900;
        regs[current] = 0xff9c;
        regs[temperature] = 2981;
        regs[remaining] = 750;
        regs[full] = 1500;
        regs[soc] = 50;
        regs[time_empty] = 420;
        regs[time_full] = 0xffff;
        regs[design_capacity] = 1500;
    }
    bool read(std::uint8_t cmd, std::uint8_t& lo, std::uint8_t& hi) noexcept override {
        ++reads;
        if (fail) return false;
        lo = static_cast<std::uint8_t>(regs[cmd]);
        hi = static_cast<std::uint8_t>(regs[cmd] >> 8U);
        return true;
    }
};
// Drive a bounded capture at one synthetic instant; check per-step read limit.
static Poll capture(Monitor& m, Charger& c, Gauge& g, Millis now) {
    for (unsigned i = 0; i < 16; ++i) {
        auto before = c.reads + g.reads;
        auto r = m.poll(now);
        if (c.reads + g.reads - before > 1) std::abort();
        if (r != Poll::sampling) return r;
    }
    return Poll::sampling;
}
int main() {
    Charger c;
    Gauge g;
    Monitor m(c, g);
    CHECK(m.view(0).gauge_state == State::unpolled && !m.view(0).battery);
    CHECK(capture(m, c, g, 0) == Poll::sampled && c.reads == 3 && g.reads == 13);
    auto v = m.view(0);
    CHECK(v.gauge_state == State::fresh && v.charger_state == State::fresh && v.battery &&
          v.battery->percent == 50);
    CHECK(v.flow() == Flow::out_of_battery && !v.gauge_error && c.writes == 0);
    for (Millis i = 1; i < poll_interval_ms; ++i)
        CHECK(m.poll(i) == Poll::not_due);
    CHECK(c.reads == 3 && g.reads == 13);
    CHECK(m.view(freshness_ms - 1).battery);
    v = m.view(freshness_ms);
    CHECK(v.gauge_state == State::stale && v.charger_state == State::stale && !v.battery &&
          !v.flow() && !v.charger);
    g.fail = true;
    CHECK(capture(m, c, g, 6000) == Poll::sampled);
    v = m.view(6000);
    CHECK(v.gauge_state == State::failed && v.gauge_error == pager_gauge::Error::io && !v.battery &&
          v.charger_state == State::fresh);
    g.fail = false;
    c.fail = true;
    g.regs[pager_gauge::current] = 640;
    CHECK(capture(m, c, g, 7000) == Poll::sampled);
    v = m.view(7000);
    CHECK(v.charger_state == State::failed && v.charger_error == pager_power::TelemetryError::io &&
          !v.charger && v.flow() == Flow::into_battery);
    c.fail = false;
    c.status = 0x54;
    g.regs[pager_gauge::current] = 0;
    CHECK(capture(m, c, g, 8000) == Poll::sampled);
    v = m.view(8000);
    CHECK(v.charger && v.charger->charging() && v.charger->external_power() &&
          v.flow() == Flow::zero && v.battery);
    CHECK(v.level() && !v.level()->estimated() && v.level()->percent == 50);
    g.regs[pager_gauge::soc] = 101;
    CHECK(capture(m, c, g, 9000) == Poll::sampled);
    CHECK(m.view(9000).gauge_error == pager_gauge::Error::invalid_value && !m.view(9000).battery);
    CHECK(m.view(8999).gauge_state == State::clock_error);
    auto reads = c.reads;
    CHECK(m.poll(8999) == Poll::clock_error && m.poll(10000) == Poll::clock_error &&
          c.reads == reads);
    CHECK(m.view(10000).gauge_state == State::clock_error && !m.view(10000).charger &&
          c.writes == 0);
    Charger c2;
    Gauge g2;
    Monitor large(c2, g2);
    auto end = std::numeric_limits<Millis>::max();
    CHECK(capture(large, c2, g2, end - 1000) == Poll::sampled &&
          capture(large, c2, g2, end) == Poll::sampled);
    CHECK(large.poll(0) == Poll::clock_error && !large.view(0).battery && c2.writes == 0);
    Charger c3;
    Gauge g3;
    Monitor rollback(c3, g3);
    CHECK(capture(rollback, c3, g3, 10) == Poll::sampled &&
          rollback.view(5010).gauge_state == State::stale);
    CHECK(rollback.view(1000).gauge_state == State::clock_error &&
          rollback.poll(6000) == Poll::clock_error);
    Charger c4;
    Gauge g4;
    Monitor skipped(c4, g4);
    CHECK(capture(skipped, c4, g4, 10) == Poll::sampled && skipped.poll(20) == Poll::not_due);
    CHECK(skipped.poll(19) == Poll::clock_error && !skipped.view(1000).battery && c4.reads == 3);
    // Complete pair publication only, exact observed time limit, retry as a
    // new capture (never continue stale partial commands), no writes.
    {
        Charger ch;
        Gauge ga;
        ch.status = 0x54;
        Monitor pending(ch, ga);
        for (unsigned i = 0; i < 15; ++i) {
            CHECK(pending.poll(i) == Poll::sampling && ch.reads + ga.reads == i + 1);
            auto sample = pending.view(i);
            CHECK(sample.gauge_state == State::sampling && !sample.battery && !sample.charger &&
                  !sample.charger_display());
        }
        CHECK(pending.poll(15) == Poll::sampled && pending.view(15).battery);
        CHECK(pending.poll(1000) == Poll::sampling && !pending.view(1000).battery);
        // No once-per-second flicker: the previous level and charge state stay visible.
        CHECK(pending.view(1000).refreshing_level &&
              pending.view(1000).refreshing_level->percent == 50);
        CHECK(pending.view(1000).charger_display() &&
              pending.view(1000).charger_display()->charging() && !pending.view(1000).charger);
        CHECK(!pending.view(1000).flow());
        CHECK(pending.poll(1999) == Poll::sampling);
        auto reads = ch.reads + ga.reads;
        CHECK(!pending.view(2000).refreshing_level && !pending.view(2000).charger_display());
        CHECK(pending.view(2000).gauge_state == State::stale && !pending.view(2000).battery);
        CHECK(pending.poll(2000) == Poll::timed_out && ch.reads + ga.reads == reads);
        auto failed = pending.view(2000);
        CHECK(failed.gauge_error == pager_gauge::Error::sample_timeout &&
              failed.charger_error == pager_power::TelemetryError::sample_timeout);
        CHECK(capture(pending, ch, ga, 2001) == Poll::sampled && pending.view(2001).battery &&
              ch.writes == 0);
    }
    {
        Charger ch;
        Gauge ga;
        Monitor partial(ch, ga);
        CHECK(partial.poll(10) == Poll::sampling);
        partial.invalidate_clock();
        CHECK(partial.poll(11) == Poll::clock_error && ch.reads == 1 && ga.reads == 0 &&
              !partial.view(11).battery);
    }
    // Inject an overrun, missing time and rollback after each read position.
    for (unsigned position = 0; position < 16; ++position) {
        for (unsigned mode = 0; mode < 3; ++mode) {
            Charger ch;
            Gauge ga;
            Monitor checked(ch, ga);
            for (unsigned i = 0; i < position; ++i)
                CHECK(checked.poll(10 + i) == Poll::sampling);
            const Millis before = 10 + position;
            unsigned samples = 0;
            const auto result = checked.poll_checked(before, [&]() -> std::optional<Millis> {
                ++samples;
                if (mode == 1) return {};
                if (mode == 2) return before - 1;
                return 1010;
            });
            CHECK(samples == 1 && ch.reads + ga.reads == position + 1);
            CHECK(result == (mode == 0 ? Poll::timed_out : Poll::clock_error));
            CHECK(!checked.view(1010).battery);
            if (mode == 0)
                CHECK(checked.view(1010).gauge_error == pager_gauge::Error::sample_timeout);
            else
                CHECK(checked.poll(1011) == Poll::clock_error &&
                      ch.reads + ga.reads == position + 1);
            CHECK(ch.writes == 0);
        }
    }
    {
        Charger ch;
        Gauge ga;
        Monitor checked(ch, ga);
        for (unsigned i = 0; i < 15; ++i)
            CHECK(checked.poll(10 + i) == Poll::sampling);
        CHECK(checked.poll_checked(25, []() -> std::optional<Millis> { return 1009; }) ==
              Poll::sampled);
        CHECK(checked.view(1009).battery);
    }
    // An unprovisioned (3000 mAh default) gauge is shown as a voltage estimate.
    {
        Charger ch;
        Gauge ga;
        ga.regs[pager_gauge::design_capacity] = 3000;
        ga.regs[pager_gauge::soc] = 95;
        Monitor m2(ch, ga);
        CHECK(capture(m2, ch, ga, 0) == Poll::sampled);
        auto lv = m2.view(0).level();
        CHECK(lv && lv->estimated() && lv->percent == pager_battery::percent_from_voltage(3900));
    }
    return meshable_test::summary("power_monitor");
}
