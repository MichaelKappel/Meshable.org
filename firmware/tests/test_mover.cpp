// Maps on their way (v0.1.258): the invitation in a message, Wi-Fi going on and
// off by itself, and whole devices that hand each other a map from their pages,
// over Wi-Fi, over Bluetooth, and from the website.
#include "check.hpp"
#include "map_card.hpp"
#include "net_sim.hpp"
#include "phone_sim.hpp"
#include "town_map.hpp"
#include <memory>

using namespace meshable;
using map::Mover;
using map::Net;
using Bytes = std::vector<std::uint8_t>;
using Stage = Mover::Stage;
using Why = Mover::Why;
using sim::Website;

namespace {
constexpr const char* town_path = "MESHABLE/MAPS/Old town.pmtiles";
const Bytes& town() {
    static const Bytes b = town_map::bytes(town_map::dark);
    return b;
}

// What a device has for maps, and the card service that works for it.
struct Maps {
    sim::MapCard card;
    map::Viewer viewer;
    map::Passing pass;
    sim::SimNet net;
    explicit Maps(sim::Street& s) : net(s) {
        pass.mover.attach(&net, &pass.share);
        in();
    }
    void in() {
        viewer.card_in();
        pass.share.card_in();
    }
    void out() {
        viewer.card_out();
        pass.share.card_out();
        pass.copy.card_out();
    }
    void work(std::uint64_t now) {
        net.tick();
        if (viewer.take()) {
            viewer.work(card);
            viewer.done();
        } else if (pass.share.take(now)) {
            pass.share.work(card);
            pass.share.done();
        }
        CHECK(card.closed());
    }
    map::Shelf shelf() {
        map::Shelf s;
        viewer.changed();
        for (int i = 0; i < 20; ++i)
            if (viewer.take()) {
                viewer.work(card);
                viewer.done();
            }
        viewer.shelf(s);
        return s;
    }
};
// Without an app around it.
struct Bare : Maps {
    std::uint64_t now{1000};
    bool free{true};
    using Maps::Maps;
    void step(std::uint64_t ms = 50) {
        now += ms;
        work(now);
        pass.mover.service(now, free);
    }
    Mover& m() { return pass.mover; }
};
constexpr std::uint8_t dice[12] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
void go(Bare& a, Bare& b, unsigned rounds, Stage until) {
    while (rounds-- && b.m().stage() != until) {
        a.step();
        b.step();
    }
}

}  // namespace

