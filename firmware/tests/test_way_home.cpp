// Whole devices whose owner tracks a route and walks back along it (v0.1.260),
// from their pages, with a card, without one, and over a restart.
#include "maps_sim.hpp"
#include "walker.hpp"

using namespace meshable;
using namespace sim;
using contacts::Key;
using places::Way;

namespace {
constexpr const char* now_file = places::way_now;

struct Home : Pair {
    Walker who;
    std::vector<sound::Chime> heard;
    Home() {
        who.way = {{0, 0}, {250, 0}, {250, 300}, {600, 300}};
        CHECK(sim::pair(a, b));
        a.provision(false);
        sim::home(a);
        da.attach();
        walk(3, 0);
        heard.clear();
    }
    Way& way() { return da.maps.way; }
    // So many seconds outside, with a new place every second.
    void walk(int seconds, double moving = 1) {
        for (int i = 0; i < seconds; ++i) {
            if (a.app->finder().wanted(a.now)) a.app->finder().take(who.step(moving), a.now);
            for (int k = 0; k < 5; ++k)
                da.tick(200);
            while (const auto c = a.app->take_chime())
                heard.push_back(*c);
        }
    }
    void to_the_end() {
        while (!who.there())
            walk(1);
    }
    std::string file(const char* path = now_file) {
        const auto f = da.maps.card.files.find(path);
        return f == da.maps.card.files.end() ? "" : std::string(f->second.begin(), f->second.end());
    }
    // The part of the device that is lost when it is switched off.
    void restart() {
        a.boot();
        sim::home(a);
        auto& m = da.maps;
        m.out();
        m.way = {};
        m.ways = {};
        m.ways.attach(&m.way);
        da.attach();
        m.in();
        walk(3, 0);
    }
};

void out_and_back() {
    Home h;
    REQUIRE(h.a.choose("Places"));
    CHECK(h.a.shows("Track my route"));
    h.walk(3, 0);
    REQUIRE(h.a.choose("Track my route"));
    CHECK(h.way().state() == Way::State::recording && h.a.shows("My route"));
    CHECK(h.a.shows("Stop tracking") && !h.a.shows("Take me back"));
    h.walk(200);
    // It goes on when nobody looks, and every page says so.
    h.a.key(Key::back);
    CHECK(h.a.shows("My route") && !h.a.shows("Track my route"));
    h.a.key(Key::back);
    CHECK(h.a.app->tracking() && h.a.shows("tracking"));
    h.to_the_end();
    CHECK(h.way().length() > 850 && h.way().length() < 960);
    CHECK(h.file().find("<cmt>recording</cmt>") != std::string::npos);
    CHECK(h.heard.empty());

    REQUIRE(h.a.choose("Places"));
    REQUIRE(h.a.choose("My route"));
    CHECK(h.a.shows("The start is") && h.a.shows("Kept on the card"));
    REQUIRE(h.a.choose("Take me back"));
    CHECK(h.way().state() == Way::State::following && h.a.shows("The way back"));
    h.who.turn_round();
    h.walk(30);
    CHECK(h.a.shows("to the start") && h.a.shows("Go south") && h.a.shows("straight ahead"));
    CHECK(h.a.shows("In ") && h.a.shows("to the right"));
    // On the map: the line, the arrow, and what comes next.
    REQUIRE(h.a.choose("Show it on the map"));
    CHECK(h.a.app->map_open() && h.a.shows("left"));
    const auto* picture = h.a.app->picture();
    REQUIRE(picture && picture->track && picture->track->size > 3);
    unsigned ahead = 0, done = 0, arrows = 0;
    for (std::size_t i = 0; i < picture->track->size; ++i) {
        ahead += picture->track->dots[i].kind == ui::Track::ahead;
        done += picture->track->dots[i].kind == ui::Track::done;
    }
    for (std::size_t i = 0; i < picture->mark_count; ++i)
        arrows += picture->marks[i].kind == ui::Mark::Kind::onward && picture->marks[i].dy > 90;
    CHECK(ahead > 0 && done > 0 && arrows == 1);
    CHECK(h.heard.empty());

    // Off the way to the east: a sound, and the way back to it.
    const auto corners = h.who.way;
    const double at = h.who.at_m;
    const auto spot = h.who.flat();
    h.who.way = {spot, {spot.first, spot.second + 160}, {spot.first - 120, spot.second}};
    h.who.at_m = 0;
    while (h.who.at_m < 150)
        h.walk(1);
    CHECK((h.heard == std::vector<sound::Chime>{sound::Chime::astray}));
    CHECK(h.a.shows("left"));
    const auto* map = h.a.app->picture();
    REQUIRE(map);
    const std::string lead = map->lead;
    CHECK(map->warn && lead.rfind("Your route: ", 0) == 0 &&
          lead.find(" to the west") != lead.npos);
    h.to_the_end();
    CHECK((h.heard == std::vector<sound::Chime>{sound::Chime::astray, sound::Chime::channel}));
    h.who.way = corners;
    h.who.at_m = at + 120;
    // The battery is changed on the way: it leads on.
    h.walk(60);
    h.restart();
    CHECK(h.way().state() == Way::State::following && h.a.app->tracking());
    h.heard.clear();
    h.to_the_end();
    h.walk(20, 0);
    CHECK(h.way().guide().arrived && !h.a.app->tracking());
    CHECK((h.heard == std::vector<sound::Chime>{sound::Chime::paired}));
    REQUIRE(h.a.choose("Places"));
    REQUIRE(h.a.choose("My route"));
    CHECK(h.a.shows("You are back at the start."));
    CHECK(h.file().find("<cmt>stopped  </cmt>") != std::string::npos);
    // The receiver goes off by itself a while after.
    h.a.key(Key::back);
    h.a.key(Key::back);
    h.walk(150, 0);
    CHECK(!h.a.app->finder().wanted(h.a.now));
}

void without_a_card() {
    Home h;
    h.da.maps.out();
    REQUIRE(h.a.choose("Places"));
    h.walk(3, 0);
    REQUIRE(h.a.choose("Track my route"));
    h.walk(300);
    CHECK(h.a.shows("No card: it is known until"));
    CHECK(h.a.shows("Take me back") && !h.a.shows("Older routes"));
    REQUIRE(h.a.choose("Take me back"));
    h.who.turn_round();
    h.who.at_m = h.who.all() - 300 * h.who.speed;
    h.to_the_end();
    h.walk(10, 0);
    CHECK(h.way().guide().arrived);
    // Another identity on a card that goes in does not take the route away.
    h.da.maps.in();
    h.walk(5, 0);
    CHECK(h.file().find("<trkpt") != std::string::npos);
}

void from_the_map() {
    Home h;
    REQUIRE(h.a.choose("Places"));
    h.walk(3, 0);
    REQUIRE(h.a.choose("Map"));
    h.a.type("t");
    CHECK(h.way().state() == Way::State::recording && h.a.app->map_open());
    CHECK(h.a.shows("Your route is tracked from here."));
    h.walk(200);
    CHECK(h.a.shows("Map"));
    REQUIRE(h.a.app->picture() && h.a.app->picture()->track);
    CHECK(h.a.app->picture()->track->size > 1);
    // The map follows its owner over more than one picture.
    h.to_the_end();
    const auto v = map::view_of(h.who.truth(), 14);
    const auto* p = h.a.app->picture();
    CHECK(std::abs(p->world_x + p->width / 2 - v.x) < p->width / 3);
    h.a.type("t");
    CHECK(!h.a.app->map_open() && h.a.shows("My route"));
    REQUIRE(h.a.choose("Stop tracking"));
    CHECK(h.way().state() == Way::State::stopped && h.a.shows("Go on tracking"));

    // A new one; the old one is among the older ones, and can be taken up again.
    REQUIRE(h.a.choose("Start a new route"));
    CHECK(h.way().state() == Way::State::recording && h.way().length() == 0);
    h.who.turn_round();
    h.walk(120);
    REQUIRE(h.a.choose("Stop tracking"));
    h.walk(3, 0);
    REQUIRE(h.a.choose("Older routes"));
    h.walk(3, 0);
    CHECK(h.a.shows("Older routes") && !h.a.shows("None yet"));
    h.a.key(Key::select);
    h.walk(3, 0);
    CHECK(h.way().copy() && h.way().length() > 850 && h.a.shows("Take me to its end"));
    // Deleting asks first, and the safe answer comes first.
    REQUIRE(h.a.choose("Delete it"));
    CHECK(h.a.shows("Delete this route?"));
    h.a.key(Key::select);
    CHECK(h.way().size() > 1);
    REQUIRE(h.a.choose("Delete it"));
    h.a.key(Key::down);
    h.a.key(Key::select);
    h.walk(3, 0);
    CHECK(h.way().state() == Way::State::none && h.a.shows("Track my route"));
    CHECK(h.da.maps.card.files.size() == 1);
}

// A file that is no route says so; one of somebody else can be followed forth.
void a_file() {
    Home h;
    const auto put = [&](const char* name, const std::string& s) {
        h.da.maps.card.files["MESHABLE/ROUTES/" + std::string(name) + ".gpx"].assign(s.begin(),
                                                                                     s.end());
    };
    put("Bad", "<html>");
    const auto line = [](Point p) {
        char b[96];
        (void)std::snprintf(b, sizeof b, "<trkpt lat=\"%.7f\" lon=\"%.7f\"/>", p.lat * 1e-7,
                            p.lon * 1e-7);
        return std::string(b);
    };
    std::string hill = "<gpx><trk><trkseg>";
    for (const auto& c : h.who.way)
        hill += line(places::moved(h.who.from, c.first, c.second));
    put("Hill", hill + "</trkseg></trk></gpx>");
    REQUIRE(h.a.choose("Places"));
    h.walk(3, 0);
    REQUIRE(h.a.choose("Track my route"));
    REQUIRE(h.a.choose("Delete it"));
    h.a.key(Key::down);
    h.a.key(Key::select);
    REQUIRE(h.a.choose("Older routes"));
    h.walk(2, 0);
    REQUIRE(h.a.choose("Bad"));
    h.walk(2, 0);
    CHECK(h.a.shows("There is no route in this file."));
    REQUIRE(h.a.choose("Hill"));
    h.walk(2, 0);
    REQUIRE(h.a.choose("Take me to its end"));
    h.walk(5);
    CHECK(h.a.shows("Along the route") && h.a.shows("to the end") && h.a.shows("Go north"));
    h.to_the_end();
    h.walk(10, 0);
    CHECK(h.way().guide().arrived);
}

}  // namespace

int main() {
    out_and_back();
    without_a_card();
    from_the_map();
    a_file();
    return meshable_test::summary("test_way_home");
}
