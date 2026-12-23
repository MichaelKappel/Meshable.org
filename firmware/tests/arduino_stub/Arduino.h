#pragma once
#include <cstdint>
#include <string>
#include <vector>
struct StubSerial {
    unsigned baud{};
    std::vector<std::string> lines;
    void begin(unsigned speed) { baud = speed; }
    void println(const char* text) { lines.emplace_back(text); }
};
extern StubSerial Serial;
extern std::uint32_t fake_millis;
inline std::uint32_t millis() {
    return fake_millis;
}
inline void delay(unsigned) {}