static void invitations() {
    map::Invite i{};
    i.name = map::harmless("Old town, west");
    map::size_words(12400000, i.size, sizeof i.size);
    std::snprintf(i.network, sizeof i.network, "Meshable K7QX");
    std::snprintf(i.key, sizeof i.key, "abcdefgh");
    char line[256];
    map::write_invite(i, line, sizeof line);
    CHECK(
        !std::strcmp(line, "Map to get: Old town, west, 12 MB. Wi-Fi Meshable K7QX, key abcdefgh"));
    map::Invite o{};
    REQUIRE(map::read_invite(line, o));
    CHECK(o.name == i.name && !std::strcmp(o.size, "12 MB") && !o.bluetooth &&
          !std::strcmp(o.network, i.network) && !std::strcmp(o.key, i.key));
    i.bluetooth = true;
    map::write_invite(i, line, sizeof line);
    CHECK(!std::strcmp(line, "Map to get: Old town, west, 12 MB. Over Bluetooth"));
    REQUIRE(map::read_invite(line, o));
    CHECK(o.bluetooth && o.name == i.name && !*o.key && !*o.network);
    // Names of any harmless kind come through, with commas and points.
    std::mt19937 any(5);
    for (int n = 0; n < 5000; ++n) {
        std::string name;
        for (auto k = any() % 60; k; --k)
            name += "abc ,.-_()+ Wi-Fi key"[any() % 21];
        map::Invite a{}, b{};
        a.name = map::harmless(name.c_str());
        a.bluetooth = any() % 2;
        map::size_words(any(), a.size, sizeof a.size);
        for (auto k = 1 + any() % 32; k; --k)
            a.network[std::strlen(a.network)] = "abcXYZ019"[any() % 9];
        for (auto k = 8 + any() % 56; k; --k)
            a.key[std::strlen(a.key)] = "abc,. key"[any() % 9];
        map::write_invite(a, line, sizeof line);
        CHECK(std::strlen(line) < map::Invite::line_max && std::strlen(line) <= 200);
        REQUIRE(map::read_invite(line, b));
        CHECK(b.name == a.name && b.bluetooth == a.bluetooth && !std::strcmp(a.size, b.size));
        CHECK(a.bluetooth || (!std::strcmp(a.network, b.network) && !std::strcmp(a.key, b.key)));
    }
    // Whatever else somebody writes is no invitation, or a harmless one.
    for (const char* bad :
         {"", "Map to get: ", "Map to get: x", "Map to get: x, 1 MB", "Map to get: , 1 MB. Wi-Fi a",
          "Map to get: x, 1 MB. Wi-Fi , key abcdefgh", "Map to get: x, 1 MB. Wi-Fi a, key short",
          "Map to get: x 1 MB. Wi-Fi a, key abcdefgh", "map to get: x, 1 MB. Over Bluetooth",
          "Map to get: x, 123456789012 MB. Over Bluetooth"})
        CHECK(!map::read_invite(bad, o));
    for (int n = 0; n < 20000; ++n) {
        std::string t = "Map to get: ../a, 1 MB. Wi-Fi net, key abcdefgh";
        for (auto k = 1 + any() % 6; k; --k)
            t[any() % t.size()] = static_cast<char>(any() % 255 + 1);
        map::Invite b{};
        if (!map::read_invite(t.c_str(), b)) continue;
        CHECK(!std::strchr(b.name.data(), '/') && b.name[0] && b.name[0] != '.');
        CHECK(b.bluetooth || std::strlen(b.key) >= 8);
    }
    char w[16];
    const auto say = [&w](std::uint64_t bytes) {
        map::size_words(bytes, w, sizeof w);
        return std::string(w);
    };
    CHECK(say(0) == "0 kB" && say(1) == "1 kB" && say(50000) == "49 kB" &&
          say(1 << 20) == "1.0 MB" && say(900000) == "879 kB");
    CHECK(say(1500000) == "1.4 MB" && say(18304286) == "17 MB" && say(0xffffffffu) == "4096 MB");
}

