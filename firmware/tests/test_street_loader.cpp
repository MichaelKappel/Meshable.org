// Fetching the streets around a place (v0.1.259): what a web server says, in
// every shape and broken anywhere; which tiles belong to a place; and whole
// downloads from a simulated service into a file that is then drawn, within the
// service's terms, in spite of breaks, and without leaving anything behind.
#include "check.hpp"
#include "map_card.hpp"
#include "meshable/map/share.hpp"
#include "meshable/map/street_loader.hpp"
#include "street_service.hpp"
#include <memory>

using namespace meshable;
using namespace meshable::map;
using town::Bytes;

namespace {
constexpr const char* agent = "Meshable/1.2.3 (+https://meshable.org)";

// ---- what a server says --------------------------------------------------------------
struct Heard {
    Answer answer;
    std::string body;
    std::size_t taken{};
};
Heard hear(const std::string& text, std::size_t step) {
    Heard h;
    h.answer.begin();
    for (std::size_t at = 0; at < text.size();) {
        const auto n = std::min(step, text.size() - at);
        const auto took = h.answer.take(
            text.data() + at, n, [&h](const char* d, std::size_t k) { h.body.append(d, k); });
        h.taken += took;
        at += took;
        if (took < n || h.answer.whole() || h.answer.at() == Answer::At::bad) break;
    }
    return h;
}
void answers() {
    const std::string plain =
        "HTTP/1.1 200 OK\r\nServer: any\r\nCONTENT-LENGTH: 11\r\nX-Long: " + std::string(900, 'x') +
        "\r\n\r\nhello world";
    const std::string chunks =
        "HTTP/1.1 200 OK\r\nTransfer-Encoding: gzip, Chunked\r\nContent-Length: 3\r\n\r\n"
        "5\r\nhello\r\n1;name=x\r\n \r\n005\r\nworld\r\n0\r\nMore: 1\r\n\r\n";
    for (std::size_t step = 1; step < 60; ++step)
        for (const auto& t : {plain, chunks}) {
            // The next answer begins right behind this one.
            const auto h = hear(t + "HTTP/1.1 404 No", step);
            CHECK(h.answer.whole() && h.answer.status() == 200 && h.body == "hello world");
            CHECK(h.taken == t.size() && !h.answer.last());
        }
    // Cut off anywhere it is not whole.
    for (const auto& t : {plain, chunks})
        for (std::size_t n = 0; n < t.size(); ++n)
            CHECK(!hear(t.substr(0, n), 7).answer.whole());
    const auto status = [](const char* text) { return hear(text, 100).answer; };
    CHECK(status("HTTP/1.0 200 OK\r\nContent-Length: 0\r\n\r\n").last());
    CHECK(!status("HTTP/1.0 200 OK\r\nConnection: Keep-Alive\r\nContent-Length: 0\r\n\r\n").last());
    CHECK(status("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: 0\r\n\r\n").last());
    const auto later =
        status("HTTP/1.1 429 Slow\r\nRetry-After:  12 \r\nContent-Length: 0\r\n\r\n");
    CHECK(later.whole() && later.status() == 429 && later.wait() == 12);
    CHECK(status("HTTP/1.1 204 No Content\r\n\r\n").whole());
    CHECK(status("HTTP/1.1 304 Same\r\nContent-Length: 50\r\n\r\n").whole());
    CHECK(status("HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n")
              .status() == 200);
    for (const char* bad :
         {"HTTP/2 200\r\n", "hello\r\n\r\n", "HTTP/1.1 999 X\r\n", "HTTP/1.1 20\r\n", "\r\n",
          "HTTP/1.1 200 OK\r\n\r\n", "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nzz\r\n",
          "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\nabc\r\n",
          "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nfffffffff\r\n"})
        CHECK(status(bad).at() == Answer::At::bad);
    std::mt19937 rng(4);
    for (int i = 0; i < 20000; ++i) {
        auto t = i % 2 ? plain : chunks;
        for (auto k = 1 + rng() % 4; k; --k)
            t[rng() % t.size()] = static_cast<char>(rng());
        const auto h = hear(t, 1 + rng() % 40);
        CHECK(h.taken <= t.size() && h.body.size() <= t.size());
    }
}

// ---- which tiles ---------------------------------------------------------------------------
void around_a_place() {
    const StreetArea a{town::middle};
    CHECK(a.range(12).size() == 9 && a.range(13).size() == 36 && a.range(14).size() == 144);
    CHECK(a.size() <= StreetArea::tiles_max && a.size() > 195);
    places::Point low{}, high{};
    a.corners(low, high);
    const double tall = places::distance(low, {high.lat, low.lon}),
                 wide = places::distance({town::middle.lat, low.lon}, {town::middle.lat, high.lon});
    CHECK(tall > 19000 && tall < 23000 && wide > 19000 && wide < 23000);
    CHECK(a.covers(town::middle, 6000) && !a.covers(town::middle, 12000));
    CHECK(!a.covers(places::moved(town::middle, 0, 30000), 0));
    // Everybody in the same middle square gets the same, so a map tells no more.
    const auto v12 = view_of(town::middle, 12);
    const StreetArea m{point_of({12, v12.x / 256 * 256 + 128, v12.y / 256 * 256 + 128})};
    CHECK(a.same(m) &&
          a.same(StreetArea{point_of({12, v12.x / 256 * 256 + 3, v12.y / 256 * 256 + 250})}));
    CHECK(!a.same(StreetArea{places::moved(town::middle, 8000, 0)}));
    // The whole world, its edges, too: each place in its own square, all tiles there.
    std::mt19937 rng(8);
    for (int i = 0; i < 20000; ++i) {
        const places::Point p{static_cast<std::int32_t>(rng() % 1700000000u) - 850000000,
                              static_cast<std::int32_t>(rng() % 3600000000u - 1800000000u)};
        if (!p.valid()) continue;
        const StreetArea x{p};
        CHECK(x.size() <= StreetArea::tiles_max && x.size() > 60 && x.covers(p, 0));
        std::size_t n = 0;
        for (unsigned z = StreetArea::least; z <= StreetArea::most; ++z) {
            const auto r = x.range(z);
            const auto v = view_of(p, z);
            CHECK(r.left <= r.right && r.top <= r.bottom && r.right < 1u << z &&
                  r.bottom < 1u << z);
            CHECK(r.left <= static_cast<unsigned>(v.x >> 8) &&
                  r.right >= static_cast<unsigned>(v.x >> 8) &&
                  r.top <= static_cast<unsigned>(v.y >> 8) &&
                  r.bottom >= static_cast<unsigned>(v.y >> 8));
            n += r.size();
        }
        CHECK(n == x.size());
    }
}

// ---- downloads ------------------------------------------------------------------------------
struct Device {
    sim::StreetService service;
    sim::Getter lanes{service.air};
    sim::MapCard card;
    StreetLoader loader;
    std::uint64_t now{5000};
    unsigned jobs{};
    Device() {
        service.air.room = 1u << 20;
        loader.card_in();
    }
    void step(std::uint64_t ms = 20) {
        now += ms;
        service.step();
        if (loader.take(now)) {
            ++jobs;
            loader.work(card);
            loader.done();
        }
        CHECK(card.closed());
    }
    void run(unsigned most = 20000, std::uint64_t ms = 20) {
        using P = StreetLoader::Phase;
        while (most-- && loader.report().phase != P::done && loader.report().phase != P::failed)
            step(ms);
    }
    void load(std::initializer_list<places::Point> places) {
        loader.load(lanes, places.begin(), places.size(), agent);
    }
    bool ok() const { return loader.report().phase == StreetLoader::Phase::done; }
    Trouble trouble() const {
        return loader.report().phase == StreetLoader::Phase::failed ? loader.report().trouble
                                                                    : Trouble::none;
    }
};
const std::string ferrybank = "MESHABLE/MAPS/Ferrybank.pmtiles";

// Every tile of the place is in the file, as the service has it.
unsigned whole(sim::MapCard& card, const std::string& path, places::Point p,
               const sim::StreetService& service) {
    Archive a;
    if (!card.open(path.c_str()) || !a.begin(card) || a.about().kind != Archive::Kind::streets)
        return 0;
    unsigned n = 0, wrong = 0;
    const StreetArea area{p};
    for (unsigned z = StreetArea::least; z <= StreetArea::most; ++z) {
        const auto r = area.range(z);
        for (auto y = r.top; y <= r.bottom; ++y)
            for (auto x = r.left; x <= r.right; ++x) {
                const auto raw = service.tile(z, x, y);
                Archive::Tile at{};
                const bool there = a.find(card, z, x, y, at);
                if (there == raw.empty()) {
                    ++wrong;
                    continue;
                }
                if (!there) continue;
                Bytes packed(at.size), out(raw.size());
                wrong += !card.read(at.at, packed.data(), packed.size()) ||
                         Inflate::gzip_size(packed.data(), packed.size()) != raw.size() ||
                         Inflate::gzip(packed.data(), packed.size(), out.data(), out.size()) !=
                             raw.size() ||
                         out != raw;
                ++n;
            }
        // Nothing beside it.
        Archive::Tile at{};
        wrong += z > 12 && a.find(card, z, r.right + 1, r.top, at);
    }
    card.close();
    CHECK(wrong == 0);
    return wrong ? 0 : n;
}

void one_place() {
    Device d;
    CHECK(!d.loader.active() && !d.loader.take(1));
    d.load({town::middle});
    CHECK(d.loader.active() && d.loader.report().phase == StreetLoader::Phase::waiting);
    d.run();
    REQUIRE(d.ok());
    const auto& r = d.loader.report();
    CHECK(!std::strcmp(r.name.data(), "Ferrybank") && r.maps == 1 && !r.more);
    CHECK(r.at == r.of && r.of == StreetArea{town::middle}.size() && r.bytes > 20000);
    CHECK(d.loader.take_change() && !d.loader.take_change());
    CHECK(d.card.files.size() == 1 && whole(d.card, ferrybank, town::middle, d.service) > 30);
    // Within the terms: told who asks, one after the other, each tile once, over
    // one connection.
    const auto& s = d.service;
    CHECK(s.strange == 0 && s.swollen == 0 && s.agents == std::set<std::string>{agent} &&
          s.most_at_once == 1);
    CHECK(s.facts_asked == 1 && s.asked.size() == r.of && s.connections == 1 && d.lanes.dials == 1);
    CHECK(std::set<sim::StreetService::Tile>(s.asked.begin(), s.asked.end()).size() == r.of);
    // Nothing more is asked afterwards.
    const auto asked = s.asked.size();
    for (int i = 0; i < 100; ++i)
        d.step(1000);
    CHECK(s.asked.size() == asked && s.facts_asked == 1);
    // And it can be looked at.
    static Viewer w;
    w.open(320, 208);
    w.card_in();
    w.show(view_of(town::middle, 15));
    for (int i = 0; i < 60 && w.take(); ++i) {
        w.work(d.card);
        w.done();
    }
    REQUIRE(w.base() && !w.working());
    CHECK(w.streets_at(town::middle, 5000));
    CHECK(std::count(w.base(), w.base() + 320 * 208, dark_streets.building) > 500);
    w.card_out();
    w.close();
}

// However the answers come, the file has the same tiles.
void every_way() {
    struct Way {
        const char* name;
        std::function<void(Device&)> set;
    };
    for (const auto& way : std::initializer_list<Way>{
             {"not packed", [](Device& d) { d.service.packed = false; }},
             {"chunks", [](Device& d) { d.service.chunked = true; }},
             {"small pieces",
              [](Device& d) {
                  d.service.air.largest = 37;
                  d.service.packed = false;
              }},
             {"closes now and then", [](Device& d) { d.service.per_connection = 7; }},
             {"closes each time", [](Device& d) { d.service.old = true; }},
             {"nothing is 404", [](Device& d) { d.service.nothing = 404; }},
             {"nothing is 204", [](Device& d) { d.service.nothing = 204; }},
             {"packed facts", [](Device& d) { d.service.facts_packed = true; }},
             {"busy at first", [](Device& d) { d.service.busy = 3; }},
         }) {
        Device d;
        way.set(d);
        d.load({town::middle});
        d.run(40000, 100);
        CHECK(d.ok());
        if (!d.ok()) std::printf("  %s: %d\n", way.name, static_cast<int>(d.trouble()));
        CHECK(whole(d.card, ferrybank, town::middle, d.service) > 30 && d.service.strange == 0);
    }
    // The line breaks again and again.
    Device d;
    d.service.packed = false;
    d.service.air.cut_after = 2000;  // of what is asked
    d.load({town::middle});
    for (int i = 0; i < 40000 && !d.ok() && d.trouble() == Trouble::none; ++i) {
        d.step(100);
        if (d.service.air.cut_after < 0 && i % 25 == 0) d.service.air.cut_after = 4000;
    }
    CHECK(d.ok() && d.service.connections > 2);
    CHECK(whole(d.card, ferrybank, town::middle, d.service) > 30);
}

void refused() {
    const auto after = [](std::function<void(Device&)> set, std::uint64_t ms = 200) {
        Device d;
        set(d);
        d.load({town::middle});
        d.run(5000, ms);
        CHECK(d.card.files.empty() && !d.card.writing() && !d.loader.take_change());
        const auto asked = d.service.asked.size() + d.service.facts_asked;
        for (int i = 0; i < 50; ++i)
            d.step(5000);
        CHECK(d.service.asked.size() + d.service.facts_asked == asked);
        return d.trouble();
    };
    const auto facts = [&](const char* text) {
        return after([text](Device& d) { d.service.facts = text; });
    };
    CHECK(facts("") == Trouble::refused && facts("{}") == Trouble::refused);
    for (const char* way :
         {"https://elsewhere.org/{z}/{x}/{y}.pbf", "http://tiles.openfreemap.org/{z}/{x}/{y}",
          "https://tiles.openfreemap.org.evil.org/{z}/{x}/{y}.pbf", "https://tiles.openfreemap.org",
          "https://tiles.openfreemap.org/{z}/{x}.pbf",
          "https://tiles.openfreemap.org/{z}/{x}/{y}/{q}",
          "https://tiles.openfreemap.org/{z}/{x}/{y} HTTP/1.1",
          "https://tiles.openfreemap.org/{z}/{x}/{y}\r\nX: 1",
          "https://tiles.openfreemap.org/{z}/{x}/{y"})
        CHECK(facts((std::string("{\"tiles\":[\"") + way + "\"]}").c_str()) == Trouble::refused);
    CHECK(facts(("{\"tiles\":[\"https://tiles.openfreemap.org/" + std::string(200, 'a') +
                 "/{z}/{x}/{y}\"]}")
                    .c_str()) == Trouble::refused);
    CHECK(facts("{\"tiles\":[\"https://tiles.openfreemap.org/{z}/{x}/{y}") == Trouble::refused);
    CHECK(facts(std::string(300000, ' ').c_str()) == Trouble::refused);
    // A page to sign in on, instead of a tile and instead of the facts.
    const auto page = [](Device& d) {
        d.service.tile = [](unsigned, std::uint32_t, std::uint32_t) {
            return town::text("<html>Please sign in</html>");
        };
        d.service.packed = false;
    };
    CHECK(after(page) == Trouble::refused);
    CHECK(facts("<html>Please sign in</html>") == Trouble::refused);
    // Busy for good, gone, moved, not talking, not there.
    CHECK(after([](Device& d) { d.service.busy = 1000; }) == Trouble::lost);
    const StreetArea area{town::middle};
    const auto r = area.range(12);
    const sim::StreetService::Tile middle{12, r.left + 1, r.top + 1};
    const auto instead = [&](const char* text) {
        return after([&](Device& d) { d.service.instead[middle] = text; });
    };
    CHECK(instead("HTTP/1.1 301 Moved\r\nLocation: /x\r\nContent-Length: 0\r\n\r\n") ==
          Trouble::refused);
    CHECK(instead("HTTP/1.1 403 No\r\nContent-Length: 0\r\n\r\n") == Trouble::refused);
    CHECK(instead("nonsense\r\n\r\n") == Trouble::refused);
    CHECK(instead("HTTP/1.1 200 OK\r\nContent-Length: 900\r\n\r\nshort") == Trouble::lost);
    CHECK(after([](Device& d) { d.service.air.reachable = false; }) == Trouble::lost);
    // Nothing at all there: no map, and it says so.
    CHECK(after([](Device& d) {
              d.service.tile = [](unsigned, std::uint32_t, std::uint32_t) { return Bytes{}; };
          }) == Trouble::refused);
}

// The service asks for time, and gets it.
void patience() {
    Device d;
    d.service.busy = 1;
    d.load({town::middle});
    for (int i = 0; i < 20; ++i)
        d.step(50);
    CHECK(d.service.busy == 0 && d.service.facts_asked == 0);
    for (int i = 0; i < 100; ++i)
        d.step(50);
    CHECK(d.service.facts_asked == 0);  // seven seconds it said
    for (int i = 0; i < 60; ++i)
        d.step(50);
    CHECK(d.service.facts_asked == 1);
    d.run();
    CHECK(d.ok());
}

// The terms: 50 MB a time. What is there by then is a map, too.
void enough() {
    Device d;
    Bytes large(400000);
    std::mt19937 rng(6);
    for (auto& b : large)
        b = static_cast<std::uint8_t>(rng());
    // A layer nobody knows, so that it is a tile of the right kind.
    Bytes layer;
    town::field(layer, 1, town::text("noise"));
    town::field(layer, 9, large);
    Bytes raw;
    town::field(raw, 3, layer);
    d.service.tile = [&raw](unsigned z, std::uint32_t x, std::uint32_t y) {
        auto t = town::tile(z, x, y);
        if (z == 14) t.insert(t.end(), raw.begin(), raw.end());
        return t;
    };
    d.load({town::middle, places::moved(town::middle, 60000, 0)});
    d.run(100000);
    const auto& r = d.loader.report();
    CHECK(d.ok() && r.more && r.maps == 1);
    CHECK(r.bytes > StreetLoader::bytes_max && r.bytes < StreetLoader::bytes_max + 500000);
    Archive a;
    REQUIRE(d.card.open(ferrybank.c_str()) && a.begin(d.card));
    Archive::Tile at{};
    const auto v = view_of(town::middle, 13);
    CHECK(a.find(d.card, 13, static_cast<unsigned>(v.x >> 8), static_cast<unsigned>(v.y >> 8), at));
    d.card.close();
    // One that is larger than any tile of a city is left out, not the whole map.
    Device e;
    const auto r12 = StreetArea{town::middle}.range(12);
    e.service.instead[{12, r12.left, r12.top}] =
        "HTTP/1.1 200 OK\r\nContent-Length: 5000000\r\n\r\n" + std::string(3000, 'x');
    e.load({town::middle});
    e.run();
    CHECK(e.ok() && e.card.files.count(ferrybank) == 1);
}

void several_places() {
    Device d;
    // Names: the nearest town, with plain letters, or numbers where there is none.
    const auto far = places::moved(town::middle, 90000, 0),
               none = places::moved(town::middle, 0, 90000);
    d.service.tile = [](unsigned z, std::uint32_t x, std::uint32_t y) {
        auto world = town::full_world();
        world.push_back({"place",
                         1,
                         {{"class", "town"},
                          {"name",
                           "M\xc3\xbchl\xc3\xa6"
                           "cker"}},
                         {{{0.5, -51}}}});
        world.push_back({"place", 1, {{"class", "hamlet"}, {"name", "Nearer"}}, {{{0.1, -51.4}}}});
        world.push_back(
            {"landcover", 3, {{"class", "grass"}}, {{{40, -9}, {99, -9}, {99, 9}, {40, 9}}}});
        return town::tile(z, x, y, world);
    };
    d.load({town::middle, far, none});
    d.run(40000);
    REQUIRE(d.ok());
    CHECK(d.loader.report().maps == 3 && d.card.files.size() == 3);
    CHECK(d.card.files.count(ferrybank) && d.card.files.count("MESHABLE/MAPS/Muhlaecker.pmtiles"));
    bool numbered = false;
    for (const auto& f : d.card.files)
        numbered = numbered || f.first.rfind("MESHABLE/MAPS/Map 44.43 -8", 0) == 0;
    CHECK(numbered);
    CHECK(whole(d.card, ferrybank, town::middle, d.service) > 30);
    // Once more: the first file stays as it is, the new one gets a number.
    const auto before = d.card.files[ferrybank];
    d.load({town::middle});
    d.run();
    CHECK(d.ok() && d.card.files.count("MESHABLE/MAPS/Ferrybank 2.pmtiles"));
    CHECK(d.card.files[ferrybank] == before);
}

// The card is full, breaks, or is taken out; somebody presses Stop. Whatever was
// on the card is as it was, and nothing half is left.
void card_troubles() {
    std::size_t writes = 0;
    {
        Device d;
        d.load({town::middle});
        d.run();
        writes = d.card.writes;
    }
    CHECK(writes > 3);
    for (std::size_t n = 0; n < writes; ++n) {
        Device d;
        d.card.files["MESHABLE/MAPS/Mine.pmtiles"] = {1, 2, 3};
        d.card.write_after = n;
        d.load({town::middle});
        d.run();
        CHECK(d.trouble() == Trouble::card_error && d.card.files.size() == 1);
        CHECK(!d.card.writing());
    }
    Device full;
    full.card.free = 30000;
    full.load({town::middle});
    full.run();
    CHECK(full.trouble() == Trouble::no_room && full.card.files.empty());
    Device locked;
    locked.card.read_only = true;
    locked.load({town::middle});
    locked.run();
    CHECK(locked.trouble() == Trouble::card_error);
    for (unsigned at = 1; at < 150; at += 7) {
        Device d;
        d.load({town::middle});
        for (unsigned i = 0; i < at; ++i)
            d.step();
        d.loader.card_out();
        CHECK(d.trouble() == Trouble::no_card && !d.loader.take(d.now));
        // Stopped by its owner, and begun again.
        Device e;
        e.load({town::middle});
        for (unsigned i = 0; i < at; ++i)
            e.step();
        e.loader.stop();
        CHECK(e.loader.report().phase == StreetLoader::Phase::idle);
        e.step();
        e.step();
        CHECK(e.card.files.empty() && !e.card.writing() && !e.loader.active());
        e.load({town::middle});
        e.run();
        CHECK(e.ok() && e.card.files.size() == 1);
    }
    // Stopped while the card's task works.
    Device d;
    d.load({town::middle});
    for (int i = 0; i < 40; ++i)
        d.step();
    d.service.step();
    REQUIRE(d.loader.take(++d.now));
    d.loader.stop();
    CHECK(!d.loader.take(d.now));
    d.loader.work(d.card);
    d.loader.done();
    CHECK(d.loader.report().phase == StreetLoader::Phase::idle);
    d.step();
    CHECK(d.card.files.empty() && !d.card.writing());
}

// Passing maps on uses the same unfinished file. Never both at once: the giver's
// clearing up comes first.
void beside_sharing() {
    Device d;
    Share share;
    share.card_in();
    d.load({town::middle});
    for (int i = 0; i < 20000 && !d.ok(); ++i) {
        d.now += 20;
        d.service.step();
        if (share.take(d.now)) {
            share.work(d.card);
            share.done();
        } else if (d.loader.take(d.now)) {
            d.loader.work(d.card);
            d.loader.done();
        }
    }
    CHECK(d.ok() && d.card.files.size() == 1);
}
}  // namespace

int main() {
    answers();
    around_a_place();
    one_place();
    every_way();
    refused();
    patience();
    enough();
    several_places();
    card_troubles();
    beside_sharing();
    return meshable_test::summary("test_street_loader");
}
