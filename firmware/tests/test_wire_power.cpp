#include "../boards/lilygo/tlora-pager-lr1121/bus/wire_power.hpp"
#include <cstdlib>
#include <iostream>
#include "check.hpp"
using namespace meshable;
int main() {
    TwoWire bus;
    pager_bus::PowerBus port(bus);
    std::uint8_t lo = 99, hi = 98;
    CHECK(!port.read(pager_power::identity_register, lo) && lo == 99 && bus.addresses.empty());
    port.attach();
    bus.rx = {2};
    CHECK(!port.write(pager_power::control_register, 0) && bus.addresses.empty());
    CHECK(!port.read(0xff, lo) && !port.read(0xff, lo, hi) && bus.addresses.empty());
    CHECK(port.read(pager_power::identity_register, lo) && lo == 2);
    CHECK(bus.addresses.size() == 2 && bus.addresses[0] == 0x6b && bus.addresses[1] == 0x6b);
    CHECK(bus.commands[0] == 0x14 && !bus.last_end_stop && bus.last_request_stop &&
          bus.requested == 1);
    bus.rx = {0x34, 0x12};
    CHECK(port.read(pager_gauge::voltage, lo, hi) && lo == 0x34 && hi == 0x12);
    CHECK(bus.addresses.back() == 0x55 && bus.commands.back() == 0x08 && bus.requested == 2);
    port.detach();
    CHECK(!port.read(pager_gauge::voltage, lo, hi));
    for (int fault = 0; fault < 6; ++fault) {
        TwoWire broken;
        pager_bus::PowerBus p(broken);
        p.attach();
        broken.rx = {1, 2};
        switch (fault) {
            case 0:
                broken.write_result = 0;
                break;
            case 1:
                broken.stop_code = 4;
                break;
            case 2:
                broken.rx = {1};
                break;
            case 3:
                broken.rx = {1, 2, 3};
                break;
            case 4:
                broken.available_override = 1;
                break;
            case 5:
                broken.rx = {1, -1};
                break;
        }
        lo = 99;
        hi = 98;
        CHECK(!p.read(pager_gauge::voltage, lo, hi) && lo == 99 && hi == 98);
        auto count = broken.addresses.size();
        p.detach();
        p.attach();
        CHECK(!p.read(pager_gauge::voltage, lo, hi) && broken.addresses.size() == count);
    }
    return meshable_test::summary("wire_power");
}
