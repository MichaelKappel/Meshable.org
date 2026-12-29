#pragma once
// The invented town of the website's tests (backend/tests/map_town.js) as
// vector tiles, made here (v0.1.259): any tile of it, as a map service would send
// it, and whole maps of it for a card. No real place, no real data.
#include "meshable/map/archive.hpp"
#include "meshable/place/geo.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace town {

using Bytes = std::vector<std::uint8_t>;
inline constexpr double lat = 44.4321, lon = -89.1234;
inline constexpr meshable::places::Point middle{444321000, -891234000};

struct Tag {
    std::string key, text;
    int number{};
};
struct Dot {
    double x, y;
};
struct Thing {
    std::string layer;
    int kind;  // 1 points, 2 lines, 3 areas
    std::vector<Tag> tags;
    std::vector<std::vector<Dot>> parts;
};

inline void varint(Bytes& out, std::uint64_t v) {
    for (; v > 127; v >>= 7)
        out.push_back(static_cast<std::uint8_t>(v & 127) | 128);
    out.push_back(static_cast<std::uint8_t>(v));
}
inline void field(Bytes& out, unsigned id, const Bytes& body) {
    varint(out, id * 8 + 2);
    varint(out, body.size());
    out.insert(out.end(), body.begin(), body.end());
}
inline void field(Bytes& out, unsigned id, std::uint64_t v) {
    varint(out, id * 8);
    varint(out, v);
}
inline Bytes text(const std::string& s) {
    return Bytes(s.begin(), s.end());
}

