#include "../native-idf/main/idf_clock.hpp"
#include <cstdlib>
#include <iostream>
#include <limits>
#include <type_traits>
#include "check.hpp"
using meshable::native_time::IdfClock;
static std::int64_t raw{};
static unsigned calls{};
extern "C" std::int64_t esp_timer_get_time() {
    ++calls;
    return raw;
}
int main() {
    static_assert(!std::is_copy_constructible_v<IdfClock>);
    IdfClock clock;
    CHECK(clock.sample() == 0);
    raw = 999;
    CHECK(clock.sample() == 0);
    raw = 1000;
    CHECK(clock.sample() == 1);
    CHECK(clock.sample() == 1);
    raw = 1999;
    CHECK(clock.sample() == 1);
    raw = 1998;
    CHECK(!clock.sample() && clock.fault());
    auto before = calls;
    raw = 2000;
    CHECK(!clock.sample() && calls == before);
    IdfClock negative;
    raw = -1;
    CHECK(!negative.sample() && negative.fault());
    before = calls;
    raw = 0;
    CHECK(!negative.sample() && calls == before);
    IdfClock large;
    raw = std::numeric_limits<std::int64_t>::max();
    CHECK(large.sample() == static_cast<std::uint64_t>(raw) / 1000 && !large.fault());
    std::cout << "Native local-clock SDK stub boundary passed\n";
    return meshable_test::summary("idf_clock");
}