static void by_key() {
    sim::Street street;
    Bare a(street), b(street);
    a.card.files[town_path] = town();
    a.m().give(a.shelf(), false, dice);
    CHECK(!std::strcmp(a.m().network(), "Meshable ABCD") && std::strlen(a.m().key()) == 8);
    a.free = false;  // the invitation is on its way still
    for (int i = 0; i < 50; ++i)
        a.step();
    CHECK(a.m().stage() == Stage::waiting && !a.net.hosted && a.m().on_wifi());
    a.free = true;
    a.step();
    CHECK(a.m().stage() == Stage::starting && a.net.hosted == 1);
    for (int i = 0; i < 9; ++i)
        a.step();
    CHECK(a.m().stage() == Stage::open);
    // With the wrong key, from too far away, and then with the right one.
    b.m().get(a.m().network(), "wrong123", false, nullptr);
    go(a, b, 100, Stage::failed);
    CHECK(b.m().why() == Why::key && b.net.state() == Net::State::off && !b.m().busy());
    b.net.in_range = false;
    b.m().get(a.m().network(), a.m().key(), false, nullptr);
    go(a, b, 100, Stage::failed);
    CHECK(b.m().why() == Why::not_there);
    b.net.in_range = true;
    b.net.no_address = true;
    b.m().get(a.m().network(), a.m().key(), false, nullptr);
    go(a, b, 100, Stage::failed);
    CHECK(b.m().why() == Why::address);
    b.net.no_address = false;
    b.m().get(a.m().network(), a.m().key(), false, nullptr);
    go(a, b, 100, Stage::choosing);
    REQUIRE(b.m().stage() == Stage::choosing && b.m().offers_size() == 1);
    CHECK(a.m().guests() == 1 && !b.net.wide);
    b.m().choose(3);
    CHECK(b.m().stage() == Stage::choosing);
    b.m().choose(0);
    CHECK(b.m().stage() == Stage::getting);
    go(a, b, 3000, Stage::done);
    REQUIRE(b.m().stage() == Stage::done);
    CHECK(b.card.files[town_path] == town() && b.net.state() == Net::State::off);
    CHECK(!std::strcmp(b.m().report().name.data(), "Old town") && !b.m().busy());
    a.step();
    CHECK(a.m().report().given == 1 && a.m().stage() == Stage::open && a.m().busy());
    // Nobody else comes: off after ten minutes, and it was worth it.
    for (int i = 0; i < 700; ++i)
        a.step(1000);
    CHECK(a.m().stage() == Stage::done && a.net.state() == Net::State::off);
    CHECK(a.m().report().given == 1);
    a.m().stop();
    CHECK(a.m().stage() == Stage::idle && !a.pass.share.active());
    // Nobody at all.
    a.m().give(a.shelf(), false, dice);
    for (int i = 0; i < 700; ++i)
        a.step(1000);
    CHECK(a.m().stage() == Stage::failed && a.m().why() == Why::nobody);
    // One by name, without asking; and one that is not there: what there is.
    a.m().give(a.shelf(), false, dice);
    for (int i = 0; i < 9; ++i)
        a.step();
    auto want = map::harmless("old TOWN");
    b.m().get(a.m().network(), a.m().key(), false, &want);
    go(a, b, 3000, Stage::done);
    CHECK(b.m().stage() == Stage::done && b.card.files.size() == 2);
    want = map::harmless("Harbour");
    b.m().get(a.m().network(), a.m().key(), false, &want);
    go(a, b, 300, Stage::choosing);
    CHECK(b.m().stage() == Stage::choosing);
    // The giver goes away in the middle of it.
    b.m().choose(0);
    b.step();
    b.step();
    a.m().stop();
    go(a, b, 3000, Stage::failed);
    b.step();
    CHECK(b.m().stage() == Stage::failed && b.m().why() == Why::lost && !b.card.writing());
    CHECK(b.card.files.size() == 2);
    // No memory for Wi-Fi; no card.
    a.net.no_memory = true;
    a.m().give(a.shelf(), false, dice);
    for (int i = 0; i < 20; ++i)
        a.step();
    CHECK(a.m().stage() == Stage::failed && a.m().why() == Why::memory);
    a.net.no_memory = false;
    a.m().give(a.shelf(), false, dice);
    for (int i = 0; i < 20; ++i)
        a.step();
    a.out();
    a.step();
    CHECK(a.m().stage() == Stage::failed && a.m().why() == Why::no_card);
    CHECK(a.net.state() == Net::State::off);
}

static void networks_near() {
    sim::Street street;
    street.routers = {{"Home", "sesame99"}, {"Cafe", ""}};
    Bare a(street), b(street);
    a.m().give({}, true, dice);
    for (int i = 0; i < 20; ++i)
        a.step();
    std::array<Net::Found, 12> near{};
    CHECK(!b.m().networks(near.data(), near.size()));
    b.free = false;  // Bluetooth goes off first
    b.m().look();
    CHECK(b.m().looking() && b.m().busy() && b.m().on_wifi());
    b.step();
    CHECK(!b.net.looks);
    b.free = true;
    for (int i = 0; i < 9; ++i)
        b.step();
    CHECK(!b.m().looking() && !b.m().busy() && b.net.looks == 1);
    REQUIRE(b.m().networks(near.data(), near.size()) == 3);
    CHECK(!std::strcmp(near[0].name.data(), "Home") && near[0].locked && !near[1].locked);
    CHECK(!std::strncmp(near[2].name.data(), "Meshable ", 9));
    b.m().look();
    b.m().stop();
    CHECK(!b.m().looking() && b.net.state() == Net::State::off);
}

