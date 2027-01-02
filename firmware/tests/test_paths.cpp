// The path somebody shares (v0.1.263): the line it travels in, what is told of a
// way and what comes of it on the other side, and whole devices from their pages:
// live over LoRa on both networks and over Bluetooth, followed, kept on the card,
// and its file given to a device nearby.
#include "maps_sim.hpp"
#include "walker.hpp"
#include <algorithm>
#include <random>

using namespace meshable;
using namespace sim;
using contacts::Key;
using contacts::PathTelling;
using contacts::PeoplePaths;
using contacts::TheirPath;
using places::PathNote;
using places::PathPoint;
using places::Point;
using places::Way;
using Stage = map::Mover::Stage;

namespace {
constexpr std::uint32_t morning = 1798646400;  // 2026-12-30 16:00 UTC

contacts::DeviceId id(unsigned n) {
    contacts::DeviceId d{};
    d[0] = static_cast<std::uint8_t>(n);
    return d;
}
void the_line() {
    // Google's own example of an encoded polyline: 38.5, -120.2; 40.7, -120.95.
    places::PathWriter w(1, 0, false);
    CHECK(w.add({{385000000, -1202000000}, 0}) && w.add({{407000000, -1209500000}, 0}));
    CHECK(std::string(w.line()) == "My path: A?@??_p~iF~ps|U?_ulLnnqC?");
    PathNote n{};
    REQUIRE(places::read_path_note(w.line(), n));
    CHECK(n.id == 1 && !n.after && !n.level && !n.gap && !n.last && n.size == 2 &&
          n.points[1].at == Point({407000000, -1209500000}) && !n.points[1].when);

    // What goes in comes out, to a metre and a second; as much as fits.
    std::mt19937 dice{3};
    const auto any = [&](std::int32_t least, std::int32_t most) {
        return std::uniform_int_distribution<std::int32_t>(least, most)(dice);
    };
    std::size_t fewest = 99, most = 0;
    for (int round = 0; round < 20000; ++round) {
        const bool world = round % 4 == 0;
        std::vector<PathPoint> in;
        PathPoint p{{any(-900000000, 900000000), any(-1800000000, 1800000000)},
                    morning + static_cast<std::uint32_t>(any(0, 1000000))};
        const auto name = static_cast<std::uint32_t>(any(1, 0xfffff)),
                   level = static_cast<std::uint32_t>(any(0, 101)),
                   after = round % 5 ? p.when - static_cast<std::uint32_t>(any(0, 200000)) : 0;
        places::PathWriter out(name, after, round % 2, level);
        while (out.add(p)) {
            in.push_back(p);
            if (world) {
                p.at = {any(-900000000, 900000000), any(-1800000000, 1800000000)};
            } else {
                p.at.lat = std::max(-900000000, std::min(900000000, p.at.lat + any(-9000, 9000)));
                p.at.lon =
                    std::max(-1800000000, std::min(1800000000, p.at.lon + any(-12000, 12000)));
            }
            p.when += static_cast<std::uint32_t>(any(0, 200));
        }
        if (round % 3 == 0) out.end();
        CHECK(std::strlen(out.line()) <= PathNote::line_max);
        CHECK(!world ? in.size() >= 12 : in.size() >= 6);
        fewest = std::min(fewest, in.size());
        most = std::max(most, in.size());
        contacts::MessageText text{};
        CHECK(text.assign(out.line()));  // every network carries these signs
        PathNote back{};
        REQUIRE(places::read_path_note(out.line(), back));
        CHECK(back.id == name && back.after == after && back.gap == (round % 2) &&
              back.level == level && back.last == (round % 3 == 0) && back.size == in.size());
        for (std::size_t i = 0; i < in.size(); ++i) {
            CHECK(std::abs(back.points[i].at.lat - in[i].at.lat) <= 50 &&
                  std::abs(back.points[i].at.lon - in[i].at.lon) <= 50);
            CHECK(back.points[i].when == in[i].when);
        }
        char ask[places::PathAsk::line_max + 1];
        places::write_path_ask({name, after}, ask);
        places::PathAsk asked{};
        CHECK(places::read_path_ask(ask, asked) && asked.id == name && asked.since == after);
        CHECK(!places::read_path_note(ask, back) && !places::read_path_ask(out.line(), asked));
        // Cut off, or a sign wrong: never more than places, mostly nothing.
        for (std::string bad : {std::string(out.line()), std::string(ask)}) {
            bad.resize(static_cast<std::size_t>(any(0, static_cast<std::int32_t>(bad.size()))));
            if (!bad.empty() && round % 2)
                bad[static_cast<std::size_t>(any(0, static_cast<std::int32_t>(bad.size()) - 1))] =
                    static_cast<char>(any(1, 255));
            (void)places::read_path_ask(bad.c_str(), asked);
            if (places::read_path_note(bad.c_str(), back))
                for (std::size_t i = 0; i < back.size; ++i)
                    CHECK(back.points[i].at.valid());
        }
    }
    std::printf("%u to %u places in a line\n", static_cast<unsigned>(fewest),
                static_cast<unsigned>(most));
    for (const char* no : {"", "My path: ", "My path: A", "My path: A?@??", "My path is long",
                           "My path: B?@??_p~iF~ps|U?", "My place: 1.00000, 2.00000"})
        CHECK(!places::read_path_note(no, n));
}

// Two sides of a path: one walks and tells, the other has it and asks. What goes
// between them may be lost, either way.
struct Told {
    contacts::MyPlaces mine;
    PathTelling told{};
    PeoplePaths there;
    std::uint64_t now = 1000;
    unsigned lines{}, asks{};
    bool there_hears = true, looking = true;
    double loss = 0;
    std::mt19937 dice{5};
    bool lost() { return !there_hears || std::uniform_real_distribution<double>()(dice) < loss; }