// Everything in units of a tile at zoom 14 around the middle of the town.
inline std::vector<Thing> world() {
    std::vector<Thing> w;
    const auto line = [&w](const char* kind, std::vector<Dot> dots) {
        w.push_back({"transportation", 2, {{"class", kind}}, {std::move(dots)}});
    };
    const auto area = [&w](const char* layer, const char* kind, std::vector<Dot> dots) {
        w.push_back({layer, 3, {{"class", kind}}, {std::move(dots)}});
    };
    const auto point = [&w](const char* layer, const char* kind, const char* name, double x,
                            double y, int rank = 0) {
        std::vector<Tag> tags{{"class", kind}, {"name", name}};
        if (rank) tags.push_back({"rank", "", rank});
        w.push_back({layer, 1, std::move(tags), {{{x, y}}}});
    };
    std::vector<Dot> river;
    for (int i = 0; i < 41; ++i) {
        const double t = -4 + i * 0.2;
        river.push_back({t, 0.55 + 0.28 * std::sin(t * 1.7) + 0.08 * t});
    }
    area("landcover", "farmland", {{-9, -9}, {9, -9}, {9, 9}, {-9, 9}});
    area("landcover", "wood",
         {{-3.4, -2.2}, {-1.5, -2.6}, {-0.9, -1.4}, {-1.6, -0.8}, {-3.1, -0.9}});
    area("landcover", "wood", {{1.3, 1.3}, {2.9, 1.1}, {3.6, 2.3}, {2.2, 2.9}, {1.2, 2.2}});
    area("landuse", "residential",
         {{-1.25, -0.95}, {1.3, -1.0}, {1.5, 0.35}, {0.7, 0.6}, {-1.3, 0.35}});
    area("landuse", "industrial", {{1.4, -0.5}, {2.1, -0.5}, {2.1, 0.1}, {1.4, 0.1}});
    area("park", "public_park", {{-0.34, -0.42}, {0.02, -0.42}, {0.02, -0.16}, {-0.34, -0.16}});
    area("water", "lake",
         {{-2.6, 1.25}, {-1.9, 1.0}, {-1.1, 1.2}, {-0.95, 1.7}, {-1.6, 2.1}, {-2.4, 1.9}});
    {
        std::vector<Dot> banks;
        for (const auto& d : river)
            banks.push_back({d.x, d.y - 0.035});
        for (auto d = river.rbegin(); d != river.rend(); ++d)
            banks.push_back({d->x, d->y + 0.035});
        area("water", "river", banks);
    }
    w.push_back({"waterway",
                 2,
                 {{"class", "stream"}, {"name", "Mill Brook"}},
                 {{{-1.5, 1.05}, {-1.2, 0.6}, {-0.9, 0.2}}}});
    line("motorway", {{-6, -1.5}, {-2, -1.3}, {0.4, -1.45}, {3, -1.1}, {6, -1.4}});
    line("primary", {{0.05, -6}, {0.05, -1.4}, {0.1, -0.1}, {0.05, 0.6}, {0.3, 1.6}, {0.2, 6}});
    line("secondary", {{-6, 0.1}, {-1.4, -0.02}, {0.1, -0.1}, {1.4, -0.18}, {6, -0.4}});
    line("tertiary", {{-0.9, -1.35}, {-0.86, -0.05}, {-0.95, 0.9}, {-1.8, 2.4}});
    line("track", {{-2.9, -0.95}, {-2.4, -1.6}, {-1.7, -2.4}});
    line("path", {{-0.34, -0.42}, {-0.2, -0.3}, {0.02, -0.16}});
    line("path", {{1.3, 1.4}, {1.9, 1.8}, {2.5, 1.9}, {3.3, 2.4}});
    line("rail", {{-6, -0.75}, {-1.2, -0.62}, {1.2, -0.7}, {2.4, -0.3}, {6, 0.3}});
    w.push_back({"boundary", 2, {{"admin_level", "", 4}}, {{{-6, 2.6}, {6, 2.4}}}});
    point("place", "town", "Ferrybank", 0.02, -0.28, 6);
    point("place", "village", "Oakhollow", -2.9, -0.4, 9);
    point("place", "suburb", "Mill End", -0.85, 0.3);
    point("place", "suburb", "Station Hill", 0.75, -0.75);
    point("water_name", "lake", "Heron Lake", -1.75, 1.6);
    for (int i = -7; i <= 8; ++i) {
        const double at = i * 0.155;
        if (std::abs(at) > 0.06) line("minor", {{at, -0.92}, {at + 0.01, 0.32}});
        if (i > -6 && i < 2) line("minor", {{-1.15, at}, {1.25, at - 0.06}});
        for (int k = -5; k < 2; ++k)
            for (const auto& [dx, dy] :
                 {Dot{0.03, 0.03}, Dot{0.085, 0.03}, Dot{0.03, 0.095}, Dot{0.1, 0.1}}) {
                const double x = at + dx, y = k * 0.155 + dy;
                if (x > -0.4 && x < 0.05 && y > -0.45 && y < -0.13) continue;
                area("building", "",
                     {{x, y}, {x + 0.032, y}, {x + 0.032, y + 0.024}, {x, y + 0.024}});
            }
    }
    const auto street = [&w](const char* name, std::vector<Dot> dots) {
        w.push_back(
            {"transportation_name", 2, {{"class", "minor"}, {"name", name}}, {std::move(dots)}});
    };
    street("Main Street", {{-0.8, -0.05}, {0.1, -0.1}, {1.2, -0.17}});
    street("River Road", {{0.05, 0.1}, {0.05, 0.6}});
    street("Station Road", {{-0.86, -1.2}, {-0.86, -0.4}});
    street("Orchard Lane", {{0.31, -0.9}, {0.32, 0.2}});
    return w;
}
inline const std::vector<Thing>& plain_world() {
    static const auto w = world();
    return w;
}
// The same with what is only asked for on a device: numbers of roads, and places
// where there is help.
inline const std::vector<Thing>& full_world() {
    static const auto w = [] {
        auto all = world();
        all.push_back({"transportation_name",
                       2,
                       {{"class", "motorway"}, {"ref", "39"}},
                       {{{-6, -1.5}, {-2, -1.3}, {0.4, -1.45}, {3, -1.1}, {6, -1.4}}}});
        all.push_back(
            {"transportation_name",
             2,
             {{"class", "primary"}, {"ref", "10"}, {"name", "Portage Avenue"}},
             {{{0.05, -6}, {0.05, -1.4}, {0.1, -0.1}, {0.05, 0.6}, {0.3, 1.6}, {0.2, 6}}}});
        const auto street = [&all](const char* name, double x0, double y0, double x1, double y1) {
            all.push_back({"transportation_name",
                           2,
                           {{"class", "minor"}, {"name", name}},
                           {{{x0, y0}, {x1, y1}}}});
        };
        // The streets of the grid, by where they lie.
        const char* across[] = {"Church Street", "School Street", "Elm Street", "Oak Street",
                                "Station Road",  "Maple Street",  "Mill Street"};
        const char* up[] = {"First Avenue", "Second Avenue", "Third Avenue",  "Fourth Avenue",
                            "Fifth Avenue", "Sixth Avenue",  "Seventh Avenue"};
        for (int i = 0; i < 7; ++i) {
            const double at = (i - 5) * 0.155;
            street(across[i], -1.15, at, 1.25, at - 0.06);
            if (i != 1) street(up[i], (i + 1) * 0.155, -0.92, (i + 1) * 0.155 + 0.01, 0.32);
        }
        const auto poi = [&all](const char* kind, const char* sub, const char* name, double x,
                                double y) {
            all.push_back(
                {"poi", 1, {{"class", kind}, {"subclass", sub}, {"name", name}}, {{{x, y}}}});
        };
        poi("hospital", "hospital", "Hospital", 0.52, -0.5);
        poi("railway", "station", "Ferrybank", 0.6, -0.68);
        poi("fuel", "fuel", "Fuel", -0.62, -0.02);
        poi("campsite", "camp_site", "Lakeside Camp", -1.05, 1.35);
        poi("restaurant", "restaurant", "Never on the map", 0.3, 0.02);
        return all;
    }();
    return w;
}

