#pragma once
// Two devices, or a device and a browser, with streams between them for host
// tests (v0.1.258): pieces of any length, short buffers, breaks.
#include "meshable/map/lanes.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <deque>
#include <random>
#include <string>

namespace sim {

struct LaneAir {
    struct Wire {
        bool used{}, gone{}, left[2]{}, broken{};  // left: this side closed
        std::deque<std::uint8_t> to[2];            // what waits for side 0, side 1
    };
    std::array<Wire, meshable::map::Lanes::most> wires;
    std::size_t room{4000};         // bytes on their way in one direction
    std::size_t largest{1u << 20};  // in one go
    bool reachable{true};
    long cut_after{-1};  // breaks every wire after so many bytes
    std::uint64_t carried{};
    std::mt19937 dice{1};

    int free_wire() {
        for (std::size_t i = 0; i < wires.size(); ++i)
            if (!wires[i].used) return static_cast<int>(i);
        return -1;
    }
    int connect() {
        const int i = reachable ? free_wire() : -1;
        if (i < 0) return -1;
        auto& w = wires[static_cast<std::size_t>(i)];
        w = {};
        w.used = true;
        return i;
    }
    void cut() {
        for (auto& w : wires)
            w.broken = w.used;
    }
    int read(Wire& w, int side, void* out, std::size_t n) {
        if (w.broken) return -1;
        auto& q = w.to[side];
        if (q.empty()) return w.left[1 - side] ? -1 : 0;
        n = std::min({n, q.size(), 1 + dice() % largest});
        std::copy_n(q.begin(), n, static_cast<std::uint8_t*>(out));
        q.erase(q.begin(), q.begin() + static_cast<std::ptrdiff_t>(n));
        return static_cast<int>(n);
    }
    int write(Wire& w, int side, const void* data, std::size_t n) {
        if (w.broken || w.left[1 - side]) return -1;
        auto& q = w.to[1 - side];
        n = std::min({n, room > q.size() ? room - q.size() : 0, 1 + dice() % largest});
        const auto* b = static_cast<const std::uint8_t*>(data);
        q.insert(q.end(), b, b + n);
        carried += n;
        if (cut_after >= 0 && (cut_after -= static_cast<long>(n)) < 0) {
            cut();
            cut_after = -1;
        }
        return static_cast<int>(n);
    }
    void close(Wire& w, int side) {
        w.left[side] = true;
        if (side == 0) w.gone = true;  // a lane is its visitor's until the giver closes it
        if (w.gone && (w.left[1] || w.broken)) w = {};
    }
};

// The side that gives.
struct Giver final : meshable::map::Lanes {
    LaneAir& air;
    explicit Giver(LaneAir& a) : air(a) {}
    void attend() noexcept override {}
    bool open(unsigned i) noexcept override { return air.wires[i].used && !air.wires[i].gone; }
    int read(unsigned i, void* out, std::size_t n) noexcept override {
        return air.read(air.wires[i], 0, out, n);
    }
    int write(unsigned i, const void* data, std::size_t n) noexcept override {
        return air.write(air.wires[i], 0, data, n);
    }
    void close(unsigned i) noexcept override { air.close(air.wires[i], 0); }
    void wait(unsigned) noexcept override {}
    bool dial() noexcept override { return false; }
};
// The side that gets.
struct Getter final : meshable::map::Lanes {
    LaneAir& air;
    int wire{-1};
    unsigned dials{};
    explicit Getter(LaneAir& a) : air(a) {}
    void attend() noexcept override {}
    bool open(unsigned i) noexcept override { return i == 0 && wire >= 0; }
    LaneAir::Wire& mine() { return air.wires[static_cast<std::size_t>(wire)]; }
    int read(unsigned, void* out, std::size_t n) noexcept override {
        return wire < 0 ? -1 : air.read(mine(), 1, out, n);
    }
    int write(unsigned, const void* data, std::size_t n) noexcept override {
        return wire < 0 ? -1 : air.write(mine(), 1, data, n);
    }
    void close(unsigned) noexcept override {
        if (wire >= 0) air.close(mine(), 1);
        wire = -1;
    }
    void wait(unsigned) noexcept override {}
    bool dial() noexcept override {
        ++dials;
        if (wire >= 0) close(0);
        wire = air.connect();
        return wire >= 0;
    }
};

}  // namespace sim
