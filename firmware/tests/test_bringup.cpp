// Compile the actual sketch against a small host stub, not the ESP32 SDK.
#include <Arduino.h>
#include <Wire.h>
#include <cstdlib>
#include <iostream>
#include <limits>
StubSerial Serial;
TwoWire Wire;
std::uint32_t fake_millis{};
#include "../boards/lilygo/tlora-pager-lr1121/bringup/bringup.ino"
#include "check.hpp"
int main() {
    fake_millis = std::numeric_limits<std::uint32_t>::max() - 999;
    setup();
    CHECK(Serial.baud == 115200 && Serial.lines.empty());
    CHECK(Wire.addresses.empty() && Wire.commands.empty());
    fake_millis += 1999;
    loop();
    CHECK(Serial.lines.empty());
    ++fake_millis;
    loop();
    CHECK(Serial.lines.size() == 1);
    CHECK(Serial.lines.front() == "MESHABLE BRINGUP " MESHABLE_EXPECTED_VERSION
                                  " | INTEGRATION SELF-TEST PASS | RF DISABLED");
    core_ok = false;  // Force failure display without touching hardware.
    loop();
    CHECK(Serial.lines.size() == 1);
    fake_millis += 10000;
    loop();
    CHECK(Serial.lines.size() == 2);
    CHECK(Serial.lines.back() == "MESHABLE BRINGUP " MESHABLE_EXPECTED_VERSION
                                 " | INTEGRATION SELF-TEST FAIL | RF DISABLED");
    loop();
    CHECK(Serial.lines.size() == 2);
    return meshable_test::summary("bringup");
}
