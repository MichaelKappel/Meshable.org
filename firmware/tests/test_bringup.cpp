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
#define CHECK(x) do { if (!(x)) { std::cerr << "Failed: " #x << '\n'; return EXIT_FAILURE; } } while (false)
int main() {
    fake_millis = std::numeric_limits<std::uint32_t>::max() - 999;
    setup();
    CHECK(Serial.baud == 115200 && Serial.lines.empty());
    CHECK(Wire.addresses.empty() && Wire.commands.empty());
    fake_millis += 1999; loop(); CHECK(Serial.lines.empty());
    ++fake_millis; loop(); CHECK(Serial.lines.size() == 1);
    CHECK(Serial.lines.front().find("MESHABLE BRINGUP 0.1.170") != std::string::npos);
    CHECK(Serial.lines.front().find("RF DISABLED") != std::string::npos);
    CHECK(Serial.lines.front().find("INTEGRATION SELF-TEST PASS") != std::string::npos);
    core_ok = false; // Force failure display without touching hardware.
    loop(); CHECK(Serial.lines.size() == 1);
    fake_millis += 10000; loop(); CHECK(Serial.lines.size() == 2);
    CHECK(Serial.lines.back().find("INTEGRATION SELF-TEST FAIL") != std::string::npos);
    loop(); CHECK(Serial.lines.size() == 2);
    return EXIT_SUCCESS;
}
