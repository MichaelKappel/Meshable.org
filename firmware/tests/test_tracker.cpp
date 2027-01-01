// The tracker without a screen (v0.1.264): its words, its log in flash, and whole
// ones beside whole Pagers: paired and set up from there, telling its places on
// both networks and over Bluetooth, asked for what was missed, and giving routes.
#include "meshable/tracker/check.hpp"
#include "tracker_sim.hpp"
#include <map>
#include <cstdlib>
#include <random>
#include <set>

using namespace meshable;
using namespace sim;
using contacts::Key;
using tk::Kind;
using tk::Line;
using tk::PlaceLog;
using tk::Profile;

namespace {
constexpr std::uint32_t morning = 1798646400;  // 2026-12-30 16:00 UTC

void words() {
    std::mt19937 dice{4};
    const auto any = [&](std::uint32_t most) {
        return std::uniform_int_distribution<std::uint32_t>(0, most)(dice);
    };
    for (int round = 0; round < 5000; ++round) {
        tk::State s{};
        s.profile.every_s = Profile::every_min + any(Profile::every_max - Profile::every_min);
        s.profile.track = any(1);
        s.profile.sounds = any(1);
        s.profile.relay = any(1);
        s.profile.meshcore = any(1);
        s.profile.radio.meshtastic = {1, contacts::meshtastic::long_fast,
                                      static_cast<std::uint16_t>(any(20))};
        if (any(1)) s.profile.radio.meshcore = contacts::meshcore::presets[0].settings;
        s.level = any(101);
        s.charging = any(1);
        s.moving = any(1);
        s.fix_age_s = any(1u << 20);
        s.satellites = any(40);
        s.routes = any(999);
        s.used = any(100);
        s.patch = any(400);
        tk::LineText text;
        REQUIRE(tk::write(tk::line(s), text));
        Line l{};
        tk::State back{};
        REQUIRE(tk::read(text, l) && tk::take(l, back));
        CHECK(back.profile == s.profile && back.level == s.level && back.charging == s.charging &&
              back.moving == s.moving && back.fix_age_s == s.fix_age_s &&
              back.satellites == s.satellites && back.routes == s.routes && back.used == s.used &&
              back.patch == s.patch);
        tk::Routes r{};
        r.all = 200;
        r.from = any(100);
        r.size = any(8);
        for (std::size_t i = 0; i < r.size; ++i)
            r.at[i] = {morning + any(1u << 24), any(1u << 18), any(1u << 20), any(20000)};
        const auto list = tk::line(r);
        REQUIRE(tk::write(list, text) && tk::read(text, l));
        tk::Routes got{};
        REQUIRE(tk::take(l, got));
        CHECK(got.size == r.size && got.all == 200 && got.from == r.from);
        for (std::size_t i = 0; i < got.size; ++i)
            CHECK(got.at[i].id == r.at[i].id && got.at[i].seconds == r.at[i].seconds &&
                  got.at[i].metres == r.at[i].metres && got.at[i].places == r.at[i].places);
        // Damaged: something harmless or nothing.
        std::string bad = text;
        bad[any(static_cast<std::uint32_t>(bad.size()) - 1)] = static_cast<char>(1 + any(254));
        if (any(1)) bad.resize(any(static_cast<std::uint32_t>(bad.size())));
        if (tk::read(bad.c_str(), l)) {
            (void)tk::take(l, got);
            if (tk::take(l, back)) CHECK(contacts::valid(back.profile.radio));
        }
    }
    Line l{};
    for (const char* no : {"", "Tracker: ", "Tracker: A@", "Tracker: @", "Tracker: @?", "Tracker "})
        CHECK(!tk::read(no, l));
    // A newer one may know more: what it adds is passed over.
    tk::State s{};
    auto more = tk::line(s);
    CHECK(more.add(5) && tk::take(more, s));
}

void the_log() {
    // Against a plain list, with pages that turn and power that goes at any byte.
    std::mt19937 dice{9};
    for (int round = 0; round < 120; ++round) {
        TestFlash flash(3 + static_cast<std::size_t>(round) % 4);
        std::vector<PlaceLog::Step> all;
        auto log = std::make_unique<PlaceLog>();
        REQUIRE(log->open(flash) && !log->size());
        std::uint32_t when = morning;
        for (int life = 0; life < 12; ++life) {
            const int n = static_cast<int>(dice() % 500);
            flash.cut_after = life % 3 == 2 ? static_cast<long>(dice() % 6000) : -1;
            for (int i = 0; i < n; ++i) {
                PlaceLog::Step s{
                    {430700000 + i * 100, -894000000 - i * 50},
                    when += 1 + static_cast<std::uint32_t>(dice() % 90),
                    static_cast<std::uint8_t>(dice() % 40 == 0 ? PlaceLog::begins : 0)};
                if (log->add(s))
                    all.push_back(s);
                else if (flash.cut_after == 0)
                    break;
            }
            flash.cut_after = -1;
            log = std::make_unique<PlaceLog>();
            REQUIRE(log->open(flash));
            CHECK(log->size() <= log->room());
            // The newest ones are all there and in order; a cut one repeats another.
            std::size_t k = all.size(), same = 0;
            for (std::size_t i = log->size(); i-- > 0;) {
                const auto s = (*log)[i];
                if (k && s.when == all[k - 1].when) {
                    CHECK(s.at == all[k - 1].at && s.marks == all[k - 1].marks);
                    --k;
                    ++same;
                } else {
                    CHECK(!i || !s.when || (k < all.size() && s.when == all[k].when) ||
                          (k && s.when < all[k].when));
                }
            }
            CHECK(same + 12 * 2 >= log->size() && (k == 0 || log->size() + 260 > log->room()));
            if (log->size()) {
                const auto middle = (*log)[log->size() / 2].when;
                const auto i = log->behind(middle);
                CHECK((i == log->size() || (*log)[i].when > middle) &&
                      (*log)[i - 1].when <= middle);
            }
        }
        CHECK(!flash.wrong);
        CHECK(log->clear() && !log->size() && log->add({{1, 1}, when, 0}) && log->size() == 1);
    }
}
void named_records() {
    // Against a plain table, with power that goes at any byte: the last change is
    // there or it is not, everything else is.
    std::mt19937 dice{21};
    const char* names[] = {"contacts", "meshkey", "tracker", "bond_1", "bond_2", "a"};
    for (int round = 0; round < 150; ++round) {
        TestFlash flash(4);
        std::map<std::string, std::string> table;
        auto it = std::make_unique<tk::FlashRecords>();
        REQUIRE(it->open(flash));
        for (int life = 0; life < 10; ++life) {
            flash.cut_after = life % 2 ? static_cast<long>(dice() % 9000) : -1;
            std::string changing, was, will;
            for (int i = 0; i < 60; ++i) {
                const std::string name = names[dice() % 6];
                std::string value;
                if (dice() % 8)
                    for (std::size_t n = 1 + dice() % 700; n; --n)
                        value += static_cast<char>(dice());
                const bool ok = value.empty() ? it->erase(name.c_str())
                                              : it->set(name.c_str(), value.data(), value.size());
                if (ok) {
                    table[name] = value;
                } else {
                    REQUIRE(flash.cut_after == 0);
                    changing = name;
                    was = table[name];
                    will = value;
                    break;
                }
            }
            flash.cut_after = -1;
            it = std::make_unique<tk::FlashRecords>();
            REQUIRE(it->open(flash));
            for (const char* name : names) {
                char out[800];
                std::size_t n = sizeof out;
                const bool there = it->get(name, out, n);
                const std::string got = there ? std::string(out, n) : std::string();
                if (name == changing) {
                    CHECK(got == was || got == will);
                    table[name] = got;
                } else {
                    CHECK(got == table[name]);
                }
            }
        }
        CHECK(!flash.wrong);
        char small[2];
        std::size_t n = 2;
        CHECK(it->set("big", "12345", 5) && !it->get("big", small, n) && n == 5);
        const auto erased = flash.erased;
        for (int i = 0; i < 5000; ++i)
            CHECK(it->set("big", "12345", 5));  // the same again wears nothing
        CHECK(flash.erased == erased);
        CHECK(it->clear() && !it->size("big"));
        const std::string huge(4001, 'x'), much(3900, 'y');
        CHECK(!it->set("huge", huge.data(), huge.size()));
        CHECK(it->set("much", much.data(), much.size()) && it->set("a", "b", 1) &&
              it->set("much", much.data(), much.size() - 1) &&
              it->size("much") == much.size() - 1 && it->size("a") == 1);
    }
}
void the_drive() {
    // Every route is a file that is whole; MESHABLE_DRIVE writes the disk out, for
    // the computer's own programs to look at.
    TestFlash flash(24);
    auto log = std::make_unique<PlaceLog>();
    REQUIRE(log->open(flash));
    std::mt19937 dice{2};
    auto drive = std::make_unique<tk::RouteDrive>();
    drive->open(*log);
    CHECK(!drive->files());
    std::uint32_t when = morning;
    std::vector<std::vector<PlaceLog::Step>> routes;
    for (int r = 0; r < 25; ++r) {
        routes.emplace_back();
        when += r % 5 ? 4000 : 20;  // two within a minute, too
        for (int i = 0, n = 1 + static_cast<int>(dice() % 300); i < n; ++i) {
            const std::uint8_t marks = !i            ? PlaceLog::begins | PlaceLog::broken
                                       : dice() % 50 ? 0
                                                     : PlaceLog::broken;
            const PlaceLog::Step s{{-338000000 + i * 1234, 1512000000 - i * 999}, ++when, marks};
            REQUIRE(log->add(s));
            routes.back().push_back(s);
        }
    }
    drive->open(*log);
    CHECK(drive->files() == 25);
    std::vector<std::uint8_t> disk;
    for (std::uint32_t i = 0; i < tk::RouteDrive::sectors; ++i) {
        std::uint8_t b[512];
        drive->read(i, b);
        disk.insert(disk.end(), b, b + 512);
    }
    const auto word = [&](std::size_t at) { return disk[at] | disk[at + 1] << 8; };
    const std::size_t fat = 512, root = (1 + 2 * 63) * 512;
    std::set<std::string> names;
    for (std::size_t i = 0; i < 27; ++i) {
        const auto e = root + i * 32;
        const std::string name(reinterpret_cast<const char*>(&disk[e]), 11);
        CHECK(names.insert(name).second);
        if (!i) continue;
        const auto size = base::little32(&disk[e + 28]);
        std::string file;
        for (int c = word(e + 26); c < 0xfff0; c = word(fat + static_cast<std::size_t>(c) * 2)) {
            REQUIRE(c >= 2 && file.size() < size);
            const auto at = (1 + 2 * 63 + 32 + static_cast<std::size_t>(c - 2) * 4) * 512;
            file.append(reinterpret_cast<const char*>(&disk[at]), 2048);
        }
        CHECK(file.size() >= size && file.size() < size + 2048);
        file.resize(size);
        if (i == 1) {
            CHECK(file == tk::RouteDrive::readme);
            continue;
        }
        places::gpx::Reader reader;
        const auto& route = routes[26 - i];
        std::size_t k = 0;
        reader.feed(file.data(), file.size(), [&](Point at, std::uint32_t t, bool gap) {
            REQUIRE(k < route.size());
            CHECK(at == route[k].at && t == route[k].when &&
                  (!k || gap == ((route[k].marks & PlaceLog::broken) != 0)));
            ++k;
        });
        CHECK(reader.whole() && k == route.size());
    }
    if (const char* to = std::getenv("MESHABLE_DRIVE")) {
        std::FILE* f = std::fopen(to, "wb");
        REQUIRE(f);
        std::fwrite(disk.data(), 1, disk.size(), f);
        std::fclose(f);
    }
}
void others_flash() {
    // The program of another maker lay where the places and records go now.
    for (unsigned seed = 0; seed < 30; ++seed) {
        std::mt19937 dice{seed};
        TestFlash places(16), kept(8);
        for (auto* f : {&places, &kept})
            for (auto& b : f->bytes)
                b = static_cast<std::uint8_t>(dice() % 5 ? dice() : 0xff);
        auto log = std::make_unique<PlaceLog>();
        tk::FlashRecords records;
        CHECK(log->open(places) && !log->size());
        CHECK(records.open(kept) && !records.size("m/contacts"));
        CHECK(log->add({{1, 2}, morning, PlaceLog::begins}) && log->size() == 1);
        CHECK(records.set("m/contacts", "abc", 3) && records.size("m/contacts") == 3);
        CHECK(!places.wrong && !kept.wrong);
    }
}
void one_button() {
    using Told = tk::Button::Told;
    const auto hold = [](std::uint64_t ms, bool at_start = false) {
        tk::Button b;
        unsigned steps = 0;
        Told last = Told::nothing;
        for (std::uint64_t t = 1000; t < 1000 + ms + 3000; t += 10) {
            const bool down = at_start ? t < 1000 + ms : t >= 2000 && t < 2000 + ms;
            const auto told = b.step(down, t);
            if (told == Told::step) ++steps;
            if (told != Told::nothing && told != Told::step) last = told;
        }
        return std::pair<Told, unsigned>{last, steps};
    };
    CHECK(hold(20).first == Told::nothing);  // a bounce
    // One press is one only when no other follows.
    const auto presses = [&](unsigned n) {
        tk::Button b;
        std::uint64_t now = 1000;
        for (; now < 1100; now += 10)
            (void)b.step(false, now);
        std::vector<Told> all;
        for (unsigned k = 0; k < n; ++k)
            for (int i = 0; i < 30; ++i, now += 10)
                if (const auto told = b.step(i < 12, now); told != Told::nothing)
                    all.push_back(told);
        for (int i = 0; i < 100; ++i, now += 10)
            if (const auto told = b.step(false, now); told != Told::nothing) all.push_back(told);
        return all;
    };
    CHECK(presses(1) == std::vector<Told>{Told::press});
    CHECK(presses(2) == std::vector<Told>{Told::twice});
    CHECK(presses(3).empty() && presses(4).empty());
    CHECK(presses(5) == std::vector<Told>{Told::help} && presses(7).size() == 1);
    CHECK(hold(3500) == std::make_pair(Told::pair, 1u));
    CHECK(hold(9000) == std::make_pair(Told::off, 2u));
    CHECK(hold(21000) == std::make_pair(Told::forget, 3u));
    CHECK(hold(5000, true) == std::make_pair(Told::nothing, 0u));  // it switched it on
}
void thinned() {
    for (unsigned seed = 0; seed < 40; ++seed) {
        Walker who;
        who.dice.seed(seed);
        who.noise = 1.5;
        std::mt19937 dice{seed};
        std::uniform_real_distribution<double> to(-300, 300);
        who.way = {{0, 0}};
        for (int i = 0; i < 15; ++i)
            who.way.push_back({who.way.back().first + to(dice), who.way.back().second + to(dice)});
        tk::Thinner thin;
        std::vector<contacts::PathStep> kept;
        std::vector<Point> was;
        std::uint32_t t = morning;
        while (!who.there()) {
            const auto f = who.step();
            was.push_back(who.truth());
            if (const auto s = thin.take({f.at, ++t, false})) kept.push_back(*s);
        }
        if (const auto s = thin.settle()) kept.push_back(*s);
        for (const auto& at : was) {
            float best = 1e9f;
            for (std::size_t i = 1; i < kept.size(); ++i)
                best = std::min(best, places::beside(at, kept[i - 1].at, kept[i].at));
            CHECK(best < 30);
        }
        CHECK(kept.size() * 12 < was.size() && kept.size() > 15);
    }
}

// ---- whole devices --------------------------------------------------------------------
enum class By { meshtastic, meshcore, bluetooth };
struct Field : Pair {
    Walker who;
    Tag tag{air, ether, 0x33};
    clocks::Clock time;
    unsigned level = 77;
    explicit Field(By by) {
        who.way = {{0, 0}, {900, 0}, {900, 700}, {1800, 700}, {1800, 2400}};
        who.noise = 1.5;
        b.link.in_range = false;  // nobody but the two of them
        a.provision(by == By::meshcore);
        a.app->attach_clock(&time);
        CHECK(time.set(clocks::Source::computer, morning, a.now));
        time.restore({{-360, clocks::Summer::america}, true, false, false});
        da.attach();
        tag.link.in_range = tag.radio.in_range = true;
        sim::home(a);
        walk(1, 0);
    }
    // Seconds; the tracker is what moves.
    void walk(int seconds, double moving = 1) {
        for (int i = 0; i < seconds; ++i) {
            const auto f = who.step(moving);
            if (moving > 0 && tag.feels) tag.it->moved(tag.now);
            if (tag.sees_sky && tag.it->wants_places(tag.now))
                tag.it->fix(f, morning + static_cast<std::uint32_t>(tag.now / 1000), tag.now);
            tag.it->battery(level, false, tag.now);
            for (int k = 0; k < 10; ++k) {
                da.tick(100);
                tag.tick(100);
            }
        }
    }
    bool until(const std::function<bool()>& what, int seconds) {
        for (int i = 0; i < seconds && !what(); ++i)
            walk(1, 0);
        return what();
    }
    void meet() {
        if (a.app->power() == App::Power::off) REQUIRE(a.choose("Turn Bluetooth on"));
        walk(2, 0);
        REQUIRE(a.choose("Pair a nearby device"));
        walk(3, 0);
        walk(3, 0);
        // No code and no question: it has nothing to answer with (owner, 2026-12-31).
        CHECK(a.shows("Paired with T1000-E ") && a.shows("It obeys this device from now on"));
        CHECK(tag.it->owners() == 1 && tag.heard(tk::Sound::paired) == 1);
        walk(4, 0);
        sim::home(a);
    }
    const contacts::Card& card() { return a.app->state().book.at(0)->card; }
    const contacts::TheirPath* path() { return a.app->place_data().paths.find(card().id); }
    void open_it() {
        sim::home(a);
        REQUIRE(a.choose(card().name.chars.data()));
    }
};
float farthest(const PlaceLog& log, const contacts::TheirPath& p, std::uint32_t since = 0) {
    float worst = 0;
    for (std::size_t i = 0; i < log.size(); ++i) {
        const auto s = log[i];
        if (s.when < since) continue;
        float best = 1e9f;
        for (std::size_t k = 1; k < p.size; ++k)
            best = std::min(best, places::beside(s.at, p.steps[k - 1].at, p.steps[k].at));
        worst = std::max(worst, best);
    }
    return worst;
}

void followed(By by) {
    Field f(by);
    CHECK(f.tag.it->pairing(f.tag.now) && !f.tag.it->owners());
    f.meet();
    // It has the radio of its owner, and nothing else could read what it says.
    CHECK(f.tag.it->profile().radio == f.a.app->state().settings);
    CHECK(f.tag.it->profile().meshcore == (by == By::meshcore) && f.tag.it->radio_on());
    CHECK(f.card().settings == f.a.app->state().settings);
    if (by != By::bluetooth) f.a.link.in_range = f.tag.link.in_range = false;
    if (by == By::bluetooth) f.tag.radio.in_range = false;

    const auto sent = [&] {
        return by == By::meshcore     ? f.tag.core.stats().sent
               : by == By::meshtastic ? f.tag.node.stats().sent
                                      : f.tag.link.sends;
    };
    f.walk(120);  // it learns whom it talks to
    const auto before = sent();
    f.walk(600);
    REQUIRE(f.path());
    const auto minutes = sent() - before;
    std::printf("%u packets in ten minutes\n", static_cast<unsigned>(minutes));
    CHECK(minutes >= 8 && minutes <= 14);
    CHECK(!f.path()->lacks() && f.path()->level == 78 && farthest(f.tag.it->log(), *f.path()) < 15);
    CHECK(f.a.app->chat().size() == 0);

    // On the Pager: where it is, how it moves, its battery, and the map.
    f.open_it();
    f.walk(2);
    CHECK(f.a.shows("On the move north") && f.a.shows("Its path so far") &&
          f.a.shows("Its battery 77%"));
    CHECK(f.a.shows("Ask where it is now") && f.a.shows("Routes on it") &&
          !f.a.shows("Share my place"));
    REQUIRE(f.a.choose("Show it on the map"));
    CHECK(f.a.shows("Map"));
    f.a.key(Key::back);
    sim::home(f.a);

    // Closed, and out of reach for forty minutes. The map opened again asks for
    // what came since, and gets no more than that.
    const auto had = *f.path();
    f.a.mt_radio.in_range = f.a.mc_radio.in_range = f.a.link.in_range = false;
    f.walk(1500);
    CHECK(f.path()->complete == had.complete);
    f.a.mt_radio.in_range = f.a.mc_radio.in_range = by != By::bluetooth;
    f.a.link.in_range = by == By::bluetooth;
    f.open_it();
    f.walk(100);
    CHECK(f.path()->complete > had.complete + 1400 && !f.path()->lacks());
    for (std::size_t i = 0; i < had.size && i < f.path()->size; ++i)
        CHECK(f.path()->steps[i].when == had.steps[i].when);
    CHECK(farthest(f.tag.it->log(), *f.path()) < 30);

    // At rest: no satellites, and a sign of life now and then.
    f.walk(200, 0);
    CHECK(!f.tag.it->wants_places(f.tag.now + 1000));
    const auto quiet = sent();
    f.walk(3000, 0);
    CHECK(sent() - quiet <= 16);
    CHECK(f.a.now - f.path()->heard < 20 * 60 * 1000);

    // Its owner's device was off and knows nothing any more: asked for, it comes.
    f.a.boot();
    f.a.app->attach_clock(&f.time);
    f.da.attach();
    f.walk(3, 0);
    CHECK(!f.path());
    f.open_it();
    REQUIRE(f.until([&] { return f.path() && !f.path()->lacks(); }, 200));
    CHECK(farthest(f.tag.it->log(), *f.path()) < 30);
}
// Asked over Bluetooth by somebody who then goes: the answer comes over LoRa.
void answers_arrive() {
    Field f(By::meshtastic);
    f.meet();
    f.walk(60);
    f.a.link.in_range = f.tag.link.in_range = false;
    f.walk(30, 0);
    contacts::Event e{};
    e.kind = contacts::EventKind::received;
    e.peer = f.tag.it->me().book.at(0)->address;
    tk::LineText text;
    REQUIRE(tk::write(tk::line(tk::Kind::look), text) && e.frame.text.assign(text));
    const auto before = f.tag.node.stats().sent;
    f.tag.link.events.push_back(e);
    f.walk(20, 0);
    CHECK(f.tag.node.stats().sent > before);
}
// In a train that nobody feels: the way it goes counts as movement.
void no_bumps() {
    Field f(By::meshtastic);
    f.meet();
    f.walk(30);
    f.tag.feels = false;
    f.walk(600);
    CHECK(f.tag.it->wants_places(f.tag.now) && f.tag.it->log().size() > 5);
    f.walk(260, 0);
    CHECK(!f.tag.it->wants_places(f.tag.now + 1000));
}
void set_up() {
    Field f(By::meshtastic);
    f.meet();
    f.walk(300);
    f.open_it();
    REQUIRE(f.a.choose("Find it"));
    REQUIRE(f.a.choose("Let it beep"));
    f.walk(3, 0);
    CHECK(f.tag.heard(tk::Sound::call) == 1 && f.tag.it->calling(f.tag.now));
    f.a.key(Key::back);
    REQUIRE(f.a.choose("Set it up"));
    CHECK(f.a.shows("Asking it..."));
    f.walk(3, 0);
    CHECK(f.a.shows("Battery 77%") && f.a.shows("Place found") && f.a.shows("v0.1.265") &&
          !f.a.shows("Set its radio like mine"));
    REQUIRE(f.a.choose("Tells its place every"));
    f.walk(4, 0);
    CHECK(f.tag.it->profile().every_s == 120 && f.a.shows("2 min") && !f.a.shows("Asking"));
    REQUIRE(f.a.choose("Sounds"));
    f.walk(4, 0);
    CHECK(!f.tag.it->profile().sounds);
    REQUIRE(f.a.choose("Give it a name"));
    f.a.type("Rex");
    f.a.key(Key::select);
    f.walk(4, 0);
    CHECK(f.tag.it->me().name.view() == "Rex");
    // Paired by a version that did not know trackers: after the update it is one, and
    // hears of its owner's settings (owner's photos of 2026-12-31).
    {
        contacts::Saved s{};
        REQUIRE(contacts::decode(f.a.store.bytes.data(), f.a.store.bytes.size(), s) ==
                contacts::Load::ok);
        REQUIRE(s.book.size() == 1 && s.book.at(0)->card.model == contacts::Model::t1000e);
        for (const char* name : {"Rex", "T1000-E 0033"}) {
            s.book.at(0)->card.model = contacts::Model::unknown;
            (void)s.book.at(0)->card.name.assign(name);
            std::vector<std::uint8_t> b(contacts::saved_max);
            b.resize(contacts::encode(s, b.data(), b.size()));
            f.a.store.bytes = b;
            f.a.boot();
            const bool known = f.card().model == contacts::Model::t1000e;
            CHECK(known == (*name == 'T'));  // nobody is taken for one by chance
        }
        f.walk(8, 0);
        CHECK(f.a.app->trackers().find(f.card().id) != nullptr);
        CHECK(contacts::decode(f.a.store.bytes.data(), f.a.store.bytes.size(), s) ==
                  contacts::Load::ok &&
              s.book.at(0)->card.model == contacts::Model::t1000e);
        f.open_it();
        f.walk(3, 0);
        CHECK(f.a.shows("Ask where it is now"));
        REQUIRE(f.a.choose("Set it up"));
        f.walk(4, 0);
    }
    // It keeps all of it over a restart.
    f.tag.boot();
    f.walk(5, 0);
    CHECK(f.tag.it->profile().every_s == 120 && !f.tag.it->profile().sounds &&
          f.tag.it->owners() == 1 && f.tag.it->me().name.view() == "Rex" &&
          !f.tag.it->pairing(f.tag.now) && f.tag.it->log().size() > 2);
    CHECK(f.a.shows("Rex"));
    // Out of reach it says so, and the settings stay as they are.
    f.a.link.in_range = f.a.mt_radio.in_range = false;
    REQUIRE(f.a.choose("Sounds"));
    REQUIRE(f.until([&] { return f.a.shows("It does not answer"); }, 300));
    CHECK(!f.tag.it->profile().sounds);
    f.a.link.in_range = f.a.mt_radio.in_range = true;
    // Nobody else can pair with it now; holding the button opens it for a while.
    f.a.key(Key::back);
    sim::home(f.a);
    f.b.link.in_range = true;
    f.tag.it->pressed(f.tag.now);
    CHECK(!f.tag.it->pairing(f.tag.now));
    f.tag.it->held(f.tag.now);
    CHECK(f.tag.it->pairing(f.tag.now) && !f.tag.it->pairing(f.tag.now + 121000));
    // Given up: it is no contact any more, on both sides.
    f.open_it();
    REQUIRE(f.a.choose("Set it up"));
    f.walk(2, 0);
    REQUIRE(f.a.choose("Remove this tracker"));
    REQUIRE(f.a.choose("Yes, remove it"));
    f.walk(5, 0);
    CHECK(!f.tag.it->owners() && f.a.app->state().book.size() == 0);
}
// The Pager is its owner, and then the T-Deck Plus of the same person. What was set
// on the first one stays (v0.1.266), and both see it.
void a_second_device() {
    Field f(By::bluetooth);
    f.meet();
    f.open_it();
    REQUIRE(f.a.choose("Set it up"));
    f.walk(3, 0);
    REQUIRE(f.a.choose("Sounds"));
    f.walk(4, 0);
    REQUIRE(!f.tag.it->profile().sounds);
    f.b.provision(false);
    f.b.link.in_range = true;
    f.db.attach();
    const auto both = [&](int seconds) {
        for (int i = 0; i < seconds * 10; ++i) {
            f.da.tick(100);
            f.db.tick(100);
            f.tag.tick(100);
        }
    };
    sim::home(f.b);
    if (f.b.app->power() == App::Power::off) REQUIRE(f.b.choose("Turn Bluetooth on"));
    both(2);
    REQUIRE(f.b.choose("Pair a nearby device"));
    CHECK(f.b.shows("A tracker: hold its button"));
    both(3);
    CHECK(f.tag.it->owners() == 1);  // nobody held its button yet
    f.tag.it->held(f.tag.now);
    both(12);
    CHECK(f.b.shows("It obeys this device from now on") && f.tag.it->owners() == 2);
    both(20);
    CHECK(!f.tag.it->profile().sounds);
    f.b.key(Key::select);
    REQUIRE(f.b.shows("What is it on") || f.b.shows("on?"));
    REQUIRE(f.b.choose("A bike"));
    both(8);
    CHECK(f.tag.it->profile().use == tk::Use::bike && f.tag.it->owners() == 2);
}
void strangers() {
    Field f(By::meshtastic);
    f.meet();
    f.walk(120);
    // Someone else who knows its number: no words of theirs do anything.
    sim::pair(f.a, f.b);
    f.b.provision(false);
    f.walk(5, 0);
    const auto node = f.card().node;
    const auto was = f.tag.it->profile();
    Profile p{};
    p.radio = was.radio;
    p.track = false;
    auto l = tk::line(Kind::set);
    tk::put(l, p);
    tk::LineText text;
    REQUIRE(tk::write(l, text));
    CHECK(f.b.node.send_text(node, text, 77, 12345));
    CHECK(f.b.node.send_text(mesh::meshtastic::broadcast, text, 78, 12346));
    for (int i = 0; i < 300; ++i) {
        f.b.tick(100);
        f.walk(1, 0);
    }
    CHECK(f.tag.it->profile() == was);
    // And its owner's words only count when they were sealed for it.
    CHECK(f.a.node.send_text(mesh::meshtastic::broadcast, text, 79, 12347));
    f.walk(20, 0);
    CHECK(f.tag.it->profile() == was);
}
void routes() {
    Field f(By::meshtastic);
    f.a.link.streams = f.tag.link.streams = &f.streams;
    f.meet();
    f.walk(600);
    f.walk(2000, 0);  // more than half an hour: what comes then is another route
    f.walk(500);
    f.walk(200, 0);
    unsigned n = 0;
    std::uint32_t metres = 0;
    tk::routes_of(f.tag.it->log(), [&](const tk::Route& r, std::size_t, std::size_t) {
        ++n;
        metres += r.metres;
        return true;
    });
    CHECK(n == 2 && metres > 1200 && metres < 1600);
    f.open_it();
    REQUIRE(f.a.choose("Routes on it"));
    f.walk(4, 0);
    CHECK(f.a.shows("2026-12-30 10:"));
    f.a.key(Key::down);  // the older one
    REQUIRE(f.a.choose("2026-12-30 10:00"));
    CHECK(f.a.shows("Get it onto my card"));
    REQUIRE(f.a.choose("Get it onto my card"));
    REQUIRE(f.until([&] { return f.da.maps.pass.mover.stage() == map::Mover::Stage::done; }, 200));
    std::string file, name;
    for (const auto& [path, bytes] : f.da.maps.card.files)
        if (path.rfind("MESHABLE/ROUTES/2026-12-30 10", 0) == 0) {
            name = path;
            file.assign(bytes.begin(), bytes.end());
        }
    places::gpx::Reader reader;
    std::vector<std::pair<Point, std::uint32_t>> got;
    reader.feed(file.data(), file.size(),
                [&](Point at, std::uint32_t when, bool) { got.push_back({at, when}); });
    const auto& log = f.tag.it->log();
    REQUIRE(reader.whole() && reader.copy() && got.size() > 4);
    for (std::size_t i = 0; i < got.size(); ++i)
        CHECK(places::metres(got[i].first, log[i].at) < 0.1f && got[i].second == log[i].when);
    f.walk(20, 0);
    CHECK(!f.tag.it->giving() && f.tag.link.lanes_ended >= 1);
    // And from there it is a route like every other.
    sim::home(f.a);
    REQUIRE(f.a.choose("Places"));
    REQUIRE(f.a.choose("Track my route"));
    // Deleting asks first.
    f.open_it();
    REQUIRE(f.a.choose("Set it up"));
    f.walk(3, 0);
    REQUIRE(f.a.choose("Delete its routes"));
    CHECK(f.a.shows("All its routes are deleted"));
    REQUIRE(f.a.choose("Yes, delete them"));
    f.walk(4, 0);
    CHECK(f.tag.it->log().size() == 0);
}
void the_button() {
    Field f(By::meshtastic);
    CHECK(f.tag.heard(tk::Sound::started) == 1);
    f.walk(2, 0);
    f.tag.it->pressed(f.tag.now);
    f.walk(1, 0);
    CHECK(f.tag.heard(tk::Sound::alone) == 1);
    f.meet();
    f.tag.it->pressed(f.tag.now);
    f.walk(1, 0);
    CHECK(f.tag.heard(tk::Sound::fine) == 1);
    f.tag.sees_sky = false;
    f.walk(200);
    f.tag.it->pressed(f.tag.now);
    f.walk(1, 0);
    CHECK(f.tag.heard(tk::Sound::searching) == 1);
    const auto id = f.tag.it->me().id;
    f.tag.it->forget_everything(f.tag.now);
    f.walk(2, 0);
    CHECK(!f.tag.it->owners() && !f.tag.it->log().size() && f.tag.it->pairing(f.tag.now) &&
          f.tag.it->me().id == id && !f.tag.it->radio_on() && f.tag.it->profile() == Profile{});
}

}  // namespace