static void from_the_website() {
    sim::Street street;
    Website web;
    street.website = &web.air;
    street.routers = {{"Home", "sesame99"}, {"Hotel", "sesame99", false}};
    web.maps = {{"Africa", town()}, {"North America", town()}};
    Bare b(street);
    const auto go = [&](unsigned rounds, Stage until) {
        while (rounds-- && b.m().stage() != until) {
            b.step();
            web.step();
        }
    };
    b.m().get("Home", "sesame99", true, nullptr);
    go(300, Stage::choosing);
    REQUIRE(b.m().stage() == Stage::choosing && b.m().offers_size() == 2 && b.net.wide);
    b.m().choose(1);
    go(3000, Stage::done);
    REQUIRE(b.m().stage() == Stage::done);
    CHECK(b.card.files["MESHABLE/MAPS/North America.pmtiles"] == town() && !web.refused);
    // The line breaks now and then: it goes on where it was.
    const auto want = map::harmless("Africa");
    b.m().get("Home", "sesame99", true, &want);
    web.air.cut_after = 200;
    for (int i = 0; i < 4000 && b.m().stage() != Stage::done; ++i) {
        b.step();
        web.step();
        if (i % 7 == 0 && b.m().stage() == Stage::getting && i < 60) web.air.cut();
    }
    REQUIRE(b.m().stage() == Stage::done);
    CHECK(b.card.files["MESHABLE/MAPS/Africa.pmtiles"] == town() && web.asked > 4);
    // A network that leads nowhere.
    b.m().get("Hotel", "sesame99", true, nullptr);
    for (int i = 0; i < 4000 && b.m().stage() != Stage::failed; ++i)
        b.step(100);
    CHECK(b.m().stage() == Stage::failed && b.m().why() == Why::lost);
}

// ---- whole devices -------------------------------------------------------------------
namespace {
struct Device {
    sim::Phone& phone;
    Maps maps;
    contacts::Store& own;  // the device's own memory
    Device(sim::Phone& p, sim::Street& s, contacts::Store& store) : phone(p), maps(s), own(store) {
        attach();
    }
    void attach() {
        phone.app->attach_places(&maps.viewer);
        phone.app->attach_passing(&maps.pass, &own);
    }
    void tick(std::uint64_t ms) {
        phone.tick(ms);
        maps.work(phone.now);
    }
};
struct Pair {
    sim::Air air;
    sim::Ether ether;
    sim::Street street;
    Website web;
    sim::MemoryStore own_a, own_b;
    sim::Phone a{air, ether, 0x10, contacts::Model::pager},
        b{air, ether, 0x20, contacts::Model::tdeck_plus};
    Device da{a, street, own_a}, db{b, street, own_b};
    sim::LaneAir streams;
    void go(std::uint64_t ms) {
        for (std::uint64_t t = 0; t < ms; t += 20) {
            da.tick(20);
            db.tick(20);
            web.step();
        }
    }
    template <class F>
    bool until(F done, std::uint64_t ms = 60000) {
        for (std::uint64_t t = 0; t < ms && !done(); t += 100)
            go(100);
        return done();
    }
};
}  // namespace

