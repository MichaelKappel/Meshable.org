#pragma once
#include <cstdint>
#include <cstddef>
#include <vector>
// Signature-only behavioral double; no SDK or physical transaction timing.
struct TwoWire {
    std::vector<unsigned> addresses, commands;
    std::vector<int> rx{0x02, 0x00};
    std::size_t index{}, write_result{1}, requested{};
    unsigned ends{}, requests{}, stop_code{};
    bool last_end_stop{}, last_request_stop{};
    int available_override{-1};
    void beginTransmission(std::uint8_t a) { addresses.push_back(a); }
    std::size_t write(std::uint8_t c) {
        commands.push_back(c);
        return write_result;
    }
    std::uint8_t endTransmission(bool stop) {
        ++ends;
        last_end_stop = stop;
        return static_cast<std::uint8_t>(stop_code);
    }
    std::size_t requestFrom(std::uint8_t a, std::size_t n, bool stop) {
        addresses.push_back(a);
        ++requests;
        requested = n;
        last_request_stop = stop;
        index = 0;
        return rx.size();
    }
    int available() {
        return available_override >= 0 ? available_override : static_cast<int>(rx.size() - index);
    }
    int read() { return index < rx.size() ? rx[index++] : -1; }
};
extern TwoWire Wire;