    template <class Trail>
    void second(const Trail& trail) {
        now += 1000;
        char line[PathNote::line_max + 1];
        if (told.next(trail, mine, now, PathTelling::gap_ms, 88, line)) {
            told.sent(now);
            ++lines;
            PathNote n{};
            REQUIRE(places::read_path_note(line, n));
            const bool gone = lost();
            if (!gone) (void)there.put(id(1), n, now);
            told.answered(!gone && !lost(), now);
        }
        const auto* p = there.find(id(1));
        if (p && there.ask_due(*p, looking, now)) {
            ++asks;
            there.asked(id(1), 0, now);
            if (!lost()) told.asked({p->id, p->complete});
        }
    }
    template <class Trail>
    void seconds(const Trail& trail, int n) {
        for (int i = 0; i < n; ++i)
            second(trail);
    }
    // Their page is opened again.
    void open() {
        const auto* p = there.find(id(1));
        if (!p || !there.ask_on_open(*p, now)) return;
        ++asks;
        there.asked(id(1), 0, now);
        if (!lost()) told.asked({p->id, p->complete});
    }
    const TheirPath& path() { return *there.find(id(1)); }
};
// How far the farthest place of the way is from the path that was told.
float farthest(const Way& way, const TheirPath& p, std::uint32_t since = 0) {
    float worst = 0;
    for (std::size_t i = 0; i < way.size(); ++i) {
        if (way[i].when < since) continue;
        float best = 1e9f;
        for (std::size_t k = 1; k < p.size; ++k)
            best = std::min(best, places::beside(way[i].at, p.steps[k - 1].at, p.steps[k].at));
        worst = std::max(worst, best);
    }
    return worst;
}
bool in_order(const TheirPath& p) {
    for (std::size_t i = 1; i < p.size; ++i)
        if (p.steps[i].when < p.steps[i - 1].when) return false;
    return true;
}
unsigned gaps(const TheirPath& p) {
    unsigned n = 0;
    for (std::size_t i = 0; i < p.size; ++i)
        n += p.steps[i].gap;
    return n;
}
void walked(Way& way, Walker& who, Told& t, int seconds, bool telling = true) {
    const contacts::WayTrail trail{way};
    for (int i = 0; i < seconds; ++i) {
        if (telling)
            t.second(trail);
        else
            t.now += 1000;
        (void)way.take(who.step(), t.now, morning + static_cast<std::uint32_t>(t.now / 1000));
    }
}
Walker walker(unsigned seed, int corners, double far = 400) {
    std::mt19937 dice{seed + 100};
    Walker who;
    who.dice.seed(seed);
    who.way = {{0, 0}};
    std::uniform_real_distribution<double> to(-far, far);
    for (int i = 0; i < corners; ++i)
        who.way.push_back({who.way.back().first + to(dice), who.way.back().second + to(dice)});
    return who;
}
// Everything arrives: what is new goes once a minute, once, and nobody asks.
void every_minute() {
    for (unsigned round = 0; round < 30; ++round) {
        auto who = walker(round, 12);
        auto way = std::make_unique<Way>();
        Told t;
        way->start(5, t.now);
        t.told.begin(77, false);
        unsigned minutes = 0;
        while (!who.there()) {
            walked(*way, who, t, 60);
            ++minutes;
        }
        walked(*way, who, t, 70);
        const auto& p = t.path();
        CHECK(!t.asks && t.lines <= minutes + 2 && t.lines >= minutes * 3 / 4);
        CHECK(!p.lacks() && p.level == 88 && in_order(p) && !gaps(p));
        CHECK(farthest(*way, p) < 12 && p.length > way->length() * 0.8f);
        // Standing: a sign of life every quarter of an hour.
        const auto lines = t.lines;
        way->stop();
        t.seconds(contacts::WayTrail{*way}, 3600);
        CHECK(t.lines - lines <= 1);
        std::uint32_t last = 0;
        for (int i = 0; i < 3600; ++i) {
            last = morning + static_cast<std::uint32_t>(t.now / 1000);
            t.second(contacts::PlaceTrail{who.truth(), last});
        }
        CHECK(t.lines - lines >= 3 && t.lines - lines <= 6);
        CHECK(last - p.steps[p.size - 1].when < 1000 && !p.lacks());
    }
}
// Out of reach for a while, and pieces that get lost: it asks for all since the
// last moment it has, gets that and no more, and has it all in the end.
void out_of_reach() {
    unsigned lines = 0, asks = 0;
    for (unsigned round = 0; round < 60; ++round) {
        // Streets with a corner every 40 metres are more than one line holds.
        const bool corners = round % 2;
        auto who = walker(round + 50, corners ? 150 : 30, corners ? 60 : 400);
        auto way = std::make_unique<Way>();
        Told t;
        t.dice.seed(round);
        t.loss = round % 3 * 0.15;
        way->start(5, t.now);
        t.told.begin(77, false);
        walked(*way, who, t, 900);
        const auto before = t.lines;
        const auto since = t.path().complete;
        t.there_hears = false;
        walked(*way, who, t, 2700);
        CHECK(t.lines - before <= 46);  // no more than once a minute, whatever comes back
        t.there_hears = true;
        const auto at_return = t.lines;
        walked(*way, who, t, 600);
        CHECK(t.path().complete > since);
        while (!who.there())
            walked(*way, who, t, 60);
        way->stop();
        t.loss = 0;
        t.seconds(contacts::WayTrail{*way}, 1200);
        const auto& p = t.path();
        CHECK(!p.lacks() && in_order(p) && !gaps(p) && farthest(*way, p) < 16);
        CHECK(p.length > way->length() * 0.8f && p.length < way->length() * 1.02f);
        if (!(round % 3)) {
            // A line a minute, one question, and the 45 minutes that were missed.
            CHECK(t.asks <= 1 && (t.asks == 1 || !corners));
            CHECK(t.lines - at_return < (who.at_m / who.speed - 3600) / 60 + 20);
            asks += t.asks;
            lines += t.lines;
        }
    }
    std::printf("%.1f lines, %.1f questions for a walk with 45 minutes out of reach\n",
                lines / 20.0, asks / 20.0);
}
// The page was closed and the radio off: opened again, it asks for what came since.
void opened_again() {
    auto who = walker(7, 24);
    auto way = std::make_unique<Way>();
    Told t;
    way->start(5, t.now);
    t.told.begin(77, false);
    walked(*way, who, t, 600);
    t.there_hears = t.looking = false;
    walked(*way, who, t, 1500);
    const auto had = t.path();
    t.open();
    CHECK(t.asks == 1 && t.path().complete == had.complete);
    t.there_hears = t.looking = true;
    t.now += 100000;
    t.open();
    walked(*way, who, t, 30);
    CHECK(t.path().complete > had.complete + 1400);
    // Nothing of what was there came again.
    for (std::size_t i = 0; i < had.size; ++i)
        CHECK(t.path().steps[i].at == had.steps[i].at);
    t.open();  // it has just told something: no question
    CHECK(t.asks == 2);
    // Somebody new, or after a restart: the first piece says that more is there.
    t.there.forget(id(1));
    walked(*way, who, t, 200);
    CHECK(t.asks == 3 && !t.path().lacks() && t.path().since() == (*way)[0].when);
    CHECK(farthest(*way, t.path()) < 16);
    // Of a path that is not theirs any more they get all there is.
    t.told.asked({5, morning + 100000});
    char line[PathNote::line_max + 1];
    t.now += 60000;
    REQUIRE(t.told.next(contacts::WayTrail{*way}, t.mine, t.now, 60000, 0, line));
    PathNote n{};
    CHECK(places::read_path_note(line, n) && !n.after && n.points[0].when == (*way)[0].when);
}
void all_at_once() {
    unsigned lines = 0;
    for (unsigned round = 0; round < 30; ++round) {
        auto who = walker(round + 200, 12);
        auto way = std::make_unique<Way>();
        Told t;
        t.loss = round % 2 * 0.3;
        way->start(5, t.now);
        while (!who.there())
            walked(*way, who, t, 60, false);
        way->stop();
        t.told.begin(77, true);
        CHECK(t.told.answering());
        t.seconds(contacts::WayTrail{*way}, 3000);
        const auto& p = t.path();
        CHECK(t.told.over() && p.ended && !p.lacks() && in_order(p));
        CHECK(farthest(*way, p) < (way->length() > 3000 ? 15 : 9));
        CHECK(p.since() == (*way)[0].when);
        CHECK(places::metres(p.steps[p.size - 1].at, (*way)[way->size() - 1].at) < 2);
        if (!(round % 2)) lines += t.lines;
        const auto told = t.lines;
        t.seconds(contacts::WayTrail{*way}, 600);
        CHECK(t.lines == told);
    }
    std::printf("%.1f lines for a finished walk\n", lines / 15.0);
}
void at_home_and_gaps() {
    Walker who;
    who.way = {{0, 0}, {2500, 0}, {2500, 700}, {0, 700}, {0, 0}};
    auto way = std::make_unique<Way>();
    Told t;
    way->start(5, t.now);
    t.told.begin(77, false);
    t.mine.set_home(places::moved(who.from, 1200, 0), 0x80004000u);
    walked(*way, who, t, 700);
    t.now += 300000;  // nothing is heard in a tunnel
    who.at_m += 300;
    while (!who.there())
        walked(*way, who, t, 60);
    way->stop();
    t.seconds(contacts::WayTrail{*way}, 1200);
    const auto& p = t.path();
    for (std::size_t i = 0; i < p.size; ++i)
        CHECK(!t.mine.at_home(p.steps[i].at));  // nobody learns where it is
    CHECK(p.size > 10 && gaps(p) == 2 && !p.lacks());
    // A way that never leaves the zone is not told at all, asked or not.
    for (const bool once : {false, true}) {
        Told quiet;
        quiet.mine.set_home(who.from, 0x80004000u);
        auto near = std::make_unique<Way>();
        Walker inside;
        inside.way = {{0, 0}, {80, 0}, {80, 80}};
        near->start(6, quiet.now);
        quiet.told.begin(78, once);
        quiet.told.asked({});
        walked(*near, inside, quiet, 200);
        near->stop();
        quiet.seconds(contacts::WayTrail{*near}, 100);
        CHECK(near->size() >= 2 && !quiet.lines && !quiet.there.find(id(1)));
        CHECK(quiet.told.over() == once);
    }
}
void being_told() {
    auto made = std::make_unique<PeoplePaths>();
    auto& all = *made;
    // `n` places, 80 s and 100 m apart, from the one with this number on.
    const auto piece = [](std::uint32_t path, int from, int n) {
        PathNote p{};
        p.id = path;
        p.after = from ? morning + static_cast<std::uint32_t>((from - 1) * 80) : 0;
        for (int i = 0; i < n; ++i)
            p.points[p.size++] = {places::moved({430700000, -894000000}, (from + i) * 100.0, 0),
                                  morning + static_cast<std::uint32_t>((from + i) * 80)};
        return p;
    };
    using News = PeoplePaths::News;
    CHECK(all.put(id(1), piece(9, 0, 5), 1000) == News::begun);
    CHECK(all.put(id(1), piece(9, 5, 5), 2000) == News::more);
    // The same piece once more, longer now: in place of it, not behind it.
    CHECK(all.put(id(1), piece(9, 5, 8), 3000) == News::more);
    const auto* p = all.find(id(1));
    REQUIRE(p);
    CHECK(p->size == 13 && std::abs(p->length - 1200) < 5 && !p->lacks());
    CHECK(all.put(id(1), piece(9, 0, 5), 3500) == News::none && p->size == 13);
    CHECK(!all.ask_due(*p, true, 9999999));
    // Some never came: a gap, and what to ask for is known.
    CHECK(all.put(id(1), piece(9, 30, 3), 4000) == News::more);
    CHECK(p->lacks() && p->complete == morning + 12 * 80 && p->steps[13].gap && gaps(*p) == 1);
    CHECK(all.ask_due(*p, false, 4000));
    all.asked(id(1), 0, 4000);
    CHECK(!all.ask_due(*p, true, 60000) && all.ask_due(*p, true, 4000 + 180000));
    float speed = 0;
    unsigned to = 0;
    CHECK(p->moving(speed, to) && std::abs(speed - 1.25f) < 0.05f && to == 0);
    // News in between goes behind; the answer goes where it belongs, piece by piece.
    CHECK(all.put(id(1), piece(9, 33, 1), 5000) == News::more && gaps(*p) == 1);
    CHECK(all.put(id(1), piece(9, 13, 10), 6000) == News::more);
    CHECK(p->lacks() && p->size == 27 && gaps(*p) == 1 && p->steps[23].gap && in_order(*p));
    CHECK(all.put(id(1), piece(9, 23, 11), 7000) == News::more);
    CHECK(!p->lacks() && p->size == 34 && !gaps(*p) && std::abs(p->length - 3300) < 5);
    // Unanswered, it asks less and less, and stops when nobody looks.
    CHECK(all.put(id(1), piece(9, 40, 1), 8000) == News::more);
    unsigned asks = 0;
    for (std::uint64_t t = 8000; t < 3600000; t += 1000)
        if (all.ask_due(*p, false, t)) {
            all.asked(id(1), 0, t);
            ++asks;
        }
    CHECK(asks == 3);
    CHECK(all.ask_due(*p, true, 3600000));
    // Their usual places add nothing to it, unless it is old or over.
    const auto size = p->size;
    all.put(id(1), {440000000, -894000000}, morning + 9000, 9000);
    CHECK(p->size == size && p->id == 9);
    all.put(id(1), {440000000, -894000000}, morning + 9000, 5000000);
    CHECK(p->size == 1 && !p->id);
    all.put(id(1), {440000100, -894000000}, morning + 9060, 5060000);  // a metre: nothing
    CHECK(p->size == 1);
    all.put(id(1), {440010000, -894000000}, morning + 9060, 5060000);
    CHECK(p->size == 2 && p->moving(speed, to) && to == 0 && !p->lacks());
    // A long one is thinned, never at its ends.
    for (int number = 0; number < 60; ++number)
        CHECK(all.put(id(2), piece(5, number * 40, 40), 6000000 + static_cast<unsigned>(number)) !=
              News::none);
    p = all.find(id(2));
    REQUIRE(p);
    CHECK(p->size <= TheirPath::capacity && std::abs(p->length - 239900) < 700);
    CHECK(p->steps[0].when == morning && p->steps[p->size - 1].when == morning + 2399 * 80);
    // One that is nothing but gaps loses its oldest places.
    for (int number = 1; number < 700; ++number)
        all.put(id(2), piece(6, number * 3, 1), 6500000);
    CHECK(p->size <= TheirPath::capacity && p->size > 300 &&
          p->steps[p->size - 1].when == morning + 699 * 3 * 80);
    // Four at a time; the one not heard of for the longest time goes.
    for (unsigned n = 3; n < 6; ++n)
        CHECK(all.put(id(n), piece(n, 0, 3), 7000000 + n) == News::begun);
    CHECK(!all.find(id(1)) && all.find(id(2)) && all.latest()->who == id(5));
    all.forget(id(5));
    CHECK(!all.find(id(5)) && all.latest()->who == id(4));
    all.service(7000000 + PeoplePaths::keep_ms + 10);
    CHECK(!all.latest());
}

// ---- whole devices ------------------------------------------------------------------------
enum class By { bluetooth, meshtastic, meshcore };
struct Outside : Pair {
    Walker who;
    clocks::Clock time_a, time_b;
    explicit Outside(By by) {
        who.way = {{0, 0}, {900, 0}, {900, 700}, {1800, 700}};
        who.noise = 1.5;
        for (auto* d : {&a, &b})
            d->provision(by == By::meshcore);
        CHECK(sim::pair(a, b));
        da.attach();
        db.attach();
        for (auto* t : {&time_a, &time_b}) {
            CHECK(t->set(clocks::Source::computer, morning, a.now));
            t->restore({{-360, clocks::Summer::america}, true, false, false});
        }
        a.app->attach_clock(&time_a);
        b.app->attach_clock(&time_b);
        go(3000);
        if (by != By::bluetooth) a.link.in_range = b.link.in_range = false;
    }
    void walk(int seconds, double moving = 1) {
        for (int i = 0; i < seconds; ++i) {
            if (a.app->finder().wanted(a.now)) a.app->finder().take(who.step(moving), a.now);
            go(1000);
        }
    }
    void reach(bool yes, By by) {
        for (auto* d : {&a, &b}) {
            d->link.in_range = yes && by == By::bluetooth;
            d->mt_radio.in_range = d->mc_radio.in_range = yes;
        }
    }
    const TheirPath* theirs() {
        return b.app->place_data().paths.find(b.app->state().book.at(0)->card.id);
    }
    static const char* friend_of(sim::Phone& p) {
        return p.app->state().book.at(0)->card.name.chars.data();
    }
    std::size_t chats(sim::Phone& p) { return p.app->chat().size(); }
};
void live(By by) {
    Outside o(by);
    const auto before = o.chats(o.b);
    REQUIRE(o.a.choose("Places"));
    o.walk(3, 0);
    REQUIRE(o.a.choose("Share my place"));
    if (by != By::bluetooth || o.a.shows(Outside::friend_of(o.a)))
        REQUIRE(o.a.choose(Outside::friend_of(o.a)));
    CHECK(o.a.shows("Exactly, and the way you walk"));
    REQUIRE(o.a.choose("Exactly, and the way you walk"));
    CHECK(o.a.shows("no map is sent") && !o.a.shows("Once, the way so far"));
    REQUIRE(o.a.choose("For 1 hour"));
    CHECK(o.a.app->tracking() && o.a.shows("Exactly, and the way you walk"));
    o.walk(420);
    const auto* p = o.theirs();
    REQUIRE(p);
    const auto& way = *o.a.app->place_data().ways->way();
    CHECK(p->id && p->size >= 2 && p->length > way.length() - 180);
    // It says so once, and the chat stays what it is.
    CHECK(o.chats(o.b) == before && o.b.shows("tracking") == false);
    o.walk(300);
    p = o.theirs();
    CHECK(p->length > way.length() - 180 && farthest(way, *p) < 200 && !p->lacks());
    const auto* seen = o.b.app->place_data().people.find(o.b.app->state().book.at(0)->card.id);
    REQUIRE(seen);
    CHECK(places::distance(seen->at, o.who.truth()) < 200);
    // On the other device: how they move, and their path on its own map.
    sim::home(o.b);
    REQUIRE(o.b.choose("Places"));
    o.go(1500);
    REQUIRE(o.b.choose(Outside::friend_of(o.b)));
    CHECK(o.b.shows("On the move") && o.b.shows("Their path so far: "));
    REQUIRE(o.b.choose("Show it on the map"));
    CHECK(o.b.shows("Map") && o.b.app->map_open());
    const auto* seen_there = o.b.app->picture();
    REQUIRE(seen_there);
    CHECK(seen_there->theirs && seen_there->theirs->size >= 2 && !seen_there->track);
    o.b.key(Key::back);

    // Follow them: led along to where they are, on and on.
    o.at_b = places::moved(o.who.from, 5, 3);
    o.walk(3);
    REQUIRE(o.b.choose("Follow their path"));
    const auto& led = *o.b.app->place_data().ways->way();
    CHECK(led.state() == Way::State::following && led.forth() && led.copy());
    o.walk(5);
    CHECK(o.b.shows("Along the route") && o.b.shows("to the end") && o.b.shows("Go north"));
    const auto length = led.length();
    o.walk(240);
    CHECK(led.length() > length + 100 && led.state() == Way::State::following);

    // Radio silence for a while: it goes on where it was, with nothing missing.
    o.reach(false, by);
    o.walk(300);
    const auto then = o.theirs()->length;
    o.reach(true, by);
    while (!o.who.there())
        o.walk(60);
    o.walk(400, 0);
    p = o.theirs();
    CHECK(p->length > then + 300 && !p->lacks() && farthest(way, *p) < 30);

    // Kept on the card under their name, a file every program reads.
    sim::home(o.b);
    REQUIRE(o.b.choose("Places"));
    o.go(1500);
    REQUIRE(o.b.choose(Outside::friend_of(o.b)));
    REQUIRE(o.b.choose("Keep it on my card"));
    o.go(3000);
    CHECK(o.b.shows("It is on your card"));
    std::string kept, name;
    for (const auto& [path, bytes] : o.db.maps.card.files)
        if (path.rfind("MESHABLE/ROUTES/", 0) == 0 && path != places::way_now) {
            name = path;
            kept.assign(bytes.begin(), bytes.end());
        }
    CHECK(name.find(Outside::friend_of(o.b)) != name.npos &&
          name.find("2026-12-30 10") != name.npos);
    std::size_t places_kept = 0;
    places::gpx::Reader reader;
    reader.feed(kept.data(), kept.size(),
                [&](Point, std::uint32_t when, bool) { places_kept += when >= morning; });
    CHECK(reader.whole() && reader.copy() && places_kept == p->size);
    CHECK(o.chats(o.b) == before && o.chats(o.a) == 0);
}
// A way that is over, once, from its own page.
void afterwards() {
    Outside o(By::meshtastic);
    REQUIRE(o.a.choose("Places"));
    o.walk(3, 0);
    REQUIRE(o.a.choose("Track my route"));
    while (!o.who.there())
        o.walk(30);
    REQUIRE(o.a.choose("Stop tracking"));
    const auto& way = *o.a.app->place_data().ways->way();
    REQUIRE(o.a.choose("Share it with someone"));
    CHECK(o.a.shows("Share your path with"));
    REQUIRE(o.a.choose(Outside::friend_of(o.a)));
    REQUIRE(o.a.choose("Once, the way so far"));
    CHECK(o.until([&] { return o.theirs() && o.theirs()->ended; }, 300000));
    const auto* p = o.theirs();
    REQUIRE(p);
    CHECK(farthest(way, *p) < 9 && p->size >= 4 && way.state() == Way::State::stopped);
    o.go(120000);
    CHECK(!o.a.app->sharing_place());  // it ends by itself
    sim::home(o.b);
    REQUIRE(o.b.choose("Places"));
    o.go(1500);
    REQUIRE(o.b.choose(Outside::friend_of(o.b)));
    CHECK(o.b.shows("Their path: ") && !o.b.shows("On the move"));
}
// The file itself, to a device nearby: over Wi-Fi, over Bluetooth, and by card.
void the_file(bool bluetooth) {
    Outside o(By::bluetooth);
    if (bluetooth) o.a.link.streams = o.b.link.streams = &o.streams;
    REQUIRE(o.a.choose("Places"));
    o.walk(3, 0);
    REQUIRE(o.a.choose("Track my route"));
    o.walk(300);
    REQUIRE(o.a.choose("Stop tracking"));
    o.walk(3, 0);
    REQUIRE(o.a.choose("Give its file to someone near"));
    CHECK(o.a.shows("Give the route to") && o.a.shows("Copy to another card"));
    o.a.key(Key::back);
    CHECK(o.a.shows("My route"));  // back where it came from
    REQUIRE(o.a.choose("Give its file to someone near"));
    REQUIRE(o.a.choose(Outside::friend_of(o.a)));
    if (bluetooth) REQUIRE(o.a.choose("Bluetooth"));
    CHECK(o.a.shows("Giving a route"));
    const auto last = [&] {
        const auto& chat = o.b.app->chat();
        return chat.size() ? std::string(chat.at(chat.size() - 1)->text.chars.data())
                           : std::string();
    };
    REQUIRE(o.until([&] { return last().rfind("Route to get: 2026-12-30 10", 0) == 0; }));
    CHECK(last().find(".gpx") == std::string::npos);
    sim::home(o.b);
    REQUIRE(o.b.choose("Places"));
    REQUIRE(o.b.choose("Maps on the card"));
    REQUIRE(o.b.choose("Get 2026-12-30"));
    CHECK(o.b.shows("Getting a route"));
    REQUIRE(o.until([&] { return o.db.maps.pass.mover.stage() == Stage::done; }));
    const auto& given = o.da.maps.card.files[places::way_now];
    const auto& name = std::string(o.a.app->place_data().ways->way()->name());
    CHECK(!given.empty() && o.db.maps.card.files["MESHABLE/ROUTES/" + name + ".gpx"] == given);
    o.go(1000);
    // It is among the older routes there, and leads.
    sim::home(o.b);
    REQUIRE(o.b.choose("Places"));
    REQUIRE(o.b.choose("Track my route"));
    REQUIRE(o.b.choose("Delete it"));
    REQUIRE(o.b.choose("Delete it"));
    REQUIRE(o.b.choose("Older routes"));
    o.go(1000);
    REQUIRE(o.b.choose("2026-12-30 10"));
    o.go(1000);
    REQUIRE(o.b.choose("Take me to its end"));
    CHECK(o.b.app->place_data().ways->way()->state() == Way::State::following);
}
// An older map device, or anything else, asks for what is given.
void what_it_is_called() {
    map::Item now{};
    std::strcpy(now.path, places::way_now);
    std::strcpy(now.as, "2026-12-30 1005");
    now.bytes = 4000;
    CHECK(std::string(map::title_of(now).data()) == "2026-12-30 1005.gpx");
    char path[map::path_max];
    map::place_for(map::title_of(now), 1, path);
    CHECK(std::string(path) == "MESHABLE/ROUTES/2026-12-30 1005.gpx");
    map::place_for(map::title_of(now), 3, path);
    CHECK(std::string(path) == "MESHABLE/ROUTES/2026-12-30 1005 3.gpx");
    // Whatever it is called, it stays in its folder and is still a route.
    const auto odd = map::name_for("../../x/%2e%2e/a very long name of a route in the hills.GPX");
    map::place_for(odd, 1, path);
    CHECK(std::string(path).rfind("MESHABLE/ROUTES/", 0) == 0 &&
          std::string(path).find('/', 16) == std::string::npos && map::is_route(path));
    map::Invite i{};
    i.name = map::title_of(now);
    std::strcpy(i.size, "4 kB");
    i.bluetooth = true;
    char line[map::Invite::line_max + 1];
    map::write_invite(i, line, sizeof line);
    CHECK(std::string(line) == "Route to get: 2026-12-30 1005, 4 kB. Over Bluetooth");
    map::Invite back{};
    CHECK(map::read_invite(line, back) && back.route() && back.name == i.name);
}

}  // namespace

int main() {
    the_line();
    every_minute();
    out_of_reach();
    opened_again();
    all_at_once();
    at_home_and_gaps();
    being_told();
    what_it_is_called();
    live(By::meshtastic);
    live(By::meshcore);
    live(By::bluetooth);
    afterwards();
    the_file(false);
    the_file(true);
    return meshable_test::summary("test_paths");
}