static void hand_over(bool bluetooth, bool lora) {
    Pair p;
    p.da.maps.card.files[town_path] = town();
    p.da.maps.card.files["MESHABLE/IDENT0.DAT"] = {1, 2, 3};
    REQUIRE(sim::pair(p.a, p.b));
    if (bluetooth) p.a.link.streams = p.b.link.streams = &p.streams;
    if (lora) {
        // They meet over LoRa only: the invitation goes that way.
        for (auto* d : {&p.a, &p.b}) {
            d->provision(false);
            sim::home(*d);
        }
        p.da.attach();
        p.db.attach();
        p.go(3000);
        p.a.link.in_range = p.b.link.in_range = false;
    }
    REQUIRE(p.a.choose("Places") && p.a.choose("Maps on the card"));
    p.go(500);
    CHECK(p.a.shows("Old town") && p.a.shows("Get a map") && p.a.shows("Phone or computer"));
    REQUIRE(p.a.choose("Old town"));
    CHECK(p.a.shows("Give it to someone") && p.a.shows("Copy to another card") &&
          p.a.shows("zoom steps"));
    REQUIRE(p.a.choose("Give it to someone"));
    CHECK(p.a.shows("Anyone nearby"));
    const auto name = std::string(p.a.app->state().book.at(0)->card.name.chars.data());
    REQUIRE(p.a.choose(name.c_str()));
    if (bluetooth) {
        CHECK(p.a.shows("Wi-Fi") && p.a.shows("about"));
        REQUIRE(p.a.choose("Bluetooth"));
    }
    auto& giver = p.da.maps.pass.mover;
    auto& taker = p.db.maps.pass.mover;
    REQUIRE(p.until([&] { return giver.stage() == Stage::open; }));
    CHECK(giver.over_bluetooth() == bluetooth && p.a.app->passing_maps());
    CHECK(p.a.shows(bluetooth ? "Waiting for them" : "Wi-Fi  Meshable "));
    // Bluetooth is off while Wi-Fi is on, and only then.
    CHECK(p.a.link.on == (bluetooth || (lora && p.a.app->state().bluetooth && false)));
    REQUIRE(p.b.choose("Places"));
    REQUIRE(p.b.choose("Maps on the card"));
    p.go(3000);
    REQUIRE(p.b.choose("Get Old town"));
    CHECK(p.b.shows("Getting a map"));
    REQUIRE(p.until([&] { return taker.stage() == Stage::done; }));
    CHECK(p.db.maps.card.files[town_path] == town() && p.db.maps.card.files.size() == 1);
    CHECK(p.b.shows("It is on the card."));
    p.go(200);
    CHECK(giver.report().given == 1);
    CHECK(p.a.shows("Given once"));
    CHECK(p.da.maps.net.hosted == (bluetooth ? 0u : 1u));
    // The page is left, and the map is on the list. The offer is not made again.
    p.b.key(contacts::Key::back);
    p.go(500);
    CHECK(p.b.shows("Old town") && !p.b.shows("Get Old town") && !p.b.shows("Getting"));
    REQUIRE(p.a.choose("Stop"));
    p.go(500);
    CHECK(!giver.busy() && p.da.maps.net.state() == Net::State::off);
    CHECK(p.a.link.on == p.a.app->state().bluetooth && p.b.link.on == p.b.app->state().bluetooth);
    if (bluetooth) CHECK(p.a.link.lanes_ended == 1 && p.b.link.lanes_ended == 1);
    CHECK(p.da.maps.card.files.size() == 2);
}

