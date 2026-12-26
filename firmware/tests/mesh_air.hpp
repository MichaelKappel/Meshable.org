#pragma once
// A shared radio channel that takes time (v0.1.248), for tests of passing
// messages on. Unlike the instant air of the other tests, a frame lasts as
// long as on a real radio; a radio hears nothing while it sends; two frames
// that overlap at a receiver are both lost to it; and a radio only hears the
// ones in its range, so two of them can talk over each other for a third.
#include "meshable/mesh/node.hpp"
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <set>
#include <utility>
#include <vector>

namespace sim {

struct MeshAir;
struct MeshRadio final : meshable::mesh::LoRaRadio {
    MeshAir* air{};
    std::size_t index{};
    meshable::mesh::meshtastic::LoRaParams p{};
    bool on{};
    std::deque<Frame> inbox;
    std::vector<std::vector<std::uint8_t>> sent;
    int done{};
    bool dead{}, faulty{};  // a chip in trouble: does not start, stops answering
    bool configure(const meshable::mesh::meshtastic::LoRaParams& lp) noexcept override {
        if (dead) return false;
        p = lp;
        on = true;
        return true;
    }
    bool transmit(const std::uint8_t* d, std::size_t n) noexcept override;
    bool channel_busy() noexcept override;
    Event poll(Frame& out) noexcept override {
        if (faulty) return Event::fault;
        if (done) {
            --done;
            return Event::tx_done;
        }
        if (inbox.empty()) return Event::none;
        out = inbox.front();
        inbox.pop_front();
        return Event::received;
    }
    void sleep() noexcept override { on = false; }
    std::int8_t max_power_dbm(bool wide) const noexcept override { return wide ? 13 : 22; }
};

struct MeshAir {
    struct Flight {
        std::size_t from{};
        std::uint64_t start{}, end{};
        std::vector<std::uint8_t> data;
        std::set<std::size_t> spoiled;  // receivers that lost it
    };
    std::uint64_t now{1000};
    std::deque<MeshRadio> radios;
    std::set<std::pair<std::size_t, std::size_t>> links;  // both directions
    std::vector<Flight> flights;
    unsigned collisions{};
    // Returns true to lose this frame on this link.
    std::function<bool(std::size_t from, std::size_t to, const std::vector<std::uint8_t>&)> lose;
    int snr{7};
    std::map<std::pair<std::size_t, std::size_t>, int> signal;  // from, to: instead of snr

    MeshRadio& add() {
        radios.emplace_back();
        radios.back().air = this;
        radios.back().index = radios.size() - 1;
        return radios.back();
    }
    void link(std::size_t a, std::size_t b) {
        links.insert({a, b});
        links.insert({b, a});
    }
    bool hears(std::size_t to, std::size_t from) const {
        return links.count({from, to}) && radios[to].on &&
               radios[to].p.frequency_hz == radios[from].p.frequency_hz &&
               radios[to].p.sync_word == radios[from].p.sync_word;
    }
    bool send(std::size_t from, const std::uint8_t* d, std::size_t n) {
        Flight f;
        f.from = from;
        f.start = now;
        f.end = now + meshable::mesh::meshtastic::airtime_us(radios[from].p, n) / 1000 + 1;
        f.data.assign(d, d + n);
        for (auto& o : flights)
            for (std::size_t to = 0; to < radios.size(); ++to) {
                if (to == o.from) f.spoiled.insert(to);  // sending, so deaf
                if (to == from) o.spoiled.insert(to);
                if (hears(to, from) && hears(to, o.from)) {
                    collisions += to != o.from && to != from;
                    f.spoiled.insert(to);
                    o.spoiled.insert(to);
                }
            }
        flights.push_back(std::move(f));
        return true;
    }
    // Moves the clock and delivers what has ended.
    void advance(std::uint64_t ms) {
        now += ms;
        for (std::size_t i = 0; i < flights.size();) {
            if (flights[i].end > now) {
                ++i;
                continue;
            }
            const auto f = flights[i];
            flights.erase(flights.begin() + static_cast<std::ptrdiff_t>(i));
            ++radios[f.from].done;
            for (std::size_t to = 0; to < radios.size(); ++to) {
                if (to == f.from || !hears(to, f.from) || f.spoiled.count(to)) continue;
                if (lose && lose(f.from, to, f.data)) continue;
                meshable::mesh::LoRaRadio::Frame out{};
                std::memcpy(out.data.data(), f.data.data(), f.data.size());
                out.size = f.data.size();
                out.rssi_dbm = -90;
                const auto own = signal.find({f.from, to});
                out.snr_db = static_cast<std::int8_t>(own == signal.end() ? snr : own->second);
                radios[to].inbox.push_back(out);
            }
        }
    }
};
inline bool MeshRadio::transmit(const std::uint8_t* d, std::size_t n) noexcept {
    if (!on) return false;
    sent.emplace_back(d, d + n);
    return air->send(index, d, n);
}
inline bool MeshRadio::channel_busy() noexcept {
    for (const auto& f : air->flights)
        if (f.from != index && air->hears(index, f.from)) return true;
    return false;
}

}  // namespace sim
