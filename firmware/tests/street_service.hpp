#pragma once
// The map service of host tests (v0.1.259): says where its tiles are and gives
// them, one answer after the other on the same connection, in every way a real
// one may: packed or not, in chunks, closing now and then, busy, or strange.
#include "lanes_sim.hpp"
#include "street_town.hpp"
#include <functional>
#include <set>
#include <tuple>

namespace sim {

struct StreetService {
    using Tile = std::tuple<unsigned, std::uint32_t, std::uint32_t>;
    LaneAir air;
    std::function<town::Bytes(unsigned, std::uint32_t, std::uint32_t)> tile =
        [](unsigned z, std::uint32_t x, std::uint32_t y) {
            return town::tile(z, x, y, town::full_world());
        };
    std::string facts =
        "{\"tilejson\":\"3.0.0\",\"name\":\"any\",\"tiles\":[\"https:\\/\\/"
        "tiles.openfreemap.org\\/planet\\/20261217_x_pt\\/{z}\\/{x}\\/{y}.pbf\"],"
        "\"minzoom\":0,\"maxzoom\":14}";
    std::string path = "/planet/20261217_x_pt/";
    // As the real one, whose front unpacks for those who do not say that they can.
    bool packed{true}, chunked{}, old{};
    bool facts_packed{};
    unsigned swollen{};         // tiles that had to be unpacked for whoever asked
    unsigned per_connection{};  // answers until it closes, 0: never
    unsigned busy{};            // this many answers say "later"
    std::string later =
        "HTTP/1.1 503 Service Unavailable\r\nRetry-After: 7\r\n"
        "Content-Length: 5\r\n\r\nlater";
    int nothing{200};                       // how it says that there is nothing
    std::map<Tile, std::string> instead{};  // whole answers of another kind

    std::vector<Tile> asked{};
    std::set<std::string> agents{};
    unsigned facts_asked{}, strange{}, most_at_once{}, connections{};
    std::array<unsigned, meshable::map::Lanes::most> served{};

    static void say(LaneAir::Wire& w, const std::string& text) {
        w.to[1].insert(w.to[1].end(), text.begin(), text.end());
    }
    void body(LaneAir::Wire& w, const std::string& head, const town::Bytes& b) {
        std::string all = (old ? "HTTP/1.0 200 OK\r\n" : "HTTP/1.1 200 OK\r\n") + head;
        const std::string data(b.begin(), b.end());
        if (!chunked) {
            say(w, all + "Content-Length: " + std::to_string(b.size()) + "\r\n\r\n" + data);
            return;
        }
        all += "transfer-encoding: chunked\r\n\r\n";
        for (std::size_t at = 0; at < data.size();) {
            const auto n = std::min<std::size_t>(data.size() - at, 1 + air.dice() % 700);
            char size[24];
            std::snprintf(size, sizeof size, "%zX%s\r\n", n, air.dice() % 2 ? "" : ";any=1");
            all += size + data.substr(at, n) + "\r\n";
            at += n;
        }
        say(w, all + "0\r\n" + (air.dice() % 2 ? "" : "X-Trailer: 1\r\n") + "\r\n");
    }
    void step() {
        unsigned now = 0;
        for (std::size_t i = 0; i < air.wires.size(); ++i) {
            auto& w = air.wires[i];
            if (w.used && !w.gone && (w.broken || w.left[1])) air.close(w, 0);  // they are gone
            if (!w.used || w.gone) {
                served[i] = 0;
                continue;
            }
            const std::string in(w.to[0].begin(), w.to[0].end());
            const auto end = in.find("\r\n\r\n");
            if (end == in.npos) continue;
            now += 1;
            if (in.size() != end + 4) ++strange;  // a second question before the answer
            w.to[0].clear();
            connections += served[i] == 0;
            ++served[i];
            const auto line = [&in](const std::string& name) -> std::string {
                const auto at = in.find("\r\n" + name + ": ");
                if (at == in.npos) return "";
                const auto from = at + name.size() + 4;
                return in.substr(from, in.find("\r\n", from) - from);
            };
            agents.insert(line("User-Agent"));
            strange += line("Host") != "tiles.openfreemap.org";
            const bool unpacks = line("Accept-Encoding") == "gzip";
            unsigned z = 0;
            unsigned long x = 0, y = 0;
            char rest[24]{};
            if (busy) {
                --busy;
                say(w, later);
            } else if (in.rfind("GET /planet HTTP/1.1\r\n", 0) == 0) {
                ++facts_asked;
                strange += unpacks;  // it reads them as they are
                body(w, "Content-Type: application/json\r\n",
                     facts_packed ? town::gzip(town::text(facts)) : town::text(facts));
            } else if (in.rfind("GET " + path, 0) == 0 &&
                       std::sscanf(in.c_str() + 4 + path.size(), "%u/%lu/%lu.pbf %8s", &z, &x, &y,
                                   rest) == 4 &&
                       std::string(rest) == "HTTP/1.1") {
                const Tile t{z, static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y)};
                asked.push_back(t);
                if (const auto other = instead.find(t); other != instead.end()) {
                    say(w, other->second);
                } else {
                    const auto raw = tile(z, std::get<1>(t), std::get<2>(t));
                    swollen += packed && !unpacks;
                    if (!raw.empty())
                        body(w, "Content-Encoding: gzip\r\n",
                             packed && unpacks ? town::gzip(raw) : raw);
                    else if (nothing == 200)
                        body(w, "", {});
                    else
                        say(w, "HTTP/1.1 " + std::to_string(nothing) +
                                   " Any\r\nContent-Length: 0\r\n\r\n");
                }
            } else {
                ++strange;
                say(w, "HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\n\r\n");
            }
            if (old || (per_connection && served[i] >= per_connection)) {
                air.close(w, 0);
                served[i] = 0;
            }
        }
        most_at_once = std::max(most_at_once, now);
    }
};

}  // namespace sim