// ---- what it says by itself (v0.1.265) --------------------------------------------------
void what_it_notices() {
    // Ohms at these degrees by the maker's table, and what comes in at the pin then.
    constexpr std::pair<int, int> table[] = {{42506, -10}, {27219, 0}, {10000, 25},
                                             {5834, 40},   {4161, 50}, {2100, 72}};
    for (const auto& [ohms, c] : table)
        for (const int battery : {4100, 3500, 3200}) {
            const int rail = std::min(battery, 3300);
            CHECK(std::abs(tk::degrees(rail * 8250 / (8250 + ohms), battery) - c) <= 2);
        }
    CHECK(tk::degrees(0, 4000) == -100 && tk::degrees(3300, 4000) == -100);
    using tk::Watch;
    using tk::What;
    std::uint64_t now = 1000;
    const auto shaken = [&](Watch& w, int seconds, int each = 200) {
        unsigned told = 0;
        for (const auto end = now + static_cast<unsigned>(seconds) * 1000u; now < end;
             now += static_cast<unsigned>(each))
            told += w.felt(now);
        return told;
    };
    Watch w;
    CHECK(shaken(w, 60) == 0);  // it was never left alone
    now += 100000;
    CHECK(shaken(w, 60) == 0);
    now += Watch::alone_ms;
    CHECK(shaken(w, 1, 500) == 0);  // a truck passes by
    now += Watch::alone_ms;
    CHECK(shaken(w, 60) == 1);  // and is told once
    now += Watch::alone_ms;
    CHECK(shaken(w, 5) == 1);

    // Its circle: one bad place is nothing, and neither is a place that is not exact.
    const tk::Fence f{100, chicago};
    // Two places in a row; what the second one brings, and nothing by the first.
    const auto twice = [&](const tk::Fence& c, double east, double then, float about) {
        CHECK(w.place(c, places::moved(chicago, 0, east), about) == What{});
        return w.place(c, places::moved(chicago, 0, then), about);
    };
    CHECK(twice(f, 0, 10, 5) == What{} && !w.outside());
    CHECK(twice(f, 400, 20, 5) == What{} && twice(f, 130, 130, 40) == What{});
    CHECK(twice(f, 130, 135, 5) == What::left && w.outside());
    CHECK(twice(f, 99, 99, 5) == What{});  // on its edge
    CHECK(twice(f, 60, 50, 5) == What::back && !w.outside());
    // A new one says nothing of where it is already.
    CHECK(twice({50, places::moved(chicago, 0, 1000)}, 0, 0, 5) == What{} && w.outside());
    CHECK(twice({}, 0, 0, 5) == What{} && !w.outside());

    CHECK(!w.warm(39, 40) && !w.warm(41, 40) && w.warm(41, 40) && !w.warm(45, 40));
    CHECK(!w.warm(38, 40) && !w.warm(41, 40));  // still the same heat
    CHECK(!w.warm(37, 40) && !w.warm(41, 40) && w.warm(42, 40) && !w.warm(90, 0));

    Watch b;
    now = 1000;
    unsigned told = 0;
    for (std::uint32_t percent = 90; percent; --percent, now += 3600000) {
        const bool said = b.battery(percent, false, now);
        told += said;
        CHECK(said == (percent == 20 || percent == 7));
        if (percent == 50) CHECK(b.hours() == 51);
    }
    CHECK(told == 2 && !b.battery(5, true, now) && !b.hours());
    CHECK(b.battery(5, false, now += 1000));
}
void new_words() {
    std::mt19937 dice{265};
    for (int i = 0; i < 20000; ++i) {
        const auto any = [&](std::uint32_t most) {
            return static_cast<std::uint32_t>(dice()) % most;
        };
        tk::News n{any(0xffffff) + 1,
                   static_cast<tk::What>(any(8) + 1),
                   any(200),
                   morning + any(100000),
                   {},
                   any(2) == 0};
        if (n.placed) n.at = places::moved(chicago, any(9000), any(9000));
        tk::LineText text;
        tk::Line l{};
        tk::News m{};
        CHECK(tk::write(tk::line(n), text) && tk::read(text, l) && tk::take(l, m));
        CHECK(m.number == n.number && m.what == n.what && m.value == n.value && m.when == n.when &&
              m.placed == n.placed && places::metres(m.at, n.at) < 1);
    }
    // The longest state there can be still goes over MeshCore.
    tk::State s{};
    s.profile = {3600, true, true, true, true, true, true, 60, tk::Use::person, {}};
    s.profile.radio.meshtastic = {1, 8, 104};
    s.profile.radio.meshcore = {927875, 250000, 12, 8};
    s.level = 101;
    s.charging = s.moving = s.outside = true;
    s.fix_age_s = 9999999;
    s.satellites = 99;
    s.routes = 999;
    s.used = 100;
    s.patch = 65535;
    s.warm = 141;
    s.hours = 10000;
    s.fence = {5000, {-899999900, -1799999900}};
    (void)s.name.assign("TTTTTTTTTTTTTTTTTTTT");
    tk::LineText text;
    tk::Line l{};
    tk::State back{};
    REQUIRE(tk::write(tk::line(s), text) && std::strlen(text) <= 150);
    CHECK(tk::read(text, l) && tk::take(l, back) && back.fence == s.fence && back.outside &&
          back.hours == s.hours && back.name == s.name && back.profile.use == tk::Use::person &&
          back.profile.saver && back.profile.guard && back.profile.hot == 60);
}
unsigned lines_with(Field& f, const char* words) {
    unsigned n = 0;
    const auto& chat = f.a.app->chat();
    for (std::size_t i = 0; i < chat.size(); ++i)
        n += std::strstr(chat.at(i)->text.chars.data(), words) != nullptr;
    return n;
}
// Five presses, and somebody comes.
void help() {
    for (const auto by : {By::meshtastic, By::meshcore, By::bluetooth}) {
        Field f(by);
        f.meet();
        if (by != By::bluetooth) f.a.link.in_range = f.tag.link.in_range = false;
        if (by == By::bluetooth) f.tag.radio.in_range = false;
        REQUIRE(f.until([&] { return f.path() != nullptr; }, 300));
        while (f.a.app->take_chime()) {
        }
        const auto calls = f.a.app->attention();
        f.tag.it->help(f.tag.now);
        CHECK(f.tag.it->helping(f.tag.now));
        REQUIRE(f.until([&] { return f.a.shows("Help is needed"); }, 60));
        CHECK(f.a.app->attention() > calls && f.a.app->take_chime() == sound::Chime::alarm);
        CHECK(f.a.shows("calls for help") && lines_with(f, "HELP!") == 1);
        f.walk(10);
        CHECK(f.a.app->take_chime() == sound::Chime::alarm);  // it goes on ringing
        CHECK(f.tag.heard(tk::Sound::help) >= 1 && f.tag.heard(tk::Sound::told) == 1);
        f.a.key(Key::select);
        CHECK(f.a.shows("Show it on the map"));
        REQUIRE(f.until([&] { return f.tag.heard(tk::Sound::seen) == 1; }, 90));
        CHECK(!f.tag.it->helping(f.tag.now));
        while (f.a.app->take_chime()) {
        }
        f.walk(200);
        CHECK(!f.a.app->take_chime() && lines_with(f, "HELP!") == 1 && !f.a.shows("Help is"));
    }
    // Out of reach it goes on trying, and says it once.
    Field f(By::meshtastic);
    f.meet();
    f.walk(60);
    const auto reach = [&](bool yes) {
        f.a.link.in_range = f.tag.link.in_range = f.a.mt_radio.in_range = yes;
    };
    reach(false);
    f.tag.it->help(f.tag.now);
    f.walk(900);
    CHECK(!f.a.shows("Help is needed") && f.tag.it->helping(f.tag.now));
    reach(true);
    REQUIRE(f.until([&] { return f.a.shows("Help is needed"); }, 120));
    f.a.key(Key::select);
    // Pressed by mistake: five times more, and all is well.
    REQUIRE(f.until([&] { return !f.tag.it->helping(f.tag.now); }, 90));
    f.tag.it->help(f.tag.now);
    f.tag.it->help(f.tag.now += 100);
    CHECK(!f.tag.it->helping(f.tag.now));
    REQUIRE(f.until([&] { return lines_with(f, "All is well") == 1; }, 90));
}
void a_bike() {
    Field f(By::meshtastic);
    f.meet();
    f.open_it();
    REQUIRE(f.a.choose("Set it up"));
    f.walk(4, 0);
    REQUIRE(f.a.choose("It is on"));
    CHECK(f.a.shows("What is it on?"));
    REQUIRE(f.a.choose("A bike or vehicle"));
    f.walk(4, 0);
    const auto& p = f.tag.it->profile();
    CHECK(p.guard && p.saver && !p.sounds && p.every_s == 300 && p.use == tk::Use::bike);
    CHECK(f.a.shows("Tells me when moved") && f.a.shows("Saves its battery"));
    sim::home(f.a);
    f.a.link.in_range = f.tag.link.in_range = false;
    f.walk(60);
    // Left alone at the station: no satellites, and after a while no LoRa either.
    f.walk(1000, 0);
    CHECK(f.tag.it->dozing() && !f.tag.it->radio_on() && !f.tag.it->wants_places(f.tag.now));
    unsigned awake = 0;
    const auto before = f.tag.node.stats().sent;
    for (int i = 0; i < 7200; ++i) {
        f.walk(1, 0);
        awake += f.tag.it->radio_on();
    }
    std::printf("awake %u of 7200 seconds, %u packets\n", awake,
                static_cast<unsigned>(f.tag.node.stats().sent - before));
    CHECK(awake > 60 && awake < 400 && lines_with(f, "moving") == 0);
    // It said how it is each time, unasked.
    const auto* t = f.a.app->trackers().find(f.card().id);
    REQUIRE(t && t->heard);
    CHECK(f.a.now - t->heard < 35 * 60 * 1000);
    // An order waits until it wakes.
    f.open_it();
    REQUIRE(f.a.choose("Set it up"));
    REQUIRE(f.until([&] { return f.a.shows("It saves its battery and gets this"); }, 200));
    sim::home(f.a);
    REQUIRE(f.until([&] { return !f.a.app->trackers().find(f.card().id)->waiting; }, 2500));
    CHECK(!f.a.app->trackers().find(f.card().id)->failed);
    f.walk(200, 0);
    // Somebody takes it: a word at once, and followed closely from then on.
    REQUIRE(f.tag.it->dozing());
    f.walk(40);
    CHECK(lines_with(f, "Somebody is moving me") == 1 && f.tag.it->radio_on());
    f.walk(300);
    REQUIRE(f.path());
    CHECK(f.tag.it->chased(f.tag.now) && f.path()->size > 5 &&
          places::metres(f.path()->steps[f.path()->size - 1].at, f.who.truth()) < 150);
}
void its_circle() {
    Field f(By::meshtastic);
    f.meet();
    f.walk(40, 0);
    f.open_it();
    REQUIRE(f.a.choose("Set it up"));
    f.walk(4, 0);
    REQUIRE(f.a.choose("Its circle"));
    CHECK(f.a.shows("Draw a circle"));
    REQUIRE(f.a.choose("Around where it is now"));
    f.walk(4, 0);
    CHECK(f.tag.it->fence().radius == 100 &&
          places::metres(f.tag.it->fence().at, f.who.truth()) < 10);
    CHECK(f.a.shows("It is inside") && !f.a.shows("Asking"));
    REQUIRE(f.a.choose("How far"));
    f.walk(4, 0);
    CHECK(f.tag.it->fence().radius == 250);
    // It keeps it over a restart.
    f.tag.boot();
    f.walk(20, 0);
    CHECK(f.tag.it->fence().radius == 250);
    sim::home(f.a);
    f.walk(150);
    CHECK(lines_with(f, "I have left my circle") == 0);
    f.walk(120);
    CHECK(lines_with(f, "I have left my circle") == 1);
    CHECK(f.tag.it->chased(f.tag.now));
    f.who.at_m = 0;
    f.walk(60, 0);
    CHECK(lines_with(f, "I am back") == 1);
    f.open_it();
    CHECK(f.a.shows("What it told"));
    REQUIRE(f.a.choose("What it told"));
    CHECK(f.a.shows("I am back in my circle"));
    f.a.type("x");
    f.a.key(Key::select);
    CHECK(f.a.shows("no screen to read"));
    f.a.key(Key::back);
    CHECK(f.a.shows("Find it"));
}
void found_again() {
    Field f(By::meshtastic);
    f.meet();
    f.open_it();
    REQUIRE(f.a.choose("Find it"));
    CHECK(f.a.shows("Not heard yet"));
    f.walk(3, 0);
    CHECK(f.a.link.listened > 5);
    f.a.link.dbm = -90;
    f.walk(4, 0);
    CHECK(f.a.shows("Far, or behind walls") && f.a.shows("Warmer") == false);
    f.a.link.dbm = -60;
    f.walk(1, 0);
    CHECK(f.a.shows("Warmer"));
    f.walk(6, 0);
    CHECK(f.a.shows("Close: this room") && f.a.shows("The same"));
    f.a.link.dbm = -85;
    f.walk(1, 0);
    CHECK(f.a.shows("Colder"));
    f.walk(5, 0);
    CHECK(f.a.shows("It was stronger before"));
    REQUIRE(f.a.choose("Let it beep"));
    f.walk(40, 0);
    CHECK(f.tag.heard(tk::Sound::call) >= 2 && f.tag.it->calling(f.tag.now));
    f.a.key(Key::back);
    const auto asked = f.a.link.listened;
    f.walk(5, 0);
    CHECK(f.a.link.listened == asked);  // nobody listens longer than that
}
// Hot, empty and switched off: a last word goes out before it is dark.
void last_words() {
    Field f(By::meshtastic);
    f.meet();
    f.walk(30);
    f.level = 20;
    f.walk(30);
    CHECK(lines_with(f, "My battery is low: 20%") == 1);
    f.open_it();
    REQUIRE(f.a.choose("Set it up"));
    f.walk(4, 0);
    REQUIRE(f.a.choose("Tells me when hot"));
    f.walk(4, 0);
    CHECK(f.tag.it->profile().hot == 30 && f.a.shows("86 F"));
    f.tag.it->warm(33, f.tag.now);
    f.tag.it->warm(33, f.tag.now);
    f.walk(30, 0);
    CHECK(lines_with(f, "It is hot here: 91 F") == 1);
    f.tag.it->goodbye(true, f.tag.now);
    CHECK(!f.tag.it->may_go(f.tag.now));
    REQUIRE(f.until([&] { return f.tag.it->may_go(f.tag.now); }, 14));
    f.walk(5, 0);
    CHECK(lines_with(f, "My battery is empty") == 1);
}
// How it is, over the cable: what the website reads (v0.1.265).
void over_the_cable() {
    Field f(By::meshtastic);
    tk::Facts facts{};
    std::vector<std::string> said;
    const auto ask = [&](std::uint32_t percent = 77) {
        said.clear();
        tk::check(*f.tag.it, facts, "0.1.266", percent, f.tag.now,
                  [&](const char* line) { said.push_back(line); });
        std::map<std::string, std::string> parts;
        for (std::size_t i = 1; i + 1 < said.size(); ++i)
            parts[said[i].substr(0, said[i].find(' '))] =
                said[i].substr(said[i].find(' ') + 1, said[i].find(':') - said[i].find(' ') - 1);
        CHECK(said.size() == 12 && parts.size() == 10);
        CHECK(said[0].rfind("Meshable 0.1.266 on a SenseCAP T1000-E, running for ", 0) == 0);
        return parts;
    };
    auto p = ask(255);
    CHECK(p["battery"] == "fails" && p["storage"] == "fails" && p["bluetooth"] == "fails" &&
          p["radio"] == "untried" && p["motion"] == "fails" && p["warmth"] == "look");
    facts = {3900, 23, false, true, true, true, true, 500, 5000, 20000, 0, "power on"};
    f.meet();
    f.walk(60);
    p = ask();
    CHECK(p["battery"] == "works" && p["radio"] == "works" && p["gps"] == "works" &&
          p["start"] == "works" && p["memory"] == "works");
    CHECK(said.back() == "end, 10 work, 0 to look at, 0 fail, 0 not tried");
    facts.bad_starts = 2;
    facts.gps_lines = 0;
    CHECK(ask(12)["battery"] == "look" && ask()["start"] == "look" && ask()["gps"] == "fails");
    // Bluetooth was stuck, and the tracker ended that itself (v0.1.266).
    facts = {3900, 23, false, true, true, true, true, 500, 5000, 20000, 0, "Bluetooth:1", true};
    CHECK(ask()["start"] == "look" && said[1] == "start look: again, by itself (Bluetooth:1)");
    // Nothing in it says who they are or where it is.
    for (const auto& line : said)
        CHECK(line.find("T1000-E ") == std::string::npos && line.find("43.") == std::string::npos);
}
int main() {
    words();
    the_log();
    named_records();
    the_drive();
    others_flash();
    one_button();
    answers_arrive();
    no_bumps();
    thinned();
    the_button();
    what_it_notices();
    new_words();
    help();
    a_bike();
    its_circle();
    found_again();
    last_words();
    over_the_cable();
    followed(By::meshtastic);
    followed(By::meshcore);
    followed(By::bluetooth);
    set_up();
    a_second_device();
    strangers();
    routes();
    return meshable_test::summary("test_tracker");
}
