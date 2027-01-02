#pragma once
// A whole tracker beside its owner's whole Pager, walked about in a simulated town.
#include "meshable/tracker/check.hpp"
#include "tracker_sim.hpp"
#include <functional>

namespace sim {
namespace clocks = meshable::clocks;
namespace places = meshable::places;
using tk::PlaceLog;
inline constexpr std::uint32_t morning = 1798646400;  // 2026-12-30 16:00 UTC

// ---- whole devices --------------------------------------------------------------------
enum class By { meshtastic, meshcore, bluetooth };
struct Field : Pair {
    Walker who;
    Tag tag{air, ether, 0x33};
    clocks::Clock time;
    unsigned level = 77;
    int sky_s = 0, searched = 0;  // how long its receiver needs; how long it has run
    unsigned receiver_s = 0, orders = 0;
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
            const bool on = tag.it->wants_places(tag.now);
            searched = on ? searched + 1 : 0;
            receiver_s += on;
            if (tag.sees_sky && searched > sky_s)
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
    // `every`: how often it is told to send its place, in seconds; 0: as it comes.
    void meet(std::uint32_t every = 60) {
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
        if (!every) return;
        auto p = tag.it->profile();
        p.every_s = every;
        set(p);
        CHECK(tag.it->profile().every_s == every);
    }
    void set(const tk::Profile& p) {
        auto l = tk::line(tk::Kind::set);
        tk::put(l, p);
        tk::LineText text;
        contacts::Event e{};
        e.kind = contacts::EventKind::received;
        e.peer = a.link.address;
        e.frame.id = 1000 + ++orders;
        REQUIRE(tk::write(l, text) && e.frame.text.assign(text));
        tag.link.events.push_back(e);
        walk(4, 0);
    }
    void bluetooth(bool yes) { a.link.in_range = tag.link.in_range = yes; }
    // The owner's device is switched off and on.
    void restart_owner() {
        a.boot();
        a.app->attach_clock(&time);
        da.attach();
    }
    const contacts::Card& card() { return a.app->state().book.at(0)->card; }
    const contacts::TheirPath* path() { return a.app->place_data().paths.find(card().id); }
    // What it is on, chosen on its page; that page stays open.
    void on(const char* what) {
        open_it();
        REQUIRE(a.choose("Its settings"));
        walk(4, 0);
        REQUIRE(a.choose("It is on"));
        REQUIRE(a.choose(what));
        walk(8, 0);
    }
    void open_it() {
        sim::home(a);
        REQUIRE(a.choose(card().name.chars.data()));
    }
};
// How far the log is from what was told of it, in metres.
inline float farthest(const PlaceLog& log, const contacts::TheirPath& p, std::uint32_t since = 0) {
    float worst = 0;
    for (std::size_t i = 0; i < log.size(); ++i) {
        const auto s = log[i];
        if (s.when < since || s.when > p.newest) continue;
        float best = 1e9f;
        for (std::size_t k = 1; k < p.size; ++k)
            best = std::min(best, places::beside(s.at, p.steps[k - 1].at, p.steps[k].at));
        worst = std::max(worst, best);
    }
    return worst;
}

// How many lines of its news have these words.
inline unsigned lines_with(Field& f, const char* words) {
    unsigned n = 0;
    const auto& chat = f.a.app->chat();
    for (std::size_t i = 0; i < chat.size(); ++i)
        n += std::strstr(chat.at(i)->text.chars.data(), words) != nullptr;
    return n;
}

}  // namespace sim
