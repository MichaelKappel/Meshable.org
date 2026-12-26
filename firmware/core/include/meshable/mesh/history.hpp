#pragma once
// The packets a Meshtastic node has met lately, by sender and number, with
// what decides whether to pass one on once more (v0.1.248; before that only
// "seen or not"): who has passed it on, whom it was meant for, and the most
// hops a copy had left. The rules that use it are stock's (PacketHistory,
// NextHopRouter), see node.hpp.
#include "meshtastic.hpp"
#include <array>
#include <cstddef>
#include <cstdint>

namespace meshable::mesh {

struct Heard {
    std::uint32_t from{}, id{};
    std::uint8_t next_hop{};  // named by the first copy: only that relay passes it on
    std::uint8_t best{};      // most hops left on any copy
    std::uint8_t enough{1};   // copies from others that make ours unnecessary
    bool unread{};            // for us, but we lacked the key
    bool trace{};             // a trace route: the one payload a relay adds to
    // Relay bytes (last byte of the node number) of those who sent a copy,
    // the sender's own and ours included. 0: a free place.
    std::array<std::uint8_t, 6> relays{};

    bool has(std::uint8_t relay) const noexcept {
        for (const auto r : relays)
            if (r && r == relay) return true;
        return false;
    }
    // The first ones matter: a full list keeps them.
    void add(std::uint8_t relay) noexcept {
        if (!relay || has(relay)) return;
        for (auto& r : relays)
            if (!r) {
                r = relay;
                return;
            }
    }
    void remove(std::uint8_t relay) noexcept {
        for (auto& r : relays)
            if (r == relay) r = 0;
    }
};

class History {
public:
    static constexpr std::size_t capacity = 128;
    Heard* find(std::uint32_t from, std::uint32_t id) noexcept {
        for (auto& h : items_)
            if (h.id == id && h.from == from) return &h;
        return nullptr;
    }
    // In place of the oldest.
    Heard& add(const meshtastic::Header& h) noexcept {
        auto& item = items_[next_];
        next_ = (next_ + 1) % capacity;
        item = Heard{};
        item.from = h.from;
        item.id = h.id;
        item.next_hop = h.next_hop;
        item.best = h.hop_limit();
        item.add(h.relay);
        return item;
    }
    void clear() noexcept { *this = History{}; }

private:
    std::array<Heard, capacity> items_{};
    std::size_t next_{};
};

}  // namespace meshable::mesh
