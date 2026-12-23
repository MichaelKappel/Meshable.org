#include "../boards/lilygo/tlora-pager-lr1121/power/charger_probe.hpp"
#include <array>
#include <cstdlib>
#include <iostream>
#include "check.hpp"
using namespace meshable::pager_power;
class FakeIo final : public RegisterIo {
public:
    std::array<std::uint8_t, 256> registers{};
    unsigned calls{}, writes{}, fail_at{}, ignore_at{};
    std::array<std::uint8_t, 2> write_regs{};
    FakeIo() {
        registers[identity_register] = 0x06;
        registers[control_register] = 0x1a;
        registers[current_register] = 0x20;
    }
    bool read(std::uint8_t reg, std::uint8_t& value) noexcept override {
        if (++calls == fail_at) return false;
        value = registers[reg];
        return true;
    }
    bool write(std::uint8_t reg, std::uint8_t value) noexcept override {
        if (++calls == fail_at) return false;
        if (writes < write_regs.size()) write_regs[writes] = reg;
        ++writes;
        if (calls != ignore_at) registers[reg] = value;
        return true;
    }
};
int main() {
    FakeIo io;
    CHECK(inspect(io) == Result::control_mismatch && io.writes == 0);
    io.calls = 0;
    CHECK(prepare_inhibited(io) == Result::observed_inhibited);
    CHECK(io.calls == 8 && io.writes == 2);
    CHECK(io.write_regs[0] == control_register && io.write_regs[1] == current_register);
    CHECK(io.registers[control_register] == 0x0a && io.registers[current_register] == 10);
    // Every read or write may fail; the sequence stops immediately, never claims success.
    for (unsigned fail = 1; fail <= 8; ++fail) {
        FakeIo fault;
        fault.fail_at = fail;
        CHECK(prepare_inhibited(fault) == Result::io_error && fault.calls == fail);
    }
    for (unsigned raw = 0; raw < 256; ++raw) {
        FakeIo chip;
        chip.registers[identity_register] = static_cast<std::uint8_t>(raw);
        const bool valid = raw == 2 || raw == 6 || raw == 66 || raw == 70;
        CHECK(expected_identity(static_cast<std::uint8_t>(raw)) == valid);
        if (!valid)
            CHECK(prepare_inhibited(chip) == Result::unexpected_identity && chip.writes == 0);
        FakeIo bits;
        bits.registers[control_register] = static_cast<std::uint8_t>(raw);
        CHECK(prepare_inhibited(bits) == Result::observed_inhibited);
        CHECK(bits.registers[control_register] == (raw & 15));
        bits.registers[current_register] = static_cast<std::uint8_t>(raw);
        CHECK(inspect(bits) == (raw == 10 ? Result::observed_inhibited : Result::current_mismatch));
    }
    FakeIo stuck_control;
    stuck_control.ignore_at = 3;
    CHECK(prepare_inhibited(stuck_control) == Result::control_mismatch &&
          stuck_control.writes == 1);
    FakeIo stuck_current;
    stuck_current.ignore_at = 5;
    CHECK(prepare_inhibited(stuck_current) == Result::current_mismatch);
    // A reset after a successful readback invalidates the observation.
    io.registers[control_register] = 0x1a;
    io.registers[current_register] = 0x20;
    CHECK(inspect(io) == Result::control_mismatch);
    CHECK(io.writes == 2);  // inspect never writes.
    return meshable_test::summary("charger_probe");
}
