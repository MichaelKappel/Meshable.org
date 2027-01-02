// Maps that are not on the card yet (v0.1.259): the continent, and the streets
// around the owner, the contacts and their points, all loaded with one press.
// First the mover alone, then whole devices from their pages.
#include "check.hpp"
#include "maps_sim.hpp"
#include "meshable/map/map_log.hpp"
#include "town_map.hpp"

using namespace meshable;
using map::Mover;
using map::Net;
using map::Title;
using sim::Bare;
using sim::Pair;
using Goal = Mover::Goal;
using Stage = Mover::Stage;
using Why = Mover::Why;

namespace {
constexpr const char *home = "Our home", *key = "sesame99",
                     *america = "MESHABLE/MAPS/North America.pmtiles",
                     *ferrybank = "MESHABLE/MAPS/Ferrybank.pmtiles";
const town::Bytes& picture() {
    static const auto b = town_map::bytes(town_map::dark);
    return b;
}
// A device by itself in a house with Wi-Fi.
struct House {
    sim::Street street;
    sim::Website web;
    sim::StreetService service;
    Bare device{street};
    House() {
        street.website = &web.air;
        street.streets = &service.air;
        street.routers.push_back({home, key, true});
        web.air.room = service.air.room = 1u << 20;
        web.maps = {{"Africa", picture()}, {"North America", picture()}};
    }
    void run(unsigned rounds = 60000) {
        while (rounds-- && device.m().busy()) {
            web.step();
            service.step();
            device.step(30);
        }
    }
    auto& files() { return device.card.files; }
};
const Title north = map::harmless("North America");

void both() {
    House h;
    auto& m = h.device.m();
    CHECK(m.has_streets());
    m.get_missing(home, key, &north, &town::middle, 1, "Test/1");
    CHECK(m.goal() == Goal::missing && m.busy() && m.on_wifi() && m.stage() == Stage::waiting);
    bool saw_continent = false, saw_streets = false;
    for (int i = 0; i < 60000 && m.busy(); ++i) {
        h.web.step();
        h.service.step();
        h.device.step(30);
        // The streets first: they are smaller, and wanted more.
        if (m.stage() == Stage::getting) {
            saw_continent = true;
            CHECK(m.streets().maps == 1 && h.files().count(ferrybank));
        }
        if (m.stage() == Stage::streets) {
            saw_streets = true;
            CHECK(!m.continent_came() && !h.files().count(america));
            CHECK(m.streets().of > 190 && m.streets().at <= m.streets().of);
        }
    }
    CHECK(m.stage() == Stage::done && saw_continent && saw_streets);
    CHECK(h.files().size() == 2 && h.files()[america] == picture() && h.files().count(ferrybank));
    CHECK(m.continent_came() && m.streets().maps == 1 && !m.streets().more);
    CHECK(h.device.net.state() == Net::State::off && h.device.net.wide && h.device.net.joins == 1);
    CHECK(h.service.agents.count("Test/1") && h.service.strange == 0 && h.web.refused == 0);
    // Read, and gone.
    m.stop();
    CHECK(m.stage() == Stage::idle && !m.streets().maps && !m.continent_came());
}

void one_of_them() {
    {  // only the streets: the website is not asked at all
        House h;
        h.device.m().get_missing(home, key, nullptr, &town::middle, 1, "Test/1");
        h.run();
        CHECK(h.device.m().stage() == Stage::done && !h.device.m().continent_came());
        CHECK(h.web.asked == 0 && h.files().size() == 1 && h.files().count(ferrybank));
    }
    {  // only the continent: nor is the map service
        House h;
        h.device.m().get_missing(home, key, &north, nullptr, 0, "Test/1");
        h.run();
        CHECK(h.device.m().stage() == Stage::done && h.device.m().continent_came());
        CHECK(h.service.facts_asked == 0 && h.files().size() == 1 && h.files().count(america));
    }
    {  // a continent the website does not have: the streets come all the same
        House h;
        const auto other = map::harmless("Atlantis");
        h.device.m().get_missing(home, key, &other, &town::middle, 1, "Test/1");
        h.run();
        CHECK(h.device.m().stage() == Stage::done && h.files().size() == 1);
        h.device.m().get_missing(home, key, &other, nullptr, 0, "Test/1");
        h.run();
        CHECK(h.device.m().stage() == Stage::failed && h.device.m().why() == Why::nothing);
    }
}

void troubles() {
    const auto after = [](auto set, bool continent = false) {
        House h;
        set(h);
        auto& m = h.device.m();
        m.get_missing(home, key, continent ? &north : nullptr, &town::middle, 1, "Test/1");
        h.run();
        CHECK(m.stage() == Stage::failed && h.device.net.state() == Net::State::off);
        CHECK(h.files().size() == (m.continent_came() ? 1u : 0u) && !h.device.card.writing());
        return m.why();
    };
    CHECK(after([](House& h) { h.street.routers[0].key = "otherkey"; }) == Why::key);
    CHECK(after([](House& h) { h.street.routers.clear(); }) == Why::not_there);
    CHECK(after([](House& h) { h.street.routers[0].online = false; }) == Why::lost);
    CHECK(after([](House& h) { h.service.facts = "<html>"; }) == Why::refused);
    CHECK(after([](House& h) { h.device.card.free = 40000; }) == Why::room);
    // The continent comes all the same, and then it is said what went wrong.
    CHECK(after([](House& h) { h.service.air.reachable = false; }, true) == Why::lost);
    // The network goes away in the middle; the card is pulled; Stop is pressed.
    for (const int what : {0, 1, 2}) {
        House h;
        auto& m = h.device.m();
        m.get_missing(home, key, &north, &town::middle, 1, "Test/1");
        for (int i = 0; i < 60000 && !(m.stage() == Stage::streets && m.streets().at > 50); ++i) {
            h.web.step();
            h.service.step();
            h.device.step(30);
        }
        REQUIRE(m.stage() == Stage::streets);
        if (what == 0) h.device.net.lose();
        if (what == 1) h.device.out();
        if (what == 2) m.stop();
        h.run();
        CHECK(!m.busy() && h.device.net.state() == Net::State::off);
        // A network that comes back is joined again, and it goes on where it was.
        CHECK(m.stage() == (what == 0 ? Stage::done : what == 1 ? Stage::failed : Stage::idle));
        CHECK(what != 0 || (h.device.net.joins == 2 && h.service.asked.size() < 200));
        CHECK(what != 1 || m.why() == Why::no_card);
        for (int i = 0; i < 20; ++i)
            h.device.step(30);
        if (what != 1) CHECK(h.files().size() == (what ? 0u : 2u) && !h.device.card.has_part());
    }
}

// The lines for the boot log: how long it took and where it stopped, and nothing
// about where somebody is.
void in_the_log() {
    static std::vector<std::string> lines;
    const auto run = [&](House& h, map::MapLog& log) {
        const map::Viewer none;
        lines.clear();
        for (int i = 0; i < 60000 && (h.device.m().busy() || !i); ++i) {
            log.step(h.device.m(), none, h.device.now);
            h.web.step();
            h.service.step();
            h.device.step(30);
        }
        log.step(h.device.m(), none, h.device.now);
        log.step(h.device.m(), none, h.device.now + 30);
        for (const auto& line : lines)
            for (const char* never : {home, key, "Ferrybank", "America", "44.", "89."})
                CHECK(line.find(never) == line.npos);
    };
    const auto begins = [&](std::size_t i, const char* text) {
        return i < lines.size() && lines[i].rfind(text, 0) == 0;
    };
    House h;
    map::MapLog log([](const char* line) { lines.emplace_back(line); });
    h.device.m().get_missing(home, key, &north, &town::middle, 1, "Test/1");
    run(h, log);
    CHECK(lines.size() == 4 && begins(0, "Maps: on the network after "));
    const auto size = std::to_string(picture().size() / 1000);
    CHECK(begins(2, ("Maps: a map, " + size + " kB in ").c_str()));
    const auto all = std::to_string(map::StreetArea{town::middle}.size());
    CHECK(begins(1, ("Maps: " + all + " of " + all + " pieces of streets, ").c_str()));
    CHECK(begins(3, "Maps: done after "));
    // Refused by the service, with its number; a sign-in page says 200.
    h.service.later = "HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\n\r\n";
    h.service.busy = 1;
    h.device.m().get_missing(home, key, nullptr, &town::middle, 1, "Test/1");
    run(h, log);
    CHECK(h.device.m().answered() == 403 && lines.size() == 3);
    CHECK(lines.back() == "Maps: stopped while getting streets: refused, last answer 403");
    h.service.facts = "<html>";
    h.device.m().get_missing(home, key, nullptr, &town::middle, 1, "Test/1");
    run(h, log);
    CHECK(lines.back() == "Maps: stopped while getting streets: refused, last answer 200");
    h.street.routers.clear();
    h.device.m().get_missing(home, key, nullptr, &town::middle, 1, "Test/1");
    run(h, log);
    CHECK(lines.size() == 4 &&
          lines[0] ==
              "Maps: a break while joining the network: network not found, goes on by itself");
    CHECK(lines[3] == "Maps: stopped while joining the network: network not found, last answer 0");
    // Stopped by the owner.
    h.street.routers.push_back({home, key, true});
    h.device.m().get_missing(home, key, nullptr, &town::middle, 1, "Test/1");
    const map::Viewer none;
    log.step(h.device.m(), none, 1000);
    h.device.m().stop();
    log.step(h.device.m(), none, 1100);
    CHECK(lines.back() == "Maps: stopped by hand");

    // Pictures: the slowest of ten seconds, in one line.
    sim::MapCard card;
    card.files[ferrybank] = town::streets(12);
    map::Viewer viewer;
    viewer.open(320, 176);
    viewer.card_in();
    lines.clear();
    std::uint64_t now = 100000;
    const auto draw = [&](unsigned zoom, unsigned each) {
        viewer.show(map::view_of(town::middle, zoom));
        for (int i = 0; i < 80; ++i, now += each) {
            log.step(h.device.m(), viewer, now);
            if (!viewer.take()) continue;
            viewer.work(card);
            viewer.done();
            log.drew(each - 5);
        }
        REQUIRE(viewer.base() && !viewer.working());
    };
    draw(15, 20);
    REQUIRE(lines.size() == 1);
    unsigned long took = 0, work = 0, most = 0;
    unsigned pieces = 0;
    REQUIRE(std::sscanf(lines[0].c_str(),
                        "Map: a picture in %lu ms, %u pieces, %lu ms of work, %lu ms at most",
                        &took, &pieces, &work, &most) == 4);
    CHECK(pieces > 2 && took >= pieces * 20ul && work == pieces * 15ul && most == 15);
    draw(16, 20);
    draw(17, 40);
    draw(18, 30);
    CHECK(lines.size() == 1);  // all within ten seconds
    now += 10000;
    log.step(h.device.m(), viewer, now);
    CHECK(lines.size() == 2 && lines[1].find("35 ms at most") != std::string::npos);
    viewer.card_out();
    viewer.close();
}

// ---- whole devices -------------------------------------------------------------------------
struct Home : Pair {
    Home() {
        street.website = &web.air;
        street.streets = &service.air;
        street.routers.push_back({home, key, true});
        web.air.room = service.air.room = 1u << 20;
        web.maps = {{"Africa", picture()}, {"North America", picture()}};
        CHECK(sim::pair(a, b));
        for (auto* d : {&a, &b}) {
            d->provision(false);
            sim::home(*d);  // the radio is set for the United States
        }
        da.attach();
        db.attach();
        go(3000);
    }
    bool done(sim::MapDevice& d) {
        return until([&] { return !d.maps.pass.mover.busy(); }, 1200000);
    }
};

void from_the_pages() {
    Home h;
    h.at_a = town::middle;
    REQUIRE(h.a.choose("Places"));
    h.go(4000);
    CHECK(h.a.shows("Load missing maps"));
    REQUIRE(h.a.choose("Load missing maps"));
    CHECK(h.a.shows("Missing maps") && h.a.shows("North America") &&
          h.a.shows("Streets around you") && h.a.shows("From a device nearby"));
    CHECK(h.a.shows("OpenFreeMap") && !h.a.shows("Over other Wi-Fi"));
    // The Wi-Fi is asked for once.
    REQUIRE(h.a.choose("Load them now"));
    REQUIRE(h.until([&] { return h.a.shows(home); }));
    REQUIRE(h.a.choose(home));
    CHECK(h.a.shows("Its password"));
    h.a.type(key);
    CHECK(h.a.shows("It is kept in this device"));
    h.a.key(contacts::Key::select);
    REQUIRE(h.until([&] { return h.a.shows("Streets") && h.a.shows("pieces"); }, 600000));
    CHECK(h.a.shows("You can leave this page"));
    REQUIRE(h.done(h.da));
    CHECK(h.a.shows("North America") && h.a.shows("Ferrybank") &&
          h.a.shows("They are on the card."));
    auto& files = h.da.maps.card.files;
    CHECK(files.count(america) == 1 && files.count(ferrybank) == 1);
    CHECK(h.service.agents.size() == 1 && h.service.agents.begin()->rfind("Meshable/0.", 0) == 0 &&
          h.service.agents.begin()->find("https://meshable.org") != std::string::npos);
    // Back to the list: nothing is missing any more.
    REQUIRE(h.a.choose("Done"));
    h.go(4000);
    CHECK(h.a.shows("Ferrybank") && h.a.shows("North America") && !h.a.shows("Missing maps"));
    h.a.key(contacts::Key::back);
    h.go(2000);
    CHECK(!h.a.shows("Load missing maps") && h.a.shows("Maps on the card"));
    // The map is there, too, drawn from the data.
    REQUIRE(h.a.choose("Map"));
    h.go(6000);
    CHECK(h.a.app->place_data().viewer->base() && !h.a.shows("load the streets"));
    CHECK(std::strstr(h.a.app->place_data().viewer->credit(), "OpenMapTiles"));
    CHECK(h.a.link.on == h.a.app->state().bluetooth);
}

// A friend tells where they are, in another town: its streets are missing then, and
// one press gets them, as the Wi-Fi is known.
void a_friends_town() {
    Home h;
    h.at_a = town::middle;
    h.da.maps.card.files[america] = picture();
    h.da.maps.card.files[ferrybank] = town::streets(24);
    contacts::HomeWifi wifi{};
    std::snprintf(wifi.name, sizeof wifi.name, "%s", home);
    std::snprintf(wifi.key, sizeof wifi.key, "%s", key);
    REQUIRE(h.a.choose("Places"));
    h.go(4000);
    CHECK(!h.a.shows("Load missing maps"));
    const auto name = std::string(h.a.app->state().book.at(0)->card.name.chars.data());
    const auto there = places::moved(town::middle, 0, 45000);
    auto& people = const_cast<contacts::PlaceData&>(h.a.app->place_data()).people;
    people.put(h.a.app->state().book.at(0)->card.id, there, 20, 0, h.a.now);
    h.go(3000);
    REQUIRE(h.a.choose("Load missing maps"));
    CHECK(h.a.shows(("Streets around " + name).c_str()) && !h.a.shows("Streets around you") &&
          !h.a.shows("North America"));
    // Only roughly known, a region say: nothing to load yet.
    h.a.key(contacts::Key::back);
    h.a.key(contacts::Key::back);
    people.clear();
    people.put(h.a.app->state().book.at(0)->card.id, there, 20000, 0, h.a.now);
    h.go(3000);
    CHECK(!h.a.shows("Load missing maps"));
}

// The keys of the map: L loads what is in its middle, B turns it bright.
void on_the_map() {
    Home h;
    h.at_b = town::middle;
    h.db.maps.card.files[america] = picture();
    h.db.maps.card.files[ferrybank] = town::streets(12);
    REQUIRE(h.b.choose("Places"));
    h.go(4000);
    REQUIRE(h.b.choose("Map"));
    h.go(6000);
    const auto* viewer = h.b.app->place_data().viewer;
    REQUIRE(viewer->base() && !viewer->working());
    CHECK(!h.b.shows("load the streets"));
    const auto count = [&](ui::Pixel p) {
        return std::count(viewer->base(), viewer->base() + 320 * 100, p);
    };
    CHECK(count(map::dark_streets.building) > 100 && count(map::light_streets.building) == 0);
    h.b.key(contacts::Key::character, 'b');
    h.go(4000);
    CHECK(count(map::dark_streets.building) == 0 && count(map::light_streets.building) > 100);
    h.b.key(contacts::Key::character, 'b');
    h.b.key(contacts::Key::character, 'l');
    CHECK(h.b.shows("The streets are here."));
    for (int i = 0; i < 140; ++i)
        h.b.key(contacts::Key::character, 'd');
    h.go(8000);
    CHECK(h.b.shows("load the streets"));
    h.b.key(contacts::Key::character, 'l');
    CHECK(h.b.shows("Streets around the middle of the map"));
    // Left and come back another way: the middle is not wanted any more.
    h.b.key(contacts::Key::back);
    h.b.key(contacts::Key::back);
    h.go(3000);
    REQUIRE(h.b.choose("Maps on the card"));
    CHECK(!h.b.shows("Missing maps"));
}

// The receiver hears nothing at home, where the Wi-Fi is: the area is remembered
// until the device is switched off, and only the area.
void remembered() {
    Home h;
    h.at_a = town::middle;
    REQUIRE(h.a.choose("Places"));
    h.go(4000);
    h.a.key(contacts::Key::back);
    h.at_a.reset();
    h.go(40 * 60 * 1000);
    CHECK(!h.a.app->finder().here(h.a.now));
    const auto area = h.a.app->finder().area();
    CHECK(area.valid() && area != town::middle && places::distance(area, town::middle) < 5000);
    REQUIRE(h.a.choose("Places"));
    h.go(3000);
    REQUIRE(h.a.choose("Load missing maps"));
    CHECK(h.a.shows("Streets around you"));
    // Everybody in the same square looks the same.
    std::mt19937 rng(3);
    for (int i = 0; i < 5000; ++i) {
        const places::Point p{static_cast<std::int32_t>(rng() % 1700000000u) - 850000000,
                              static_cast<std::int32_t>(rng() % 3500000000u - 1750000000u)};
        const auto a = places::Finder::area_of(p);
        CHECK(a.valid() && places::Finder::area_of(a) == a);
        CHECK(std::abs(a.lat - p.lat) <= 312500 && std::abs(a.lon - p.lon) <= 312500);
    }
    CHECK(!places::Finder::area_of({}).valid());
}

// What went wrong is said about the owner's own Wi-Fi, not about another device.
void in_plain_words() {
    Home h;
    h.at_a = town::middle;
    REQUIRE(h.a.choose("Places"));
    h.go(4000);
    REQUIRE(h.a.choose("Load missing maps"));
    REQUIRE(h.a.choose("Load them now"));
    REQUIRE(h.until([&] { return h.a.shows(home); }));
    REQUIRE(h.a.choose(home));
    h.a.type("notthisone");
    h.a.key(contacts::Key::select);
    REQUIRE(h.done(h.da));
    CHECK(h.a.shows("The password was not accepted."));
    // One press leads back to it; what was typed before is not shown.
    REQUIRE(h.a.choose("Type the password again"));
    CHECK(h.a.shows(home) && h.a.shows("At least 8 signs, 0 so far"));
    h.a.key(contacts::Key::back);
    CHECK(h.a.shows("Your Wi-Fi") && h.a.shows(home));
    REQUIRE(h.a.choose(home));
    h.a.type(key);
    h.street.routers.clear();
    h.a.key(contacts::Key::select);
    REQUIRE(h.done(h.da));
    CHECK(h.a.shows("Your Wi-Fi was not found. Go closer") && !h.a.shows("Type the password"));
    h.street.routers.push_back({home, key, true});
    h.service.air.reachable = false;
    REQUIRE(h.a.choose("Try again"));
    REQUIRE(h.done(h.da));
    CHECK(h.a.shows("North America") && h.a.shows("The connection was lost.") &&
          h.a.shows("Try again goes on") && h.a.shows("meshable.org/maps") &&
          !h.a.shows("Its last answer"));
    h.service.air.reachable = true;
    const auto facts = h.service.facts;
    h.service.facts = "<html>";
    REQUIRE(h.a.choose("Try again"));
    REQUIRE(h.done(h.da));
    CHECK(h.a.shows("The service did not give it.") && h.a.shows("Its last answer: 200"));
    h.service.facts = facts;
    REQUIRE(h.a.choose("Try again"));
    // The Wi-Fi is hard to hear, and goes away in the middle: it says so, and goes on.
    auto& net = h.da.maps.net;
    net.loud = -81;
    REQUIRE(h.until([&] { return h.da.maps.pass.mover.streets().at > 60; }));
    CHECK(h.a.shows("Your Wi-Fi is weak here"));
    const auto joined = net.joins;
    net.lose();
    REQUIRE(h.until([&] { return h.a.shows("It goes on by itself in"); }));
    CHECK(h.a.shows("The connection was lost.") && h.a.shows("Stop") && h.a.shows("pieces"));
    REQUIRE(h.done(h.da));
    CHECK(net.joins == joined + 1);
    CHECK(h.a.shows("Ferrybank") && h.a.shows("It is on the card.") && !h.a.shows("Try again"));
    CHECK(h.da.maps.card.files.size() == 2);
}

// No Wi-Fi in the device, or no card: nothing is offered that cannot be had.
void not_offered() {
    Home h;
    h.at_a = town::middle;
    h.da.maps.pass.mover.attach(nullptr, &h.da.maps.pass.share, &h.da.maps.pass.streets);
    REQUIRE(h.a.choose("Places"));
    h.go(5000);
    CHECK(!h.a.shows("Load missing maps") && h.a.shows("Maps on the card"));
    Home o;
    o.at_a = town::middle;
    o.da.maps.out();
    REQUIRE(o.a.choose("Places"));
    o.go(5000);
    CHECK(!o.a.shows("Load missing maps"));
}
}  // namespace

int main() {
    both();
    one_of_them();
    troubles();
    in_the_log();
    from_the_pages();
    a_friends_town();
    on_the_map();
    remembered();
    in_plain_words();
    not_offered();
    return meshable_test::summary("test_missing_maps");
}
