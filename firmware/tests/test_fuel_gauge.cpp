#include "../boards/lilygo/tlora-pager-lr1121/power/fuel_gauge.hpp"
#include <array>
#include <cstdlib>
#include <iostream>
#include "check.hpp"
using namespace meshable::pager_gauge;
class Fake final : public WordReader {
public:
    std::array<std::uint16_t, 256> regs{};
    std::array<std::uint8_t, 13> commands{};
    unsigned calls{}, fail{}, change{};
    std::uint16_t changed{};
    Fake() {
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
    bool read(std::uint8_t cmd, std::uint8_t& low, std::uint8_t& high) noexcept override {
        if (calls < commands.size()) commands[calls] = cmd;
        if (++calls == fail) return false;
        auto value = calls == change ? changed : regs[cmd];
        low = static_cast<std::uint8_t>(value);
        high = static_cast<std::uint8_t>(value >> 8U);
        return true;
    }
};
int main() {
    Fake f;
    auto r = read_snapshot(f);
    CHECK(r.error == Error::none && r.sample && f.calls == 13);
    CHECK((f.commands == std::array<std::uint8_t, 13>{battery_status, operation_status, voltage,
                                                      current, temperature, remaining, full, soc,
                                                      time_empty, time_full, design_capacity,
                                                      battery_status, operation_status}));
    CHECK(r.sample->design_mah == 1500 && r.sample->capacity_matches(pager_capacity_mah));
    CHECK(r.sample->percent == 50 && r.sample->millivolts == 3900 && r.sample->milliamps == -100);
    CHECK(r.sample->remaining_mah == 750 && r.sample->full_mah == 1500 &&
          r.sample->gauge_deci_kelvin == 2981);
    CHECK(r.sample->minutes_to_empty == 420 && !r.sample->minutes_to_full);
    for (unsigned i = 1; i <= 13; ++i) {
        Fake x;
        x.fail = i;
        auto y = read_snapshot(x);
        CHECK(y.error == Error::io && !y.sample && x.calls == i);
    }
    for (unsigned i = 0; i < 65536; ++i) {
        CHECK(signed_word(static_cast<std::uint16_t>(i)) ==
              (i < 32768 ? static_cast<int>(i) : static_cast<int>(i) - 65536));
    }
    for (unsigned i = 0; i < 256; ++i) {
        Fake x;
        x.regs[soc] = static_cast<std::uint16_t>(i);
        auto y = read_snapshot(x);
        CHECK(y.sample.has_value() == (i <= 100));
    }
    for (auto op : {0U, 0x420U, 0x21U}) {
        Fake x;
        x.regs[operation_status] = static_cast<std::uint16_t>(op);
        auto y = read_snapshot(x);
        CHECK(y.error == Error::not_ready && !y.sample && x.calls == 2);
    }
    Fake missing;
    missing.regs[battery_status] = 0;
    CHECK(read_snapshot(missing).error == Error::not_ready);
    Fake removed;
    removed.change = 12;
    removed.changed = 0;
    CHECK(read_snapshot(removed).error == Error::not_ready);
    Fake changed;
    changed.change = 13;
    changed.changed = 0x22;
    CHECK(read_snapshot(changed).error == Error::status_changed);
    for (auto cmd : {voltage, temperature, full, soc}) {
        Fake x;
        x.regs[cmd] = 0xffff;
        if (cmd == full) x.regs[cmd] = 0;
        auto y = read_snapshot(x);
        CHECK(y.error == Error::invalid_value && !y.sample);
    }
    Fake bad;
    bad.regs[remaining] = 1501;
    CHECK(read_snapshot(bad).error == Error::invalid_value);
    Fake charging;
    charging.regs[current] = 640;
    charging.regs[time_empty] = 0xffff;
    charging.regs[time_full] = 0;
    charging.regs[battery_status] = 0x0d0a;
    auto z = read_snapshot(charging);
    CHECK(z.sample && z.sample->milliamps == 640 && !z.sample->minutes_to_empty &&
          z.sample->minutes_to_full == 0);
    CHECK(z.sample->charge_inhibited() && z.sample->overtemperature() &&
          z.sample->shutdown_requested());
    return meshable_test::summary("fuel_gauge");
}
