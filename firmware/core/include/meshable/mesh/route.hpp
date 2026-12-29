#pragma once
// The way a Meshtastic packet took: meshtastic.RouteDiscovery, the payload of
// a trace route (v0.1.250). Every device that passes a trace on adds its node
// number and how well it heard the one before it; the one asked sends the
// list back, and the way back is written down the same way. Rules from stock
// 2.8.4 (566e23b, modules/TraceRouteModule.cpp); facts only, no code copied.
#include "meshable/base/bytes.hpp"
#include "meshtastic.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace meshable::mesh::meshtastic {

inline constexpr std::uint32_t port_traceroute = 70;
inline constexpr std::size_t way_max = 8;            // nodes and signals each way, as in stock
inline constexpr std::int8_t signal_unknown = -128;  // a device that did not write itself down
inline constexpr std::uint32_t node_unknown = broadcast;
// Two node lists and two signal lists at their longest.
inline constexpr std::size_t route_bytes_max = 2 * (2 + 4 * way_max) + 2 * (2 + 10 * way_max);

// One direction. Signal i is what node i heard, in quarter dB; the last one,
// after the last node, is what the end of the way heard.
struct Way {
    std::array<std::uint32_t, way_max> node{};
    std::array<std::int8_t, way_max> signal{};
    std::uint8_t nodes{}, signals{};

    // One step further, heard with `snr_db`. `passed` is how many devices the
    // header says have passed it on (-1: not known): those that did not write
    // themselves down get a place as unknown. `me` 0: the end of the way.
    void step(int passed, int snr_db, std::uint32_t me) noexcept {
        while (passed > nodes && nodes < way_max)
            node[nodes++] = node_unknown;
        while (passed >= 0 && nodes > signals)  // signals <= way_max, as nodes is
            signal[signals++] = signal_unknown;
        if (signals < way_max)
            signal[signals++] = static_cast<std::int8_t>(std::clamp(snr_db * 4, -127, 127));
        if (me && nodes < way_max) node[nodes++] = me;
    }
    // What stop i heard: a node on the way, or its end (i == nodes).
    std::int8_t heard(std::size_t i) const noexcept {
        return i < signals ? signal[i] : signal_unknown;
    }
};
struct Route {
    Way there{}, back{};
};

inline std::size_t encode_route(const Route& r, std::uint8_t* out, std::size_t cap) noexcept {
    ProtoWriter w(out, cap);
    const auto way = [&](const Way& y, unsigned field) {
        std::uint8_t b[10 * way_max];
        if (y.nodes) {
            for (std::size_t i = 0; i < y.nodes; ++i)
                base::put_little32(b + 4 * i, y.node[i]);
            w.field_bytes(field, b, std::size_t{4} * y.nodes);
        }
        if (y.signals) {
            ProtoWriter s(b, sizeof b);  // int32: ten bytes when negative
            for (std::size_t i = 0; i < y.signals; ++i)
                s.varint(static_cast<std::uint64_t>(std::int64_t{y.signal[i]}));
            w.field_bytes(field + 1, b, s.size());
        }
    };
    way(r.there, 1);
    way(r.back, 3);
    return w.ok() ? w.size() : 0;
}

// Empty for malformed input and for lists longer than stock's.
inline std::optional<Route> decode_route(const std::uint8_t* in, std::size_t n) noexcept {
    Route r{};
    if (!n) return r;
    if (!in) return std::nullopt;
    ProtoReader p(in, n);
    unsigned field = 0, wire = 0;
    const auto node = [](Way& y, ProtoReader& q) {
        return y.nodes < way_max && q.fixed32(y.node[y.nodes]) && ++y.nodes;
    };
    const auto signal = [](Way& y, ProtoReader& q) {
        std::uint64_t v = 0;
        if (y.signals == way_max || !q.varint(v)) return false;
        const auto s = static_cast<std::int64_t>(v);
        if (s < -128 || s > 127) return false;
        y.signal[y.signals++] = static_cast<std::int8_t>(s);
        return true;
    };
    while (p.next(field, wire)) {
        if (field < 1 || field > 4) {
            if (!p.skip(wire)) break;
            continue;
        }
        Way& y = field < 3 ? r.there : r.back;
        const bool nodes = field % 2 == 1;
        if (wire == 2) {  // packed
            const std::uint8_t* d = nullptr;
            std::size_t size = 0;
            if (!p.bytes(d, size)) break;
            ProtoReader q(d, size);
            while (q.position() < size)
                if (!(nodes ? node(y, q) : signal(y, q))) return std::nullopt;
        } else if (wire != (nodes ? 5u : 0u) || !(nodes ? node(y, p) : signal(y, p))) {
            return std::nullopt;
        }
    }
    if (p.bad()) return std::nullopt;
    return r;
}

}  // namespace meshable::mesh::meshtastic
