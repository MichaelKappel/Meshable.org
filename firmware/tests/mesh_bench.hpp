#pragma once
// Several Meshtastic nodes on one simulated channel (v0.1.248, shared by its
// tests since v0.1.250): who hears whom, what each sent and reported.
#include "check.hpp"
#include "mesh_air.hpp"
#include <algorithm>
#include <memory>
#include <vector>

namespace sim {
using namespace meshable;
using namespace meshable::mesh;
namespace mt = meshable::mesh::meshtastic;

inline x25519::Key private_key(std::uint8_t seed) {
    x25519::Key k{};
    for (std::size_t i = 0; i < k.size(); ++i)
        k[i] = static_cast<std::uint8_t>(seed * 7 + i);
    k[0] &= 248;
    k[31] = static_cast<std::uint8_t>((k[31] & 127) | 64);
    return k;
}

// Nodes 0x10001, 0x20002, ... so that every relay byte differs.
struct Mesh {
    MeshAir air;
    std::vector<std::unique_ptr<Node>> nodes;
    std::vector<std::vector<Node::Event>> events;
    static std::uint32_t number(std::size_t i) {
        return static_cast<std::uint32_t>((i + 1) * 0x10001);
    }
    static std::uint8_t byte(std::size_t i) { return static_cast<std::uint8_t>(i + 1); }
    static NodeConfig config(std::size_t i, bool relay, bool pki, std::uint8_t region) {
        NodeConfig c{};
        c.settings = {region, contacts::meshtastic::long_fast, 0};
        c.node = number(i);
        mt::node_id(c.node, c.user.id);
        c.user.long_name.assign("N");
        c.relay = relay;
        c.user.role = relay ? mt::role_client : mt::role_client_mute;
        c.pki = pki;
        if (pki) c.private_key = private_key(byte(i));
        return c;
    }
    explicit Mesh(std::size_t n, bool pki = false, std::uint8_t region = 1) {
        for (std::size_t i = 0; i < n; ++i) {
            nodes.push_back(std::make_unique<Node>(air.add()));
            CHECK(nodes.back()->start(config(i, true, pki, region), air.now));
        }
        events.resize(n);
        if (pki)
            for (std::size_t i = 0; i < n; ++i)
                for (std::size_t j = 0; j < n; ++j)
                    if (i != j) nodes[i]->restore_key(number(j), nodes[j]->public_key());
    }
    void line() {
        for (std::size_t i = 1; i < nodes.size(); ++i)
            air.link(i - 1, i);
    }
    void together() {
        for (std::size_t i = 0; i < nodes.size(); ++i)
            for (std::size_t j = 0; j < i; ++j)
                air.link(i, j);
    }
    void run(std::uint64_t ms) {
        for (std::uint64_t t = 0; t < ms; t += 10) {
            air.advance(10);
            for (std::size_t i = 0; i < nodes.size(); ++i) {
                nodes[i]->service(air.now);
                for (Node::Event e{}; nodes[i]->poll(e);)
                    events[i].push_back(e);
            }
        }
    }
    // Everyone's first announcement is over and the channel is quiet.
    void settle() {
        run(110000);
        for (auto& e : events)
            e.clear();
        for (auto& r : air.radios)
            r.sent.clear();
        air.collisions = 0;
    }
    std::size_t count(std::size_t node, meshable::mesh::Node::EventKind kind,
                      std::uint32_t id) const {
        return static_cast<std::size_t>(
            std::count_if(events[node].begin(), events[node].end(),
                          [&](const auto& e) { return e.kind == kind && e.id == id; }));
    }
    std::vector<mt::Header> sent(std::size_t node, std::uint32_t id) const {
        std::vector<mt::Header> out;
        for (const auto& f : air.radios[node].sent)
            if (const auto h = mt::get_header(f.data()); h.id == id) out.push_back(h);
        return out;
    }
    std::size_t sent_by_all(std::uint32_t id) const {
        std::size_t n = 0;
        for (std::size_t i = 0; i < nodes.size(); ++i)
            n += sent(i, id).size();
        return n;
    }
    // Hands a frame to one node only, as heard from a device we do not run.
    void hand(std::size_t node, const std::vector<std::uint8_t>& frame, int snr = 7) {
        LoRaRadio::Frame f{};
        std::memcpy(f.data.data(), frame.data(), frame.size());
        f.size = frame.size();
        f.snr_db = static_cast<std::int8_t>(snr);
        air.radios[node].inbox.push_back(f);
    }
};

}  // namespace sim
