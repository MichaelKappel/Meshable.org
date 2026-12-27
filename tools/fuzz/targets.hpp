#pragma once
// What the search in engine.cpp works on: each target takes any bytes and
// checks what has to hold for them. Its seeds are good input, to start from.
#include <cstddef>
#include <cstdint>
#include <vector>

namespace fuzz {
using Bytes = std::vector<std::uint8_t>;
struct Target {
    const char* name;
    void (*run)(const std::uint8_t* data, std::size_t size);
    std::vector<Bytes> (*seeds)();
    std::size_t most;  // longer input makes no difference
};
const std::vector<Target>& targets();
[[noreturn]] void wrong(const char* what, const char* file, int line);
}  // namespace fuzz

#define HOLDS(expr) ((expr) ? void() : ::fuzz::wrong(#expr, __FILE__, __LINE__))
