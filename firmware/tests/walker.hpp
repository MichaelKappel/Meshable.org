#pragma once
// Somebody who walks, for host tests: along corners given in metres north and
// east of a starting place, with a GPS receiver that is some metres off, drifts,
// falls silent and now and then lies.
#include "meshable/clock/nmea.hpp"
#include <cmath>
#include <random>
#include <utility>
#include <vector>

namespace sim {
using meshable::clocks::Fix;
using meshable::places::Point;

struct Walker {
    using Corners = std::vector<std::pair<double, double>>;
    Point from{430700000, -894000000};
    Corners way;
    double speed{1.3};  // metres a second
    double noise{2.5};  // how far off a place is, in the middle
    std::mt19937 dice{7};

    double at_m{};  // how far it has come along `way`
    double drift_n{}, drift_e{};
    double course{};

    double all() const {
        double sum = 0;
        for (std::size_t i = 1; i < way.size(); ++i)
            sum += std::hypot(way[i].first - way[i - 1].first, way[i].second - way[i - 1].second);
        return sum;
    }
    bool there() const { return at_m >= all(); }
    std::pair<double, double> flat() {
        double left = at_m;
        for (std::size_t i = 1; i < way.size(); ++i) {
            const double n = way[i].first - way[i - 1].first, e = way[i].second - way[i - 1].second,
                         l = std::hypot(n, e);
            if (l > 0) course = std::atan2(e, n) * 57.29578;
            if (left <= l && l > 0)
                return {way[i - 1].first + n * left / l, way[i - 1].second + e * left / l};
            left -= l;
        }
        return way.back();
    }
    Point truth() {
        const auto f = flat();
        return meshable::places::moved(from, f.first, f.second);
    }
    // A second later.
    Fix step(double moving = 1) {
        at_m = std::min(all(), at_m + speed * moving);
        std::normal_distribution<double> d(0, noise);
        // Mostly the same error as a second ago, as with a real receiver.
        drift_n = drift_n * 0.95 + d(dice) * 0.3;
        drift_e = drift_e * 0.95 + d(dice) * 0.3;
        const auto f = flat();
        Fix out{};
        out.at = meshable::places::moved(from, f.first + drift_n, f.second + drift_e);
        out.about_m = static_cast<std::uint16_t>(5 + noise);
        out.speed_cm = static_cast<std::uint16_t>(there() ? 10 : speed * moving * 100);
        out.course = static_cast<std::uint16_t>(static_cast<int>(course + 720) % 360);
        out.satellites = 9;
        return out;
    }
    // The same corners the other way round, from the end.
    void turn_round() {
        way = {way.rbegin(), way.rend()};
        at_m = 0;
    }
};

}  // namespace sim