// One tile of it, not packed; empty when nothing is there.
inline Bytes tile(unsigned z, std::uint32_t tx, std::uint32_t ty,
                  const std::vector<Thing>& world = plain_world()) {
    constexpr double wide = 4096, pi = 3.14159265358979323846;
    const double s = std::sin(lat * pi / 180), cx = (lon + 180) / 360,
                 cy = 0.5 - std::log((1 + s) / (1 - s)) / (4 * pi), unit = 1.0 / 16384,
                 n = static_cast<double>(1u << z);
    struct Layer {
        std::string name;
        std::vector<std::string> keys;
        std::vector<std::pair<std::string, int>> values;
        Bytes features;
    };
    std::vector<Layer> layers;
    for (const auto& t : world) {
        if (t.layer == "building" && z < 13) continue;
        Bytes geometry;
        long px = 0, py = 0;
        bool near = false;
        for (const auto& part : t.parts) {
            std::vector<std::pair<long, long>> dots;
            long low_x = 1L << 40, low_y = low_x, high_x = -low_x, high_y = high_x;
            for (const auto& d : part) {
                const long x = static_cast<long>(
                               std::floor(((cx + d.x * unit) * n - tx) * wide + 0.5)),
                           y = static_cast<long>(
                               std::floor(((cy + d.y * unit) * n - ty) * wide + 0.5));
                dots.emplace_back(x, y);
                low_x = std::min(low_x, x);
                high_x = std::max(high_x, x);
                low_y = std::min(low_y, y);
                high_y = std::max(high_y, y);
            }
            near = near || (high_x > -200 && low_x < 4296 && high_y > -200 && low_y < 4296);
            const auto zig = [](long v) {
                return static_cast<std::uint64_t>(v < 0 ? -v * 2 - 1 : v * 2);
            };
            for (std::size_t i = 0; i < dots.size(); ++i) {
                if (i == 0) varint(geometry, 9);
                if (i == 1) varint(geometry, (dots.size() - 1) * 8 + 2);
                varint(geometry, zig(dots[i].first - px));
                varint(geometry, zig(dots[i].second - py));
                px = dots[i].first;
                py = dots[i].second;
            }
            if (t.kind == 3) varint(geometry, 15);
        }
        if (!near) continue;
        auto l = std::find_if(layers.begin(), layers.end(),
                              [&t](const Layer& a) { return a.name == t.layer; });
        if (l == layers.end()) l = layers.insert(layers.end(), Layer{t.layer, {}, {}, {}});
        Bytes tags;
        for (const auto& tag : t.tags) {
            auto k = std::find(l->keys.begin(), l->keys.end(), tag.key);
            if (k == l->keys.end()) k = l->keys.insert(k, tag.key);
            const std::pair<std::string, int> value{tag.text, tag.number};
            auto v = std::find(l->values.begin(), l->values.end(), value);
            if (v == l->values.end()) v = l->values.insert(v, value);
            varint(tags, static_cast<std::uint64_t>(k - l->keys.begin()));
            varint(tags, static_cast<std::uint64_t>(v - l->values.begin()));
        }
        Bytes feature;
        field(feature, 2, tags);
        field(feature, 3, static_cast<std::uint64_t>(t.kind));
        field(feature, 4, geometry);
        field(l->features, 2, feature);
    }
    Bytes out;
    for (const auto& l : layers) {
        Bytes body;
        field(body, 1, text(l.name));
        body.insert(body.end(), l.features.begin(), l.features.end());
        for (const auto& k : l.keys)
            field(body, 3, text(k));
        for (const auto& [words, number] : l.values) {
            Bytes v;
            if (number)
                field(v, 5, static_cast<std::uint64_t>(number));
            else
                field(v, 1, text(words));
            field(body, 4, v);
        }
        field(body, 5, std::uint64_t{4096});
        field(body, 15, std::uint64_t{2});
        field(out, 3, body);
    }
    return out;
}