static void typed_key_and_browser() {
    Pair p;
    p.da.maps.card.files[town_path] = town();
    for (auto* d : {&p.a, &p.b}) {
        sim::home(*d);
        REQUIRE(d->choose("Places") && d->choose("Maps on the card"));
    }
    p.go(500);
    REQUIRE(p.a.choose("Old town") && p.a.choose("Give it to someone") &&
            p.a.choose("Anyone nearby"));
    auto& giver = p.da.maps.pass.mover;
    REQUIRE(p.until([&] { return giver.stage() == Stage::open; }));
    CHECK(p.a.shows(giver.key()) && p.a.shows(giver.network()));
    REQUIRE(p.b.choose("Get a map") && p.b.choose("A device nearby"));
    REQUIRE(p.until([&] { return p.b.shows("Meshable "); }, 5000));
    REQUIRE(p.b.choose(giver.network()));
    CHECK(p.b.app->typing() && p.b.shows("The key the other device shows"));
    p.b.type("abc");
    p.b.key(contacts::Key::select);
    CHECK(p.b.shows("3 so far"));
    for (int i = 0; i < 5; ++i)
        p.b.key(contacts::Key::erase);
    p.b.type(giver.key());
    p.b.key(contacts::Key::select);
    REQUIRE(p.until([&] { return p.b.shows("Which one?"); }));
    REQUIRE(p.b.choose("Old town"));
    REQUIRE(p.until([&] { return p.b.shows("It is on the card."); }));
    CHECK(p.db.maps.card.files[town_path] == town() && p.own_b.blobs.empty());
    // The codes for a phone's camera, one after the other.
    REQUIRE(p.a.choose("Show it as a code"));
    CHECK(p.a.shows("1: join"));
    p.a.key(contacts::Key::select);
    CHECK(p.a.shows("2: open the page"));
    p.a.key(contacts::Key::back);
    REQUIRE(p.a.choose("Stop"));
    // To and from a phone or a computer: everything on the card, and new ones.
    REQUIRE(p.a.choose("Phone or computer"));
    REQUIRE(p.until([&] { return giver.stage() == Stage::open; }));
    CHECK(p.a.shows("http://192.168.4.1") && giver.giving().size == 1);
    p.da.maps.card.files["MESHABLE/MAPS/B.pmtiles"] = town();
    REQUIRE(p.a.choose("Stop"));
    // Removing takes two presses.
    p.db.maps.card.files["MESHABLE/MAPS/B.pmtiles"] = town();
    p.b.key(contacts::Key::back);
    p.db.maps.viewer.changed();
    p.go(500);
    REQUIRE(p.b.choose("Old town") && p.b.choose("Remove it"));
    p.go(500);
    CHECK(p.db.maps.card.files.size() == 2 && p.b.shows("for good"));
    p.b.key(contacts::Key::select);
    p.go(500);
    CHECK(p.db.maps.card.files.size() == 1 && !p.b.shows("Old town") && p.b.shows("Removed"));
}

static void continent_by_itself() {
    Pair p;
    p.street.website = &p.web.air;
    p.street.routers = {{"Home", "Sesame 99"}};
    p.web.maps = {{"Europe", town()}, {"North America", town()}};
    p.b.provision(false);
    p.db.attach();
    sim::home(p.b);
    REQUIRE(p.b.choose("Places") && p.b.choose("Maps on the card"));
    p.go(300);
    CHECK(p.b.shows("no map on the card yet"));
    REQUIRE(p.b.choose("Get a map") && p.b.choose("meshable.org"));
    REQUIRE(p.until([&] { return p.b.shows("Home"); }, 5000));
    REQUIRE(p.b.choose("Home"));
    p.b.type("Sesame 99");
    CHECK(p.b.shows("Sesame 99_") && p.b.shows("never on"));
    p.b.key(contacts::Key::select);
    // The region of the radio says where that is: no more questions.
    REQUIRE(p.until([&] { return p.b.shows("It is on the card."); }));
    CHECK(p.db.maps.card.files.count("MESHABLE/MAPS/North America.pmtiles") == 1 &&
          p.db.maps.card.files.size() == 1);
    CHECK(p.own_b.blobs.size() == 1 && p.b.store.blobs.count("homewifi") == 0);
    // The next time the network is known, and the user chooses.
    p.b.boot();
    p.db.attach();
    sim::home(p.b);
    CHECK(!std::strcmp(p.b.app->place_host().home().name, "Home"));
    REQUIRE(p.b.choose("Places") && p.b.choose("Maps on the card"));
    p.go(300);
    REQUIRE(p.b.choose("Get a map") && p.b.choose("meshable.org"));
    REQUIRE(p.until([&] { return p.b.shows("The big picture of"); }));
    REQUIRE(p.b.choose("Europe"));
    // Other pages are open meanwhile; it goes on and says when it is done.
    sim::home(p.b);
    REQUIRE(p.until([&] { return !p.b.app->passing_maps(); }));
    CHECK(p.db.maps.card.files.size() == 2 && p.b.shows("The map is on the card"));
    REQUIRE(p.b.choose("Places") && p.b.choose("Maps on the card"));
    p.go(300);
    REQUIRE(p.b.choose("Get a map") && p.b.choose("Forget the Wi-Fi Home"));
    CHECK(!p.b.app->place_host().home().set() && !p.b.shows("Forget the Wi-Fi"));
    // Not with an empty battery.
    p.b.app->set_battery(5, false);
    REQUIRE(p.b.choose("A device nearby"));
    CHECK(p.b.shows("The battery is too low") && !p.b.app->passing_maps());
}

