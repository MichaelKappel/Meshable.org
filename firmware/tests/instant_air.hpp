#pragma once
// Shared air without time (v0.1.262, out of the tests of both networks):
// whatever one radio transmits, every other configured radio with the same
// frequency and sync word receives at once. mesh_air.hpp has one that takes time.
#include "meshable/mesh/lora_radio.hpp"
#include <cstring>
#include <utility>
#include <vector>

namespace sim {
using namespace meshable::mesh;

struct Air;
struct SimRadio final : LoRaRadio {
    Air* air{};
    meshtastic::LoRaParams p{};
    bool configured{}, sending{}, busy{}, refuse{};
    bool hold{};  // the transmission is still going on
    std::vector<Frame> inbox;
    std::vector<std::vector<std::uint8_t>> sent;
    int done{};
    bool configure(const meshtastic::LoRaParams& lp) noexcept override {
        p = lp;
        configured = true;
        return true;
    }
    bool transmit(const std::uint8_t* d, std::size_t n) noexcept override;
    bool channel_busy() noexcept override { return busy; }
    Event poll(Frame& out) noexcept override {
        if (done && !hold) {
            --done;
            return Event::tx_done;
        }
        if (inbox.empty()) return Event::none;
        out = inbox.front();
        inbox.erase(inbox.begin());
        return Event::received;
    }
    void sleep() noexcept override { configured = false; }
    std::int8_t max_power_dbm(bool wide) const noexcept override { return wide ? 13 : 22; }
};
struct Air {
    std::vector<SimRadio*> radios;
    bool drop_all{};
    const SimRadio* unheard{};  // sends, and nobody receives it
    // Out of range pairs (both directions); everything else hears everything.
    std::vector<std::pair<const SimRadio*, const SimRadio*>> apart;
    bool hears(const SimRadio* a, const SimRadio* b) const {
        for (const auto& [x, y] : apart)
            if ((x == a && y == b) || (x == b && y == a)) return false;
        return true;
    }
};
inline bool SimRadio::transmit(const std::uint8_t* d, std::size_t n) noexcept {
    if (!configured || refuse) return false;
    sent.emplace_back(d, d + n);
    ++done;
    if (!air->drop_all && air->unheard != this)
        for (auto* r : air->radios)
            if (r != this && r->configured && r->p.frequency_hz == p.frequency_hz &&
                r->p.sync_word == p.sync_word && air->hears(this, r)) {
                Frame f{};
                std::memcpy(f.data.data(), d, n);
                f.size = n;
                f.rssi_dbm = -80;
                f.snr_db = 7;
                r->inbox.push_back(f);
            }
    return true;
}

}  // namespace sim
