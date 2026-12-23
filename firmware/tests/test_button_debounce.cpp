#include "../boards/lilygo/tlora-pager-lr1121/input/button_debounce.hpp"
#include <cstdlib>
#include <iostream>
#include <limits>
#include "check.hpp"
using meshable::pager_input::ButtonDebounce;
using Edge = ButtonDebounce::Edge;
int main() {
    {
        ButtonDebounce b;
        CHECK(!b.attach(0, 0, 0, 10, true));
        CHECK(!b.attach(0, 0, 5, 0, true));
        CHECK(!b.attach(0, 0, 5, 10, false));
        CHECK(b.attach(0, 0, 5, 10, true));
        CHECK(!b.attach(0, 0, 5, 10, true));
        CHECK(b.sample(true, 1, 0) == Edge::none);
        CHECK(b.sample(false, 2, 0) == Edge::none);
        CHECK(b.sample(true, 3, 0) == Edge::none);
        CHECK(b.sample(true, 7, 0) == Edge::none);
        CHECK(b.sample(true, 8, 0) == Edge::press);
        b.dispatched(1);
        CHECK(b.sample(true, 9, 1) == Edge::none);
        CHECK(b.sample(false, 10, 1) == Edge::none);
        CHECK(b.sample(true, 11, 1) == Edge::none);
        CHECK(b.sample(false, 12, 1) == Edge::none);
        CHECK(b.sample(false, 17, 1) == Edge::release);
        b.dispatched(2);
        CHECK(b.sample(false, 18, 2) == Edge::none);
    }
    for (unsigned at = 0; at < 5; ++at) {
        ButtonDebounce b;
        CHECK(b.attach(0, 0, 5, 10, true));
        CHECK(b.sample(true, 1, 0) == Edge::none);
        CHECK(b.sample(true, 1 + at, 1) == Edge::none);
        CHECK(b.sample(true, 8, 1) == Edge::none);
        CHECK(b.sample(false, 9, 1) == Edge::none);
        CHECK(b.sample(false, 14, 1) == Edge::none);
        CHECK(b.sample(true, 15, 1) == Edge::none);
        CHECK(b.sample(true, 20, 1) == Edge::press);
    }
    {
        ButtonDebounce b;
        CHECK(b.attach(0, 0, 5, 10, true));
        CHECK(b.sample(true, 1, 0) == Edge::none);
        CHECK(b.sample(true, 6, 0) == Edge::press);
        b.dispatched(1);
        CHECK(b.sample(true, 7, 2) == Edge::none);
        CHECK(b.sample(false, 8, 2) == Edge::none);
        CHECK(b.sample(false, 13, 2) == Edge::release);
    }
    for (unsigned fault = 0; fault < 3; ++fault) {
        ButtonDebounce b;
        CHECK(b.attach(10, 0, 5, 10, true));
        CHECK(b.sample(true, 11, 0) == Edge::none);
        const auto result = fault == 0 ? b.sample(true, std::nullopt, 0)
                                       : b.sample(true, fault == 1 ? 10u : 22u, 0);
        CHECK(result == Edge::fault && !b.attached());
        CHECK(b.sample(true, 30, 0) == Edge::none);
    }
    {
        ButtonDebounce b;
        const auto max = std::numeric_limits<std::uint64_t>::max();
        CHECK(b.attach(max - 6, 0, 5, 5, true));
        CHECK(b.sample(true, max - 5, 0) == Edge::none);
        CHECK(b.sample(true, max, 0) == Edge::press);
        CHECK(b.sample(true, 0, 0) == Edge::fault);
    }
    unsigned comparisons = 0;
    for (unsigned threshold = 1; threshold <= 4; ++threshold)
        for (unsigned pattern = 0; pattern < 4096; ++pattern) {
            ButtonDebounce b;
            CHECK(b.attach(0, 0, threshold, 1, true));
            bool stable = false;
            unsigned run = 0;
            bool previous = false;
            for (unsigned i = 0; i < 12; ++i) {
                const bool pressed = (pattern >> i) & 1u;
                run = (i && pressed == previous) ? run + 1 : 1;
                previous = pressed;
                Edge expected = Edge::none;
                if (run > threshold && pressed != stable) {
                    stable = pressed;
                    expected = pressed ? Edge::press : Edge::release;
                }
                CHECK(b.sample(pressed, i + 1, 0) == expected);
                ++comparisons;
            }
        }
    std::cout
        << "Button debounce: " << comparisons
        << " independent oracle comparisons; revision, clock, bounce and release cases passed\n";
    return meshable_test::summary("button_debounce");
}
