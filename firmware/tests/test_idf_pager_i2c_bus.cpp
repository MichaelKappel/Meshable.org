#include "../native-idf/main/idf_pager_i2c_bus.hpp"
#include <cstdlib>
#include <iostream>
#include "check.hpp"
using namespace meshable::native_pager;
namespace sdk = sdk_i2c_alloc_stub;
struct Authority : I2cAuthority {
    std::uint64_t epoch{42};
    bool prepared{true}, inhibited{true};
    unsigned faults{};
    std::optional<std::uint64_t> prepared_epoch() noexcept override {
        return prepared ? std::optional<std::uint64_t>{epoch} : std::nullopt;
    }
    bool charge_inhibited(std::uint64_t e) noexcept override { return inhibited && e == epoch; }
    void bus_fault() noexcept override { ++faults; }
};
int main() {
    using State = IdfPagerI2cBus::State;
    {
        sdk::reset();
        Authority a;
        IdfPagerI2cBus b(a);
        CHECK(b.open() && b.state() == State::ready);
        CHECK(sdk::config.i2c_port == 0 && sdk::config.sda_io_num == 3 &&
              sdk::config.scl_io_num == 2 && !sdk::config.flags.enable_internal_pullup);
        auto h = b.handles();
        CHECK(h.complete() && h.codec && h.motor && h.clock && sdk::calls == 8);
        CHECK(sdk::configs[0].device_address == 0x6b && sdk::configs[1].device_address == 0x55 &&
              sdk::configs[2].device_address == 0x34 && sdk::configs[3].device_address == 0x20 &&
              sdk::configs[4].device_address == 0x18 && sdk::configs[5].device_address == 0x5a &&
              sdk::configs[6].device_address == 0x51);
        for (auto c : sdk::configs)
            CHECK(c.scl_speed_hz == 100000);
        CHECK(b.continuity_epoch(h.keyboard) == 42 && b.externally_inhibited(h.charger, 42) &&
              !b.externally_inhibited(h.gauge, 42) && b.continuity_epoch(h.codec) == 42 &&
              b.continuity_epoch(h.motor) == 42 && b.continuity_epoch(h.clock) == 42);
        CHECK(!b.close(false) && sdk::calls == 8 && !b.open());
        CHECK(b.close(true) && b.state() == State::retired && sdk::calls == 16);
        CHECK(sdk::removed[0] == h.clock && sdk::removed[1] == h.motor &&
              sdk::removed[2] == h.codec && sdk::removed[3] == h.expander &&
              sdk::removed[4] == h.keyboard && sdk::removed[5] == h.gauge &&
              sdk::removed[6] == h.charger && !b.handles().complete() && !b.open());
    }
    for (unsigned n = 1; n <= 5; ++n) {
        sdk::reset();
        Authority a;
        IdfPagerI2cBus b(a);
        sdk::fail_at = n;
        CHECK(!b.open() && b.state() == State::fault && a.faults == 1 && sdk::calls == n &&
              !b.handles().complete() && !b.close(true));
    }
    // The sound chip, the motor and the clock chip are parts the Pager works
    // without.
    for (const unsigned part : {0u, 1u, 2u}) {
        sdk::reset();
        Authority a;
        IdfPagerI2cBus b(a);
        sdk::fail_at = 6 + part;
        CHECK(b.open() && b.state() == State::ready && !a.faults);
        const auto h = b.handles();
        CHECK(h.complete() && !h.codec == (part == 0) && !h.motor == (part == 1) &&
              !h.clock == (part == 2));
        CHECK(!b.continuity_epoch(part == 0 ? h.codec : part == 1 ? h.motor : h.clock));
        sdk::bus.missing = 1;
        sdk::fail_at = 0;
        CHECK(b.close(true) && b.state() == State::retired && sdk::removals == 6 &&
              sdk::removed[2] == h.expander);
    }
    // ... unless the session ended during that call.
    {
        sdk::reset();
        static Authority a;
        IdfPagerI2cBus b(a);
        sdk::during_call = [] {
            if (sdk::calls == 6) a.prepared = false;
        };
        CHECK(!b.open() && b.state() == State::fault && a.faults == 1);
    }
    for (unsigned n = 9; n <= 16; ++n) {
        sdk::reset();
        Authority a;
        IdfPagerI2cBus b(a);
        CHECK(b.open());
        sdk::fail_at = n;
        CHECK(!b.close(true) && b.state() == State::fault && a.faults == 1 && sdk::calls == n &&
              !b.close(true));
    }
    {
        sdk::reset();
        Authority a;
        a.inhibited = false;
        IdfPagerI2cBus b(a);
        CHECK(!b.open() && sdk::calls == 0);
    }
    {
        sdk::reset();
        Authority a;
        IdfPagerI2cBus b(a);
        CHECK(b.open());
        auto h = b.handles();
        ++a.epoch;
        CHECK(!b.continuity_epoch(h.charger) && b.state() == State::fault && a.faults == 1 &&
              sdk::calls == 8 && !b.close(true));
    }
    std::cout << "Pager I2C allocator: fixed bus/address/speed, exact resource lifetime, fail-stop "
                 "and release order\n";
    return meshable_test::summary("idf_pager_i2c_bus");
}
