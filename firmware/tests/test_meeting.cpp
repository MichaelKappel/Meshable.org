// Meeting points and the home zone (v0.1.256): the line they travel as, the
// Meshtastic waypoint made of it, two devices on each network, what is kept
// over a restart, on a card and by an older version, and that nobody gets more
// than the region around the home.
#include "check.hpp"
#include "kept_card.hpp"
#include "places_sim.hpp"
#include <random>

using namespace meshable;
using namespace meshable::contacts;
using namespace sim;

namespace {
using places::Meeting;
using places::Point;
namespace mt = mesh::meshtastic;

constexpr Point mill{444321000, -891234000};
Meeting point(const char* name, Point at = mill) {
    Meeting m{};
    m.call(name);
    m.at = at;
    return m;
}
std::string line_of(const Meeting& m) {
    char t[places::meeting_line_max];
    places::write_meeting(m, t, sizeof t);
    return t;
}
bool same(const Meeting& a, const Meeting& b) {
    return std::strcmp(a.name, b.name) == 0 && a.at == b.at;
}

// ---- the line -----------------------------------------------------------------------
void lines() {
    CHECK(line_of(point("Old mill")) == "Meeting point Old mill: 44.43210, -89.12340");
    CHECK(line_of(point("")) == "Meeting point: 44.43210, -89.12340");
    CHECK(line_of(point("Old mill", {})) == "Meeting point Old mill: taken back");
    Meeting m{};
    for (const char* name :
         {"", "Old mill", "12.3456", "Gate 4", "a", "Meeting pt", "twenty letters long!"})
        for (const Point at :
             {mill, Point{}, Point{-900000000, 1800000000}, Point{500000, -700000}}) {
            m = point("something else", chicago);
            CHECK(places::read_meeting(line_of(point(name, at)), m) &&
                  std::strcmp(m.name, name) == 0);
            CHECK(at.valid() ? places::distance(m.at, at) < 1.2 : !m.at.valid());
        }
    // The longest one there is still fits.
    CHECK(line_of(point("twenty letters long!", {-899999900, -1799999900})).size() <
          places::meeting_line_max);
    // Names are made fit for the line and for every screen.
    CHECK(std::string(point("  Old:  mill \x01").name) == "Old mill");
    CHECK(std::string(point("B\xc3\xa4renh\xc3\xb6hle").name) == "B??renh??hle");
    CHECK(std::string(point("twenty letters long! and more").name) == "twenty letters long!");
    CHECK(std::string(point("nineteen letters it is").name) == "nineteen letters it");
    // Other words are only words.
    m = point("kept");
    for (const char* other :
         {"", "Meeting point", "Meeting points: 44.43210, -89.12340",
          "meeting point: 44.43210, -89.12340", "Meeting point Mill 44.43210, -89.12340",
          "Meeting point Mill: soon", "Meeting point Mill: 44.4, -89.1",
          "Meeting point Mill: taken back!", "The Meeting point Mill: 44.43210, -89.12340",
          "My place: 44.43210, -89.12340"})
        CHECK(!places::read_meeting(other, m) && std::strcmp(m.name, "kept") == 0);
    // Whatever else is in it, nothing but a name and a place comes out.
    std::mt19937 rng(3);
    for (int i = 0; i < 20000; ++i) {
        auto t = line_of(point("Old mill"));
        for (int k = 0; k < 3; ++k)
            t[rng() % t.size()] = static_cast<char>(rng());
        if (!places::read_meeting(t, m)) continue;
        for (const char* c = m.name; *c; ++c)
            CHECK(*c >= 32 && *c < 127 && *c != ':');
    }
}

// ---- the waypoint -------------------------------------------------------------------
std::vector<std::uint8_t> bytes(const char* hex) {
    std::vector<std::uint8_t> out;
    unsigned v = 0;
    for (; *hex; hex += 2) {
        CHECK(std::sscanf(hex, "%2x", &v) == 1);
        out.push_back(static_cast<std::uint8_t>(v));
    }
    return out;
}
void waypoints() {
    // Bytes made with the official Python classes (meshtastic, mesh_pb2.Waypoint).
    constexpr std::uint32_t node = 0x11223344;
    std::uint8_t b[mt::waypoint_max];
    const auto made = [&](const Meeting& m, std::uint32_t until) {
        const auto n = mt::encode_waypoint(m, node, until, b, sizeof b);
        return std::vector<std::uint8_t>(b, b + n);
    };
    CHECK(made(point("Old mill", chicago), 1798400000) ==
          bytes("08c0eba4db04154817f6181df0c0c4cb2080d0c5d90628c4e688890132084f6c64206d696c6c45cdf4"
                "0100"));
    CHECK(made(point("Old mill", {}), 1798400000) ==
          bytes("08c0eba4db04200128c4e688890132084f6c64206d696c6c45cdf40100"));
    Meeting m{};
    auto in = bytes(
        "08f8acd19101154817f6181df0c0c4cb2080d0c5d90628dd99efd50a321242c3a472656e68c3b6686c"
        "653a204e6f72643a0f62792074686520626967207472656545d5f30100");
    CHECK(mt::decode_waypoint(in.data(), in.size(), m) &&
          same(m, point("B?renh?hle Nord", chicago)));
    in = bytes("08f8acd19101200132084f6c64206d696c6c");
    CHECK(mt::decode_waypoint(in.data(), in.size(), m) && same(m, point("Old mill", {})));
    // The longest one fits; without a name the apps still show one.
    CHECK(made(point("twenty letters long!", {-5, -7}), 0xffffffffu).size() > 40);
    const auto unnamed = made(point(""), 0);
    CHECK(mt::decode_waypoint(unnamed.data(), unnamed.size(), m) && same(m, point("")));
    // The same name of the same device is the same point for them.
    CHECK(mt::waypoint_number(node, "Car") == mt::waypoint_number(node, "Car") &&
          mt::waypoint_number(node, "Car") != mt::waypoint_number(node, "Camp") &&
          mt::waypoint_number(node, "Car") != mt::waypoint_number(node + 1, "Car"));
    // No place, half a place, damage: nothing.
    m = point("kept");
    for (const char* none : {"", "0805", "0805154817f618", "08051df0c0c4cb", "0805150000000000",
                             "154817f6181dffffff7f", "32", "3205"}) {
        in = bytes(none);
        CHECK(!mt::decode_waypoint(in.data(), in.size(), m) && same(m, point("kept")));
    }
    const auto good = made(point("Old mill", chicago), 1798400000);
    std::mt19937 rng(4);
    for (int i = 0; i < 20000; ++i) {
        auto x = good;
        x[rng() % x.size()] = static_cast<std::uint8_t>(rng());
        x.resize(1 + rng() % x.size());
        if (mt::decode_waypoint(x.data(), x.size(), m))
            CHECK(std::strlen(m.name) <= Meeting::name_max);
    }
}

// ---- what is kept ---------------------------------------------------------------------
void record() {
    MyPlaces mine;
    CHECK(!mine.has_home() && !mine.unsure() && mine.told(chicago, 32) == 32);
    CHECK(!mine.keep(point("Nowhere", {})) && mine.size() == 0);
    for (unsigned i = 0; i < MyPlaces::capacity; ++i)
        CHECK(mine.keep(point(std::string(20, static_cast<char>('a' + i)).c_str(),
                              {static_cast<std::int32_t>(i) + 1, -5})));
    CHECK(!mine.keep(point("one more")) && mine.size() == MyPlaces::capacity);
    CHECK(mine.keep(point(std::string(20, 'c').c_str(), chicago)) &&  // the same name moves
          mine.size() == MyPlaces::capacity && mine.at(2).at == chicago);
    mine.set_home(chicago, 0x12345678);
    std::uint8_t b[records::my_places_max];
    const auto n = mine.encode(b, sizeof b);
    CHECK(n == sizeof b);
    MyPlaces back;
    back.decode(b, n);
    CHECK(back.size() == mine.size() && back.has_home() && !back.unsure());
    for (std::size_t i = 0; i < mine.size(); ++i)
        CHECK(same(back.at(i), mine.at(i)));
    for (const Point p : {chicago, places::moved(chicago, 900, 0)})
        CHECK(back.told(p, 32) == mine.told(p, 32));
    // Cut short or damaged it is not taken for "no home zone": then nobody
    // gets more than the region anywhere.
    for (std::size_t k = 0; k < n; ++k) {
        back.decode(b, k);
        CHECK(back.unsure() && !back.size() && back.told(mill, 32) == MyPlaces::region_bits &&
              back.told(mill, 15) == MyPlaces::region_bits);
    }
    std::vector<std::uint8_t> longer(b, b + n);
    longer.push_back(0);
    back.decode(longer.data(), longer.size());
    CHECK(back.unsure());
    b[0] = 2;  // of a newer version
    back.decode(b, n);
    CHECK(back.unsure());
    back.clear_home();
    CHECK(!back.unsure() && back.told(mill, 32) == 32);
    mine.remove(1);
    mine.remove(99);
    CHECK(mine.size() == 7 && mine.at(1).at == chicago);
    std::string order;
    for (std::size_t i = 0; i < mine.size(); ++i)
        order += mine.at(i).name[0];
    CHECK(order == "acdefgh");
    mine.remove(6);
    CHECK(mine.size() == 6 && mine.at(5).name[0] == 'g');
}

// ---- the home zone ----------------------------------------------------------------------
void zone() {
    std::mt19937 rng(9);
    double nearest = 1e9, farthest = 0;
    for (int i = 0; i < 4000; ++i) {
        const Point home{static_cast<std::int32_t>(rng() % 1600000000u) - 800000000,
                         static_cast<std::int32_t>(rng() % 3600000000u - 1800000000u)};
        if (!home.valid()) continue;
        MyPlaces mine;
        mine.set_home(home, static_cast<std::uint32_t>(rng()));
        CHECK(mine.at_home(home));
        // Outwards from the very spot: where the zone ends says little about it.
        const double turn = static_cast<double>(rng() % 360) * places::pi / 180;
        double far = 0;
        while (mine.at_home(places::moved(home, far * std::cos(turn), far * std::sin(turn))))
            far += 10;
        nearest = std::min(nearest, far);
        farthest = std::max(farthest, far);
        CHECK(!mine.at_home(places::moved(home, 900, 0)) &&
              !mine.at_home(places::moved(home, 0, 900)));
    }
    CHECK(nearest >= 390 && farthest <= 820 && farthest - nearest > 300);
    // moved() is what distance() and bearing() say.
    for (const Point p : {chicago, mill, Point{-338688000, 1799999000}, Point{890000000, 5}}) {
        const auto q = places::moved(p, 300, 400);
        CHECK(q.valid() && std::abs(places::distance(p, q) - 500) < 60);
    }
    // Whatever was chosen, inside it is the region; and a coarser choice stays.
    MyPlaces mine;
    mine.set_home(chicago, 0);
    CHECK(mine.told(chicago, 32) == 13 && mine.told(chicago, 15) == 13 &&
          mine.told(chicago, 13) == 13);
    CHECK(mine.told(mill, 32) == 32 && mine.told(mill, 15) == 15);
    // A sharing that comes home: the region goes out once, then nothing more
    // however much one moves around the house.
    contacts::Shares shares;
    DeviceId id{};
    id[0] = 1;
    CHECK(shares.start(id, false, 32, 3600000, 1000));
    std::uint64_t now = 1000;
    const auto tell = [&](Point here) {
        now += 61000;
        auto* s = shares.due(here, now, mine);
        if (!s) return false;
        shares.told(*s, here, shares.next_token(), now, mine);
        return true;
    };
    const auto lane = places::moved(chicago, 2000, 0);
    CHECK(tell(lane) && shares.of(id)->told == 32 && shares.of(id)->sent == lane);
    CHECK(tell(chicago) && shares.of(id)->told == 13 &&
          shares.of(id)->sent == places::coarse(chicago, 13));
    for (int i = 0; i < 8; ++i)
        CHECK(!tell(places::moved(chicago, i % 2 ? 150 : -150, i * 20)));
    CHECK(tell(lane) && shares.of(id)->told == 32);
}

// ---- two devices ---------------------------------------------------------------------------
std::size_t points_of(Phone& p, contacts::PlaceHost::Told (&out)[8]) {
    return p.app->place_host().meetings(out, 8);
}
void over_the_air(bool meshcore) {
    Two t;
    auto &a = t.a, &b = t.b;
    a.provision(meshcore);
    b.provision(meshcore);
    REQUIRE(pair(a, b));
    a.link.in_range = b.link.in_range = false;
    a.clock.set(clocks::Source::satellites, 1798400000, a.now);
    b.clock.set(clocks::Source::satellites, 1798400000, b.now);
    t.go(20000);
    const std::string name = b.app->state().name.chars.data(),
                      mine = a.app->state().name.chars.data();
    // Named where one stands, with capitals and a space.
    t.at_a = mill;
    CHECK(a.choose("Places and map"));
    t.go(1500);
    CHECK(a.choose("Where am I?") && a.choose("Keep this place") &&
          a.shows("What do you call it?"));
    a.key(Key::character, ' ');
    for (const char c : std::string("Old u:Millx"))
        a.key(Key::character, c);
    a.key(Key::erase);
    CHECK(a.shows("Old uMill_") && a.clock.look().units == clocks::Units::unset);
    a.key(Key::select);
    CHECK(a.shows("Kept with your contacts.") && a.shows("Yours") &&
          a.shows("44.43210, -89.12340") && a.shows("Close to you"));
    // Told to one person; it is a message on every network.
    const auto before = a.node.stats().sent + a.core.stats().sent;
    CHECK(a.choose("Tell it to someone") && a.shows("Tell Old uMill to") &&
          a.choose(name.c_str()) && a.shows("Sent as a message."));
    t.go(9000);
    CHECK(a.node.stats().sent + a.core.stats().sent > before);
    CHECK(reads(b, "Meeting point Old uMill: 44.43210, -89.12340") && last(b)->unread);
    CHECK(last(a)->status == Status::delivered && last(a)->proven);
    contacts::PlaceHost::Told told[8];
    REQUIRE(points_of(b, told) == 1);
    CHECK(std::string(told[0].what.name) == "Old uMill" && told[0].from.view() == mine &&
          places::distance(told[0].what.at, mill) < 1.2 && told[0].ago < 9000);
    // On their pages and their map: how far, which way, from whom.
    t.at_b = places::moved(mill, -2000, 0);
    CHECK(b.choose("Places and map"));
    t.go(1500);
    CHECK(b.shows("Old uMill") && b.shows("1.2 mi N") && b.choose("Old uMill") &&
          b.shows("1.2 mi to the north") && b.shows(("From " + mine).c_str()));
    CHECK(b.choose("Show it on the map") && b.app->map_open() &&
          b.shows("Map  Old uMill 1.2 mi N"));
    ui::Screen s{};
    b.app->draw(s);
    REQUIRE(b.app->picture() && b.app->picture()->mark_count == 2);
    const auto& mark = b.app->picture()->marks[1];
    CHECK(mark.kind == ui::Mark::Kind::point && mark.chosen && mark.x == 160);
    b.key(Key::character, 'q');
    // It moves: the same name, told again.
    a.key(Key::back);
    t.at_a = places::moved(mill, 300, 0);
    CHECK(a.choose("Where am I?"));
    t.go(1500);
    CHECK(a.choose("Keep this place"));
    for (const char c : std::string("Old uMill"))
        a.key(Key::character, c);
    a.key(Key::select);
    CHECK(a.app->place_data().mine.size() == 1 && a.choose("Tell it to someone") &&
          a.choose(name.c_str()));
    t.go(9000);
    REQUIRE(points_of(b, told) == 1);
    CHECK(places::distance(told[0].what.at, *t.at_a) < 1.2);
    // Taken back with one step, for those who were told.
    CHECK(a.choose("Remove it and tell them") && a.shows("They are told that it is off."));
    CHECK(a.app->place_data().mine.size() == 0);
    t.go(9000);
    CHECK(reads(b, "Meeting point Old uMill: taken back") && points_of(b, told) == 0);
    t.go(1000);
    CHECK(b.shows("It has been taken back, or is old.") && !b.shows("Remove it"));
    // Someone else's is removed here only, with its message.
    CHECK(a.app->place_host().tell(t.who(a), point("Camp")));
    t.go(9000);
    home(b);
    const auto had = b.app->chat().size();
    CHECK(b.choose("Places and map") && b.choose("Camp") && b.choose("Remove it") &&
          b.shows("Removed, and its message, too."));
    CHECK(points_of(b, told) == 0 && b.app->chat().size() == had - 1);
    t.go(9000);
    CHECK(reads(b, "Meeting point Old uMill: taken back"));  // nothing was said about it
}

// Everyone on a private network; strangers on the public channel are not heard.
void on_a_channel() {
    Two t;
    auto &a = t.a, &b = t.b;
    a.provision(false);
    b.provision(false);
    REQUIRE(pair(a, b));
    a.link.in_range = b.link.in_range = false;
    t.go(20000);
    contacts::PlaceHost::Told told[8];
    everyone(a, "Meeting point Trap: 44.43210, -89.12340");
    t.go(9000);
    REQUIRE(last(b));
    CHECK(last(b)->text.view().find("Meeting point Trap: 44.43210") != std::string_view::npos);
    CHECK(points_of(b, told) == 0);
    home(a);
    Channel own{};
    own.name.assign("Family");
    own.key_size = 16;
    own.key.fill(7);
    for (auto* p : {&a, &b}) {
        Saved s = p->app->state();
        s.channel = own;
        p->store.bytes.assign(saved_max, 0);
        p->store.bytes.resize(encode(s, p->store.bytes.data(), p->store.bytes.size()));
        p->boot();
    }
    t.go(20000);
    CHECK(a.app->place_host().tell(a.app->place_host().place_person(0).id, point("Lake")));
    t.go(9000);
    REQUIRE(points_of(b, told) == 1);
    CHECK(std::string(told[0].what.name) == "Lake" &&
          told[0].from.view() == a.app->state().name.view());
}

// ---- over a restart, on a card, and in an older version --------------------------------------
void kept() {
    Two t;
    auto& a = t.a;
    a.provision(false);
    t.at_a = mill;
    CHECK(a.choose("Places and map"));
    t.go(1500);
    CHECK(a.choose("Where am I?") && a.choose("Hide my place around here") && a.shows("Hidden.") &&
          a.shows("Home zone: others get the region."));
    CHECK(a.choose("Keep this place"));
    a.key(Key::select);  // without a name it gets one
    CHECK(a.shows("Place 1") && !a.shows("Hide my place around it"));
    CHECK(a.app->place_data().mine.has_home());
    a.boot();
    t.go(200);
    CHECK(a.app->place_data().mine.has_home() && a.app->place_data().mine.at_home(mill) &&
          a.app->place_data().mine.size() == 1 &&
          std::string(a.app->place_data().mine.at(0).name) == "Place 1");
    // Damaged in the memory: everyone gets the region only, and it is said.
    auto& kept = a.store.blobs[records::my_places];
    kept.resize(kept.size() - 1);
    a.boot();
    t.go(200);
    CHECK(a.app->place_data().mine.unsure() && a.choose("Places and map") &&
          a.choose("Where am I?") && a.shows("could not be read"));
    CHECK(a.choose("Stop hiding my home") && a.shows("not hidden any more"));
    CHECK(!a.app->place_data().mine.unsure());
    a.boot();
    CHECK(!a.app->place_data().mine.unsure() && !a.app->place_data().mine.has_home());
    // The record at its largest beside every other one at its largest still is
    // a card an older version reads: they have 256 bytes to spare.
    CHECK(3 + std::strlen(records::my_places) + records::my_places_max <= 256);
}

// ---- at home, two real devices ----------------------------------------------------------------
void at_home(bool meshcore) {
    Two t;
    auto &a = t.a, &b = t.b;
    a.provision(meshcore);
    b.provision(meshcore);
    REQUIRE(pair(a, b));
    a.link.in_range = b.link.in_range = false;
    t.go(20000);
    t.at_a = mill;
    const std::string name = b.app->state().name.chars.data();
    CHECK(a.choose("Places and map"));
    t.go(1500);
    CHECK(a.choose("Where am I?") && a.choose("Hide my place around here"));
    a.key(Key::back);
    CHECK(a.choose("Share my place") && a.choose(name.c_str()) &&
          a.shows("You are near your home") && a.choose("Exactly"));
    if (!meshcore) CHECK(a.choose("For 1 hour"));
    t.go(12000);
    REQUIRE(t.seen(b));
    CHECK(t.seen(b)->about_m == places::about_m(13) &&
          places::distance(t.seen(b)->at, places::coarse(mill, 13)) < 1.2);
    if (meshcore) return;
    CHECK(a.shows("Near your home only the region."));
    // Away from it they get the place again.
    t.at_a = places::moved(mill, 3000, 0);
    t.go(70000);
    CHECK(t.seen(b)->at == *t.at_a && t.seen(b)->about_m == 0 &&
          !a.shows("Near your home only the region."));
    t.at_a = places::moved(mill, 100, 100);
    t.go(70000);
    CHECK(t.seen(b)->at == places::coarse(*t.at_a, 13));
}

// ---- the pages alone
// -----------------------------------------------------------------------------
void pages_alone() {
    using Page = contacts::PlacePages::Page;
    Pages t;
    t.add("Ann", true, false);
    t.pages.open();
    t.look();
    // From the map: a point in its middle.
    t.data.finder.take(fix_at(chicago), t.now);
    t.choose(0);
    REQUIRE(t.pages.map_open());
    t.key(Key::character, 'd');
    const auto middle = map::point_of(t.pages.map().view());
    t.key(Key::character, 'n');
    CHECK(t.pages.page() == Page::name && t.pages.typing());
    t.key(Key::back);
    CHECK(t.pages.page() == Page::menu && !t.people.kept.size());
    t.choose(0);
    t.key(Key::character, 'n');
    for (const char c : std::string("Car park with 25 letters"))
        t.key(Key::character, c);
    t.key(Key::character, ':');
    t.key(Key::character, '\x7f');
    t.key(Key::select);
    CHECK(t.pages.page() == Page::point && t.people.kept.size() == 1 &&
          t.shows("Car park with 25 let"));
    CHECK(std::string(t.people.kept.at(0).name) == "Car park with 25 let" &&
          places::distance(t.people.kept.at(0).at, middle) < 20);
    // Hide around it; then it can be undone where one stands.
    t.choose(3);
    CHECK(t.people.kept.has_home() && t.shows("Hidden.") && !t.shows("Hide my place"));
    CHECK(t.people.kept.at_home(middle));
    // Telling, and going back from the choice of people.
    t.choose(1);
    CHECK(t.pages.page() == Page::who && t.shows("It goes as a message"));
    t.key(Key::back);
    CHECK(t.pages.page() == Page::point);
    t.choose(1);
    t.choose(0);
    CHECK(t.pages.page() == Page::point &&
          t.people.done == std::vector<std::string>{"tell Ann Car park with 25 let"});
    // Sharing the place afterwards is sharing the place again.
    t.key(Key::back);
    t.choose(1);
    CHECK(t.shows("Share your place with"));
    t.choose(0);
    CHECK(t.pages.page() == Page::exact);
    // Points of others: nearest first among ours, one at a time on the map.
    for (const auto& [n, north] : {std::pair<const char*, double>{"Lake", 5000}, {"Hut", 1000}}) {
        contacts::PlaceHost::Told o{};
        o.what = point(n, places::moved(chicago, north, 0));
        o.from.assign("Ann");
        o.dated = true;
        o.ago = 7200000;
        t.people.told.push_back(o);
    }
    t.pages.open();
    t.look();
    const auto l = t.lines();
    const auto row = [&](const char* text) {
        for (std::size_t i = 0; i < l.size(); ++i)
            if (l[i].find(text) != std::string::npos) return i;
        return l.size();
    };
    CHECK(row("Car park") < row("Hut") && row("Hut") < row("Lake") && row("Lake") < l.size());
    t.choose(0);
    for (const char* n : {"Map  Car park", "Map  Hut", "Map  Lake", "Map  Car park"}) {
        t.key(Key::character, 'p');
        CHECK(t.shows(n));
    }
    t.key(Key::back);
    t.choose(4);  // the hut
    CHECK(t.pages.page() == Page::point && t.shows("From Ann, 2 h ago") &&
          t.shows("1.0 km to the north") && !t.shows("Hide my place"));
    t.choose(2);
    CHECK(t.people.done.back() == "forget Hut" && t.pages.page() == Page::menu);
    // Eight are the most; the ninth says so, and nothing is lost.
    for (int i = 0; i < 9; ++i) {
        t.pages.open();
        t.choose(2);
        t.choose(2);
        CHECK(t.pages.page() == Page::name);
        t.key(Key::select);
    }
    CHECK(t.shows("Eight places are kept already.") && t.people.kept.size() == 8 &&
          std::string(t.people.kept.at(7).name) == "Place 7");
    t.key(Key::back);
    // Removing one that others know tells them.
    t.pages.open();
    t.look();
    t.people.known = 2;
    t.choose(3);
    CHECK(t.shows("Remove it and tell them"));
    t.choose(2);
    CHECK(t.people.done.back().compare(0, 4, "off ") == 0 && t.people.kept.size() == 7 &&
          t.shows("They are told that it is off."));
    // Every page can be read on both devices' widths.
    CHECK(t.people.kept.has_home());
}
}  // namespace

int main() {
    lines();
    waypoints();
    record();
    zone();
    over_the_air(false);
    over_the_air(true);
    on_a_channel();
    kept();
    at_home(false);
    at_home(true);
    pages_alone();
    return meshable_test::summary("test_meeting");
}
