#pragma once
// Small helpers of several host tests (v0.1.262).
#include "check.hpp"
#include "meshable/base/text.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace meshable_test {

// Bytes written as hexadecimal digits; blanks between them do not count.
inline std::vector<std::uint8_t> hex(std::string text) {
    text.erase(std::remove(text.begin(), text.end(), ' '), text.end());
    std::vector<std::uint8_t> out(text.size() / 2);
    CHECK(text.size() % 2 == 0 && meshable::base::read_hex(text.data(), out.data(), out.size()));
    return out;
}
template <std::size_t N>
std::array<std::uint8_t, N> hex(const char* text) {
    const auto v = hex(std::string(text));
    std::array<std::uint8_t, N> a{};
    std::copy_n(v.begin(), std::min(N, v.size()), a.begin());
    return a;
}

}  // namespace meshable_test