// Packed as gzip, in the plainest way there is: stored.
inline Bytes gzip(const Bytes& in) {
    Bytes out{0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 255};
    std::size_t at = 0;
    do {
        const auto n = std::min<std::size_t>(in.size() - at, 65535);
        out.push_back(at + n == in.size());
        for (const auto v : {n, n ^ 65535}) {
            out.push_back(static_cast<std::uint8_t>(v));
            out.push_back(static_cast<std::uint8_t>(v >> 8));
        }
        out.insert(out.end(), in.begin() + static_cast<std::ptrdiff_t>(at),
                   in.begin() + static_cast<std::ptrdiff_t>(at + n));
        at += n;
    } while (at < in.size());
    std::uint32_t crc = 0xffffffffu;
    for (const auto b : in) {
        crc ^= b;
        for (int i = 0; i < 8; ++i)
            crc = crc & 1 ? 0xedb88320u ^ crc >> 1 : crc >> 1;
    }
    for (const auto v : {~crc, static_cast<std::uint32_t>(in.size())})
        for (int i = 0; i < 4; ++i)
            out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
    return out;
}

// A PMTiles file of these tiles, by its number on the curve; `kind`: 1 for
// street data, 2 for PNG.
struct Box {
    double west, south, east, north;
};
inline Bytes archive(const std::map<std::uint64_t, Bytes>& tiles, unsigned least, unsigned most,
                     const Box& box, unsigned kind = 1, unsigned packed = 2) {
    Bytes directory;
    varint(directory, tiles.size());
    std::uint64_t last = 0;
    for (const auto& t : tiles) {
        varint(directory, t.first - last);
        last = t.first;
    }
    for (std::size_t i = 0; i < tiles.size(); ++i)
        varint(directory, 1);
    for (const auto& t : tiles)
        varint(directory, t.second.size());
    for (std::size_t i = 0; i < tiles.size(); ++i)
        varint(directory, i ? 0 : 1);
    const Bytes about = text("{\"vector_layers\":[]}");
    Bytes out(127);
    std::copy_n("PMTiles\3", 8, out.begin());
    std::size_t data = 0;
    for (const auto& t : tiles)
        data += t.second.size();
    const auto put = [&out](std::size_t at, std::uint64_t v, unsigned bytes) {
        for (unsigned i = 0; i < bytes; ++i)
            out[at + i] = static_cast<std::uint8_t>(v >> (8 * i));
    };
    const std::uint64_t from = 127 + directory.size() + about.size();
    const std::uint64_t numbers[] = {
        127,  directory.size(), 127 + directory.size(), about.size(), from, 0, from,
        data, tiles.size(),     tiles.size(),           tiles.size()};
    for (std::size_t i = 0; i < 11; ++i)
        put(8 + 8 * i, numbers[i], 8);
    out[96] = 1;
    out[97] = 1;
    out[98] = static_cast<std::uint8_t>(packed);
    out[99] = static_cast<std::uint8_t>(kind);
    out[100] = static_cast<std::uint8_t>(least);
    out[101] = static_cast<std::uint8_t>(most);
    std::size_t at = 102;
    for (const double v : {box.west, box.south, box.east, box.north}) {
        put(at, static_cast<std::uint32_t>(static_cast<std::int32_t>(std::lround(v * 1e7))), 4);
        at += 4;
    }
    out.insert(out.end(), directory.begin(), directory.end());
    out.insert(out.end(), about.begin(), about.end());
    for (const auto& t : tiles)
        out.insert(out.end(), t.second.begin(), t.second.end());
    return out;
}
// The town as a map of street data, `km` around its middle, steps 8 to 14.
inline Bytes streets(double km = 12, unsigned least = 8,
                     const std::vector<Thing>& world = full_world()) {
    constexpr double pi = 3.14159265358979323846;
    const double up = km / 2 / 111.32, side = up / std::cos(lat * pi / 180);
    const Box box{lon - side, lat - up, lon + side, lat + up};
    const auto x_of = [](double l) { return (l + 180) / 360; };
    const auto y_of = [](double l) {
        const double s = std::sin(l * pi / 180);
        return 0.5 - std::log((1 + s) / (1 - s)) / (4 * pi);
    };
    std::map<std::uint64_t, Bytes> tiles;
    for (unsigned z = least; z <= 14; ++z) {
        const double n = 1u << z;
        for (auto y = static_cast<std::uint32_t>(y_of(box.north) * n);
             y <= static_cast<std::uint32_t>(y_of(box.south) * n); ++y)
            for (auto x = static_cast<std::uint32_t>(x_of(box.west) * n);
                 x <= static_cast<std::uint32_t>(x_of(box.east) * n); ++x) {
                const auto t = tile(z, x, y, world);
                if (!t.empty()) tiles[meshable::map::tile_number(z, x, y)] = gzip(t);
            }
    }
    return archive(tiles, least, 14, box);
}

}  // namespace town