static void continents() {
    const auto at = [](double lat, double lon) {
        return std::string(places::continent_of(
            {static_cast<std::int32_t>(lat * 1e7), static_cast<std::int32_t>(lon * 1e7)}));
    };
    struct {
        const char* name;
        std::vector<std::pair<double, double>> cities;
    } const all[] = {
        {"North America",
         {{41.9, -87.6},
          {61.2, -149.9},
          {19.4, -99.1},
          {9, -79.5},
          {18.5, -69.9},
          {21.3, -157.9},
          {64.2, -51.7},
          {47.6, -52.7},
          {23.1, -82.4},
          {52.9, -172.9 + 6}}},
        {"South America",
         {{4.7, -74.1}, {-34.6, -58.4}, {-54.8, -68.3}, {-3.7, -38.5}, {10.5, -66.9}, {-12, -77}}},
        {"Europe",
         {{38.7, -9.1},
          {51.5, -0.1},
          {55.7, 37.6},
          {38, 23.7},
          {60.2, 24.9},
          {64.1, -21.9},
          {40.4, -3.7},
          {36.7, -4.4},
          {37.9, 12.5},
          {35.3, 25.1},
          {41.0, 28.9},
          {45, 39}}},
        {"Africa",
         {{30, 31.2},
          {36.8, 10.2},
          {-33.9, 18.4},
          {33.6, -7.6},
          {9, 38.7},
          {-18.9, 47.5},
          {14.7, -17.5},
          {2, 45.3},
          {15.5, 32.5},
          {36.7, 3.1}}},
        {"Asia",
         {{39.9, 32.9},
          {31.8, 35.2},
          {35.7, 139.7},
          {28.6, 77.2},
          {1.35, 103.8},
          {-6.2, 106.8},
          {55, 82.9},
          {21.4, 39.8},
          {41.7, 44.8},
          {14.6, 121},
          {43.1, 131.9},
          {35.2, 33.4}}},
        {"Oceania",
         {{-33.9, 151.2},
          {-36.8, 174.8},
          {-32, 115.9},
          {-9.4, 147.2},
          {-17.7, 178},
          {-17.5, -149.6},
          {-12.5, 130.8}}},
        {"Antarctica", {{-77.8, 166.7}, {-75, -30}}}};
    for (const auto& c : all)
        for (const auto& [lat, lon] : c.cities)
            if (at(lat, lon) != c.name) {
                std::printf("%s: %.1f %.1f is said to be %s\n", c.name, lat, lon,
                            at(lat, lon).c_str());
                CHECK(false);
            }
    // Every region of the radio settings says one of them, or nothing.
    for (const auto& r : contacts::meshtastic::regions)
        if (const auto* c = places::continent_of_region(r.code)) {
            bool known = false;
            for (const auto& one : all)
                known = known || !std::strcmp(one.name, c);
            CHECK(known);
        }
    CHECK(!std::strcmp(places::continent_of_region(1), "North America"));
    CHECK(!places::continent_of_region(13) && !places::continent_of_region(0));
}

int main() {
    invitations();
    by_key();
    networks_near();
    from_the_website();
    hand_over(false, false);
    hand_over(true, false);
    hand_over(false, true);
    typed_key_and_browser();
    continent_by_itself();
    continents();
    return meshable_test::summary("test_mover");
}
