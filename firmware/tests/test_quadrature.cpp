#include "../boards/lilygo/tlora-pager-lr1121/input/quadrature.hpp"
#include <array>
#include <cstdlib>
#include <iostream>
#include "check.hpp"
using meshable::pager_input::Quadrature;
using Step = Quadrature::Step;
// Independent oracle: a bounded path erases backtracks rather than adding
// signed quarters. A complete path returns to the verified starting phase.
struct Oracle {
    std::array<unsigned, 5> path{};
    unsigned size{1}, anchor{};
    bool forward{}, synced{true};
    Oracle(unsigned a, bool f) : anchor(a), forward(f) { path[0] = a; }
    Step sample(unsigned phase) {
        if (!synced) {
            if (phase == anchor) {
                synced = true;
                size = 1;
            }
            return Step::none;
        }
        const auto last = path[size - 1];
        if (phase == last) return Step::none;
        if ((phase ^ last) == 3) {
            synced = phase == anchor;
            size = 1;
            return Step::none;
        }
        if (size > 1 && phase == path[size - 2]) {
            --size;
            return Step::none;
        }
        path[size++] = phase;
        if (phase != anchor) return Step::none;
        const bool complete = size == 5;
        constexpr std::array<unsigned, 4> next{1, 3, 0, 2};
        const bool increasing = path[1] == next[anchor];
        size = 1;
        if (!complete) return Step::none;
        return increasing == forward ? Step::forward : Step::reverse;
    }
};
int main() {
    Quadrature unattached;
    CHECK(unattached.sample(1, 0) == Step::none);
    CHECK(!unattached.attach(0, true, 0, false) && !unattached.attach(4, true, 0, true));
    constexpr std::array<unsigned, 4> next{1, 3, 0, 2};
    std::uint64_t operations = 0;
    for (unsigned anchor = 0; anchor < 4; ++anchor)
        for (bool forward : {false, true}) {
            // Exhaust every seven-sample stream for all phase anchors/orientations.
            for (unsigned stream = 0; stream < (1u << 14); ++stream) {
                Quadrature q;
                Oracle oracle(anchor, forward);
                CHECK(q.attach(static_cast<std::uint8_t>(anchor), forward, 1, true));
                auto bits = stream;
                for (unsigned step = 0; step < 7; ++step) {
                    const auto phase = bits & 3u;
                    bits >>= 2;
                    const auto got = q.sample(static_cast<std::uint8_t>(phase), 1);
                    const auto expected = oracle.sample(phase);
                    ++operations;
                    if (got != expected) {
                        std::cerr << "anchor=" << anchor << " forward=" << forward
                                  << " stream=" << stream << " step=" << step << '\n';
                        return EXIT_FAILURE;
                    }
                }
            }
            // Interrupt each position of a partial rotation; no old gesture can
            // contribute to the next complete rotation.
            for (unsigned cut = 0; cut < 4; ++cut) {
                Quadrature q;
                CHECK(q.attach(static_cast<std::uint8_t>(anchor), forward, 4, true));
                auto phase = anchor;
                for (unsigned i = 0; i < cut; ++i) {
                    phase = next[phase];
                    CHECK(q.sample(static_cast<std::uint8_t>(phase), 4) == Step::none);
                }
                CHECK(q.sample(static_cast<std::uint8_t>(phase), 5) == Step::none);
                while (phase != anchor) {
                    phase = next[phase];
                    CHECK(q.sample(static_cast<std::uint8_t>(phase), 5) == Step::none);
                }
                for (unsigned i = 0; i < 4; ++i) {
                    phase = next[phase];
                    CHECK(q.sample(static_cast<std::uint8_t>(phase), 5) ==
                          (i == 3 ? (forward ? Step::forward : Step::reverse) : Step::none));
                }
                CHECK(q.sample(4, 5) == Step::fault &&
                      q.sample(static_cast<std::uint8_t>(anchor), 5) == Step::none);
                CHECK(q.attach(static_cast<std::uint8_t>(anchor), forward, 6, true));
                q.invalidate();
                CHECK(q.sample(static_cast<std::uint8_t>(next[anchor]), 6) == Step::none);
            }
        }
    std::cout << "Quadrature oracle comparisons: " << operations
              << "; revision/invalid/recovery cases passed\n";
    return meshable_test::summary("quadrature");
}
