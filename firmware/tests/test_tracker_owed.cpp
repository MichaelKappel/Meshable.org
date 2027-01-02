// What makes a tracker useful (v0.1.268; owner, 2027-01-01: "if they can't reach the
// receiver radio for a while they should send all the missing location data from the
// missing time", "Can I also signal an alarm remotely", "any device can be used like a
// tracker"): nothing is lost out of reach, the alarm, its day, and a Pager as one.
#include "tracker_field.hpp"

using namespace meshable;
using namespace sim;
using contacts::Key;
using View = App::View;
using Alarm = contacts::TrackerView::Alarm;

namespace {
// Paired, and heard over one way only.
struct Followed : Field {
    explicit Followed(By by) : Field(by), way(by) {
        meet();
        if (way == By::bluetooth) tag.radio.in_range = false;
        reach(true);
    }
    void reach(bool yes) {
        a.mt_radio.in_range = a.mc_radio.in_range = yes && way != By::bluetooth;
        a.link.in_range = tag.link.in_range = yes && way == By::bluetooth;
    }
    const By way;
};
const contacts::TrackerView& view(Field& f) {
    return *f.a.app->trackers().find(f.card().id);
}
std::uint64_t sent(Field& f) {
    return f.tag.node.stats().sent + f.tag.core.stats().sent;
}
// Hours away, and nobody asks or opens anything: everything comes, the newest place
// first, over each way there is.
void nothing_is_lost() {
    for (const auto by : {By::meshtastic, By::meshcore, By::bluetooth}) {
        Followed f(by);
        f.walk(300);
        REQUIRE(f.path() && !f.path()->lacks());
        const auto had = f.path()->complete;
        f.reach(false);
        f.who.way = {{900, 2000}, {300, 2000}, {300, 200}, {1500, 200}, {1500, 1200}};
        f.walk(600);
        const auto quiet = sent(f);
        f.walk(3 * 3600);
        // While nobody hears it, it does not shout all the time.
        std::printf("%u packets in three hours alone\n", static_cast<unsigned>(sent(f) - quiet));
        CHECK(sent(f) - quiet < 120);
        CHECK(f.path()->complete == had);
        f.reach(true);
        int waited = 0;
        while (waited < 900 && f.path()->newest < morning + 11000) {
            f.walk(1);
            ++waited;
        }
        // Where it is now comes first, and the page says what goes on.
        CHECK(waited < 320);
        if (by != By::bluetooth) {
            CHECK(f.path()->lacks());
            f.open_it();
            CHECK(f.a.shows("Getting what was missed since"));
            sim::home(f.a);
        }
        int more = 0;
        while (more < 1800 && f.path()->lacks()) {
            f.walk(1);
            ++more;
        }
        std::printf("heard after %d s, all there %d s later\n", waited, more);
        CHECK(more < 600);
        f.walk(120);
        CHECK(!f.path()->lacks() && farthest(f.tag.it->log(), *f.path(), had) < 40);
        // And then it is as quiet as before.
        const auto after = sent(f);
        f.walk(600);
        CHECK(sent(f) - after <= 16);
    }
}
// Its battery was empty meanwhile, or somebody pressed its button: it goes on from
// where they are.
void over_a_restart() {
    Followed f(By::meshtastic);
    f.walk(900);
    REQUIRE(f.path());
    const auto had = f.path()->complete;
    CHECK(had > 600);
    f.reach(false);
    f.walk(1200);
    f.tag.it->goodbye(false, f.tag.now);
    f.tag.boot();
    f.walk(1200);
    f.reach(true);
    REQUIRE(f.until([&] { return f.path()->newest > morning + 3000; }, 900));
    f.walk(300);
    CHECK(!f.path()->lacks() && farthest(f.tag.it->log(), *f.path(), had) < 40);
    // It did not begin anew: what they had is still there.
    CHECK(f.path()->steps[0].when < had);
}
// "Make sure the trackers always record every 60 seconds no matter how often they are
// set to transmit" (owner, 2027-01-01). Along a street, where nothing else is a reason
// to write a place down, and with a receiver that needs its time.
void every_minute() {
    for (const auto every : {60u, 120u, 300u, 600u, 1800u, tk::Profile::never})
        for (const bool saves : {false, true}) {
            Field f(By::meshtastic);
            f.meet(every);
            auto p = f.tag.it->profile();
            p.saver = saves;
            f.set(p);
            f.who.way = {{0, 0}, {20000, 0}};
            f.who.noise = 0.01;
            f.sky_s = 7;
            f.walk(120, 0.5);
            const auto& log = f.tag.it->log();
            const auto first = log.size();
            const auto on = f.receiver_s;
            f.walk(3600, 0.5);
            CHECK(log.size() - first >= 59);
            for (auto i = first; i < log.size(); ++i)
                CHECK(log[i].when - log[i - 1].when <= 62 && !(log[i].marks & PlaceLog::broken));
            // Saving its battery, the receiver is off for most of each minute.
            CHECK(saves ? f.receiver_s - on < 1500 : f.receiver_s - on == 3600);
        }
}
const Walker::Corners far_away{{0, 0}, {5000, 0}, {5000, 9000}, {60000, 9000}};
// Five minutes unless its owner says something else.
void how_often_it_sends() {
    unsigned at[3]{};
    for (const auto every : {0u, 60u, 1800u}) {
        Field f(By::meshtastic);
        f.meet(every);
        CHECK(every || f.tag.it->profile().every_s == 300);
        f.bluetooth(false);
        f.who.way = far_away;
        f.walk(600);
        std::uint32_t newest = 0;
        auto& times = at[every == 60 ? 1 : every ? 2 : 0];
        for (int i = 0; i < 7200; ++i) {
            f.walk(1);
            times += f.path() && f.path()->newest != newest;
            newest = f.path() ? f.path()->newest : 0;
        }
        CHECK(!f.path()->lacks() && farthest(f.tag.it->log(), *f.path()) < 40);
    }
    std::printf("in two hours: %u by itself, %u each minute, %u each half hour\n", at[0], at[1],
                at[2]);
    CHECK(at[0] >= 22 && at[0] <= 26 && at[1] >= 90 && at[1] <= 122 && at[2] >= 4 && at[2] <= 6);
}
// "...infrequently as never if they are just getting details for history when they are
// bluetooth or wifi range" (owner, 2027-01-01).
void never_by_lora() {
    for (const auto by : {By::meshtastic, By::meshcore}) {
        Field f(by);
        f.meet(0);
        f.on("A dog or cat");
        for (int i = 0; i < 3; ++i) {
            REQUIRE(f.a.choose("Sends its place every"));
            f.walk(4, 0);
        }
        CHECK(!f.tag.it->profile().sends() && f.tag.it->profile().saver);
        CHECK(f.a.shows("Sends its place by LoRa") && f.a.shows("never") &&
              f.a.shows("when you are near"));
        REQUIRE(f.a.choose("Tells me when..."));
        CHECK(!f.a.shows("It is out of reach") && f.a.shows("It gets hot"));
        sim::home(f.a);
        f.walk(120);
        f.bluetooth(false);
        f.who.way = far_away;
        f.walk(120);
        const auto before = sent(f);
        const auto had = f.path() ? f.path()->newest : 0;
        f.walk(3 * 3600);
        std::printf("never: %u packets in three hours\n", static_cast<unsigned>(sent(f) - before));
        CHECK(sent(f) - before <= 4 && (f.path() ? f.path()->newest : 0) == had);
        CHECK(!f.a.shows("out of reach") && !view(f).lost);
        // Somebody wants to know it now: one answer, by LoRa.
        f.open_it();
        REQUIRE(f.a.choose("Where is it now?"));
        CHECK(f.until([&] { return f.path() && f.path()->newest > morning + 10800; }, 60));
        sim::home(f.a);
        const auto once = sent(f);
        f.walk(900);
        CHECK(sent(f) - once <= 4);
        // And what cannot wait comes as from any other.
        f.tag.it->help(f.tag.now);
        f.walk(40, 0);
        CHECK(f.a.shows("Help is needed"));
        f.a.key(Key::select);
        f.walk(90, 0);
        CHECK(!f.tag.it->helping(f.tag.now));
        f.walk(1900);  // followed for half an hour, then quiet again
        const auto after = sent(f);
        f.walk(900);
        CHECK(sent(f) - after <= 2);
        // Home again: everything is there, and nobody has asked for it.
        sim::home(f.a);
        f.bluetooth(true);
        const auto back = f.tag.now;
        const auto walked = morning + static_cast<std::uint32_t>(back / 1000) - 120;
        CHECK(f.until([&] { return f.path()->newest > walked && !f.path()->lacks(); }, 600));
        std::printf("near again: all there after %u s\n",
                    static_cast<unsigned>((f.tag.now - back) / 1000));
        CHECK(farthest(f.tag.it->log(), *f.path(), had) < 60 && sent(f) - after <= 2);
        // It lies still and asleep when they come: then it takes its next waking.
        f.bluetooth(false);
        f.walk(1800);
        f.walk(1000, 0);
        CHECK(f.tag.it->dozing());
        f.bluetooth(true);
        const auto asleep = f.tag.now;
        const auto last = f.tag.it->log()[f.tag.it->log().size() - 1].when;
        CHECK(f.until([&] { return f.path()->complete >= last; }, 1900));
        std::printf("near while it sleeps: after %u s\n",
                    static_cast<unsigned>((f.tag.now - asleep) / 1000));
        // After a restart its owner does not know how it is set, and learns it.
        f.bluetooth(false);
        f.restart_owner();
        f.walk(7200, 0);
        CHECK(view(f).heard && !view(f).state.profile.sends());
        // Even at rest an alarm gets through.
        f.open_it();
        REQUIRE(f.a.choose("Ring its alarm"));
        sim::home(f.a);
        CHECK(f.until([&] { return f.tag.it->alarming(f.tag.now); }, 2400));
        f.walk(2400);
        const auto quiet = sent(f);
        f.walk(3600);
        CHECK(sent(f) - quiet <= 4);
    }
}
// The owner's device was off. It asks by itself, and gets the last day.
void its_owner_was_off() {
    Followed f(By::meshtastic);
    f.walk(2400);
    f.restart_owner();
    f.walk(2);
    CHECK(!f.path());
    REQUIRE(f.until([&] { return f.path() && !f.path()->lacks() && f.path()->size > 3; }, 60));
    f.walk(60);
    CHECK(farthest(f.tag.it->log(), *f.path()) < 40);
    CHECK(f.path()->steps[0].when < morning + 400);
}
// At the edge of the range, where every third packet is lost, and after more than a day
// away: still nothing is missing, and it takes only longer.
void a_bad_radio_and_two_days() {
    Followed f(By::meshtastic);
    f.walk(300);
    REQUIRE(f.path());
    const auto had = f.path()->complete;
    f.reach(false);
    for (int day = 0; day < 2; ++day) {
        f.who.at_m = 0;
        f.walk(1800);
        f.walk(22 * 3600, 0);
    }
    f.ether.lost_percent = 33;
    f.reach(true);
    const auto back = f.tag.now;
    REQUIRE(f.until([&] { return f.path() && f.path()->newest > morning + 150000; }, 1200));
    REQUIRE(f.until([&] { return !f.path()->lacks(); }, 1800));
    f.walk(60, 0);
    std::printf("two days, a third lost: all there after %u s, %u places\n",
                static_cast<unsigned>((f.tag.now - back) / 1000),
                static_cast<unsigned>(f.path()->size));
    CHECK(!f.path()->lacks() && farthest(f.tag.it->log(), *f.path(), had) < 60);
}
// It saves its battery and hears nothing most of the time: the alarm waits for its next
// word, and rings then.
void an_alarm_wakes_it() {
    Followed f(By::meshtastic);
    f.on("A bike or vehicle");
    f.walk(60);
    f.walk(1000, 0);
    REQUIRE(f.tag.it->dozing());
    f.open_it();
    REQUIRE(f.a.choose("Ring its alarm"));
    CHECK(f.until([&] { return f.tag.it->alarming(f.tag.now); }, 2400));
    CHECK(f.until([&] { return view(f).alarm == Alarm::rings; }, 60));
}
// A second owner gets what comes from now on, not where it was before.
void a_new_owner() {
    Field f(By::meshtastic);
    f.walk(1800);  // nobody has paired with it yet; it knows where it was
    REQUIRE(f.tag.it->log().size() > 20);
    f.tag.it->held(f.tag.now);
    const auto before = f.tag.it->log()[f.tag.it->log().size() - 1].when;
    f.meet();
    f.walk(300);
    REQUIRE(f.path());
    CHECK(f.path()->steps[0].when >= before && !f.path()->lacks());
}

// "Find my device": it rings until somebody presses its button.
void the_alarm() {
    for (const auto by : {By::meshtastic, By::meshcore, By::bluetooth}) {
        Followed f(by);
        f.walk(60);
        f.open_it();
        REQUIRE(f.a.choose("Ring its alarm"));
        CHECK(f.a.shows("Calling it..."));
        REQUIRE(f.until([&] { return f.tag.it->alarming(f.tag.now); }, 30));
        CHECK(f.tag.heard(tk::Sound::alarm) == 1);
        REQUIRE(f.until([&] { return f.a.shows("It is ringing, 4:"); }, 30));
        CHECK(f.a.shows("Stop the alarm") && f.tag.it->chased(f.tag.now));
        // Found: its button is enough, and its owner hears of it.
        f.tag.it->pressed(f.tag.now);
        CHECK(!f.tag.it->alarming(f.tag.now) && f.tag.it->pairing(f.tag.now) == false);
        REQUIRE(f.until([&] { return lines_with(f, "Somebody has found me") == 1; }, 60));
        REQUIRE(f.a.choose("Where is it now?"));
        REQUIRE(f.until([&] { return view(f).alarm == Alarm::none; }, 60));
        CHECK(f.a.shows("Ring its alarm") && !f.a.shows("ringing"));
        // And its owner can stop it, too.
        REQUIRE(f.a.choose("Ring its alarm"));
        REQUIRE(f.until([&] { return view(f).alarm == Alarm::rings; }, 60));
        REQUIRE(f.a.choose("Stop the alarm"));
        REQUIRE(f.until([&] { return view(f).alarm == Alarm::none; }, 60));
        CHECK(!f.tag.it->alarming(f.tag.now) && f.tag.heard(tk::Sound::quiet) == 2);
        // By itself it ends, too, even when nobody can tell it.
        REQUIRE(f.a.choose("Ring its alarm"));
        REQUIRE(f.until([&] { return view(f).alarm == Alarm::rings; }, 60));
        f.reach(false);
        f.walk(310, 0);
        CHECK(!f.tag.it->alarming(f.tag.now) && view(f).alarm == Alarm::none);
    }
}
// Out of reach it waits, for hours, beside everything else that is asked.
void an_alarm_waits() {
    Followed f(By::meshtastic);
    f.walk(120);
    f.reach(false);
    f.open_it();
    REQUIRE(f.a.choose("Ring its alarm"));
    REQUIRE(f.until([&] { return f.a.shows("It rings as soon as it hears this."); }, 200));
    REQUIRE(f.a.choose("Where is it now?"));
    f.walk(4000);
    CHECK(view(f).alarm == Alarm::wanted);
    f.reach(true);
    REQUIRE(f.until([&] { return f.tag.it->alarming(f.tag.now); }, 310));
    // Not wanted any more before it was heard at all.
    Followed g(By::meshtastic);
    g.reach(false);
    g.open_it();
    REQUIRE(g.a.choose("Ring its alarm"));
    REQUIRE(g.a.choose("Stop the alarm"));
    // It was called once: it gets the word as well, as long as it could ring.
    CHECK(view(g).alarm == Alarm::stopping);
    g.walk(310, 0);
    CHECK(view(g).alarm == Alarm::none);
    // A tracker whose program does not know the alarm beeps.
    Field old(By::bluetooth);
    old.meet();
    old.open_it();
    REQUIRE(old.a.choose("Ring its alarm"));
    auto no = tk::line(tk::Kind::sorry);
    (void)no.add(static_cast<std::uint32_t>(tk::Kind::alarm));
    contacts::Event e{};
    tk::LineText text;
    e.kind = contacts::EventKind::received;
    e.peer = old.tag.link.address;
    REQUIRE(tk::write(no, text) && e.frame.text.assign(text));
    e.frame.id = 77;
    old.a.link.events.push_back(e);
    old.walk(1, 0);
    CHECK(old.a.shows("It needs its new program for that."));
}
// A dog that has run off: its owner is told that it is out of reach, and when it is
// back. Only when they want that.
void out_of_reach() {
    for (const bool wants : {true, false}) {
        Followed f(By::meshtastic);
        if (wants) {
            f.on("A dog or cat");
            const auto& p = f.tag.it->profile();
            REQUIRE(f.until([&] { return p.away && p.hot == 40; }, 30));
            REQUIRE(f.a.choose("Tells me when..."));
            CHECK(f.a.shows("It is out of reach"));
        }
        sim::home(f.a);
        f.walk(60);
        f.reach(false);
        CHECK(!f.until([&] { return f.a.shows("out of reach"); }, 1900));
        CHECK(f.until([&] { return f.a.shows("out of reach"); }, 400) == wants);
        CHECK(view(f).lost == wants);
        f.reach(true);
        CHECK(f.until([&] { return f.a.shows("is back in reach"); }, 400) == wants);
        CHECK(!view(f).lost);
    }
}
// Where it was, and how long.
void its_day() {
    Followed f(By::meshtastic);
    f.walk(600);
    f.walk(1500, 0);
    f.walk(600);
    f.walk(900, 0);
    f.open_it();
    REQUIRE(f.a.choose("Where it was"));
    f.walk(1, 0);
    CHECK(f.a.shows("its day") && f.a.shows("here since") && f.a.shows("stayed") &&
          f.a.shows("went"));
    contacts::TrackerDay day;
    day.look(f.path(), morning + static_cast<std::uint32_t>(f.tag.now / 1000));
    REQUIRE(day.size() == 4);
    CHECK(day[0].stay && day[0].open && !day[1].stay && day[2].stay && !day[3].stay);
    CHECK(day[2].to - day[2].from > 1200 && day[2].to - day[2].from < 1700);
    CHECK(day[1].metres > 500 && day[1].metres < 800);
    f.a.key(Key::select);  // that place on the map
    CHECK(f.a.shows("Map"));
    f.a.key(Key::back);
    CHECK(f.a.shows("its day"));
    f.a.key(Key::back);
    CHECK(f.a.shows("Ring its alarm"));
    day.look(nullptr, 0);
    CHECK(!day.size());
}

// "Location update and message updates should be separate and one should link to the
// map and one should link to messages"; "one mile by default, otherwise don't make it
// a notification" (owner, 2027-01-01).
void its_moves_are_news() {
    using contacts::PlaceNews;
    Followed f(By::meshtastic);
    f.who.way = {{0, 0}, {9000, 0}};
    f.walk(60, 0);
    // The first place is shown, and opens the map there; then it is known.
    sim::home(f.a);
    f.walk(1, 0);
    CHECK(f.a.shows("New place: T1000-E ") && !f.a.shows("New message"));
    REQUIRE(f.a.choose("New place:"));
    f.walk(2, 0);
    CHECK(f.a.app->map_open() && f.a.shows("Map  T1000-E "));
    f.a.key(Key::back);
    CHECK(f.a.app->view() == View::list);
    f.walk(1, 0);
    CHECK(!f.a.shows("New "));
    // A walk in the neighbourhood is on the map, and nobody is told of it.
    while (f.a.app->take_chime())
        ;
    const auto lit = f.a.app->attention();
    const auto before = f.who.truth();
    while (places::metres(before, f.who.truth()) < 1500)
        f.walk(20);
    CHECK(!f.a.shows("New ") && !f.a.app->take_chime() && f.a.app->attention() == lit);
    CHECK(f.path()->length > 1300);
    // Past a mile it is, once, however far it goes on.
    while (places::metres(before, f.who.truth()) < 1700)
        f.walk(20);
    CHECK(f.a.shows("New place: T1000-E ") && f.a.app->attention() == lit + 1);
    CHECK(f.a.app->take_chime() == meshable::sound::Chime::message);
    f.walk(1500);
    CHECK(f.a.app->attention() == lit + 1 && f.a.app->chat().size() == 0);
    // A message beside it has a line of its own, and both stay until they are opened.
    f.level = 9;
    REQUIRE(f.until([&] { return f.a.shows("New message: T1000-E "); }, 120));
    CHECK(f.a.shows("New place: T1000-E "));
    REQUIRE(f.a.choose("New message:"));
    CHECK(f.a.app->view() == View::chat && f.a.shows("battery is low"));
    // Back leads to where one came from, and the place is still not looked at.
    f.a.key(Key::back);
    f.walk(1, 0);
    CHECK(f.a.app->view() == View::list && !f.a.shows("New message") && f.a.shows("New place"));
    // 500 feet for a dog, chosen on this device alone, and kept there.
    f.open_it();
    CHECK(f.a.shows("Place alert after") && f.a.shows("1 mile"));
    const auto orders = f.a.app->trackers().find(f.card().id)->waiting;
    REQUIRE(f.a.choose("Place alert after"));
    CHECK(f.a.shows("half a mile") && f.a.shows("never"));
    REQUIRE(f.a.choose("500 feet"));
    CHECK(f.a.shows("500 feet") && f.a.app->trackers().find(f.card().id)->waiting == orders);
    f.walk(30, 0);
    sim::home(f.a);
    f.walk(2, 0);
    const auto there = f.who.truth();
    while (places::metres(there, f.who.truth()) < 120)
        f.walk(10);
    CHECK(!f.a.shows("New place"));
    f.walk(120);
    CHECK(f.a.shows("New place"));
    // Over a restart of this device: the distance, and where it was looked at last.
    f.open_it();
    f.walk(30, 0);
    sim::home(f.a);
    f.walk(2, 0);
    f.restart_owner();
    f.walk(120, 0);
    CHECK(f.path() && !f.a.shows("New place"));
    f.walk(240);
    CHECK(f.a.shows("New place"));
    // A tracker follows nobody.
    sim::home(f.a);
    REQUIRE(f.a.choose("Places"));
    REQUIRE(f.a.choose("This device as a tracker"));
    CHECK(f.a.shows("Pair with somebody first.") && !f.a.shows("> "));
    // Never: it is on the map, and that is all.
    f.open_it();
    REQUIRE(f.a.choose("Place alert after"));
    REQUIRE(f.a.choose("never"));
    sim::home(f.a);
    f.walk(1500);
    CHECK(!f.a.shows("New place") && f.a.shows("T1000-E "));
}
void the_rule() {
    using contacts::PlaceNews;
    contacts::ContactBook book;
    contacts::PlaceNews news;
    contacts::PeoplePlaces people;
    std::vector<contacts::DeviceId> ids;
    for (std::uint8_t i = 1; i <= 16; ++i) {
        contacts::Card c{};
        c.id[0] = i;
        c.name.assign("Somebody");
        REQUIRE(book.put_remote(c) == contacts::ContactBook::Put::added);
        ids.push_back(c.id);
        CHECK(people.put(c.id, chicago, 0, 0, 1000 + i));
        CHECK(!news.put(c.id, chicago, 0, false, true));  // shown, without a word
    }
    CHECK(news.newest(people)->who == ids[15]);
    for (std::size_t i = 0; i < 16; ++i) {
        news.looked(ids[i], chicago, i % 2);
        news.choose(ids[i], static_cast<unsigned>(i % PlaceNews::levels));
        CHECK(!news.fresh(ids[i]) && news.level(ids[i]) == i % PlaceNews::levels);
    }
    CHECK(!news.newest(people));
    // Just short of each distance, and just past it.
    for (const bool miles : {true, false})
        for (unsigned l = 0; l < PlaceNews::levels; ++l) {
            const auto far = l < PlaceNews::never ? PlaceNews::metres(l, miles) : 200000;
            news.looked(ids[l], chicago, false);
            CHECK(!news.put(ids[l], places::moved(chicago, far * 0.99, 0), 0, false, miles));
            CHECK(news.put(ids[l], places::moved(chicago, far * 1.01, 0), 0, false, miles) ==
                  (l < PlaceNews::never));
            CHECK(!news.put(ids[l], places::moved(chicago, far * 3, 0), 0, false, miles));
        }
    // A place that is only roughly known has to be farther than that.
    news.looked(ids[0], chicago, false);
    CHECK(!news.put(ids[0], places::moved(chicago, 2000, 0), 3000, false, true));
    // One that somebody sent on purpose is always shown.
    CHECK(!news.put(ids[6], chicago, 0, true, true) && news.fresh(ids[6]));
    // Somebody never met, heard on a busy mesh, is none until one wants to know.
    contacts::PlaceNews other;
    CHECK(other.level(ids[3], false) == PlaceNews::never);
    CHECK(!other.put(ids[3], chicago, 0, false, true, false) && !other.fresh(ids[3]));
    CHECK(!other.put(ids[3], chicago, 0, true, true, false) && other.fresh(ids[3]));
    other.choose(ids[3], 1);
    other.looked(ids[3], chicago, false);
    CHECK(other.put(ids[3], places::moved(chicago, 400, 0), 0, false, true, false));
    std::uint8_t b[contacts::records::place_news_max];
    const auto n = news.encode(b, sizeof b);
    CHECK(n > 2 && n <= sizeof b && news.take_unsaved() && !news.take_unsaved());
    contacts::PlaceNews again;
    again.decode(b, n, book);
    for (std::size_t i = 0; i < 16; ++i)
        CHECK(again.level(ids[i]) == news.level(ids[i]));
    // Where a tracker was is known again, where a person was is not.
    CHECK(!again.put(ids[9], chicago, 0, false, true) && !again.fresh(ids[9]));
    CHECK(!again.put(ids[10], chicago, 0, false, true) && again.fresh(ids[10]));
    for (std::size_t cut = 0; cut < n; ++cut)
        again.decode(b, cut, book);
    b[0] = 2;
    again.decode(b, n, book);
    CHECK(again.level(ids[0]) == PlaceNews::usual);
    news.forget(ids[0]);
    CHECK(news.level(ids[0]) == PlaceNews::usual && news.take_unsaved());
}

// ---- any device as a tracker ------------------------------------------------------------
struct Lending : Pair {
    clocks::Clock ta, tb;
    Lending() {
        a.provision(false);
        b.provision(false);
        CHECK(sim::pair(a, b));
        for (auto* t : {&ta, &tb})
            CHECK(t->set(clocks::Source::computer, morning, a.now));
        attach();
    }
    void attach() {
        a.app->attach_clock(&ta);
        b.app->attach_clock(&tb);
        da.attach();
        db.attach();
    }
    void walk(int seconds, double speed) {
        for (int i = 0; i < seconds; ++i) {
            north += speed;
            at_a = places::Point{chicago.lat + static_cast<std::int32_t>(north * 90), chicago.lon};
            at_b = chicago;
            go(1000);
        }
    }
    void reach(bool yes) {
        a.link.in_range = b.link.in_range = a.mt_radio.in_range = b.mt_radio.in_range = yes;
    }
    const contacts::TheirPath* path() {
        return b.app->place_data().paths.find(b.app->state().book.at(0)->card.id);
    }
    double north = 0;
};
void a_pager_as_a_tracker() {
    Lending f;
    sim::home(f.a);
    REQUIRE(f.a.choose("Places"));
    REQUIRE(f.a.choose("This device as a tracker"));
    CHECK(f.a.shows("until you switch it off"));
    const std::string watcher = f.a.app->state().book.at(0)->card.name.chars.data();
    REQUIRE(f.a.choose(watcher.c_str()));
    CHECK(f.a.shows("follows this device"));
    f.walk(400, 1.4);
    REQUIRE(f.path() && f.path()->size > 1 && !f.path()->lacks());
    // For who follows it, it looks like a tracker; what only a tracker has is not there.
    const std::string lent = f.b.app->state().book.at(0)->card.name.chars.data();
    sim::home(f.b);
    REQUIRE(f.b.choose("Places"));
    REQUIRE(f.b.choose(lent.c_str()));
    CHECK(f.b.shows("Ring its alarm") && f.b.shows("Where it was") && !f.b.shows("Its settings") &&
          !f.b.shows("Routes on it"));
    // Out of reach and back: everything is there, unasked.
    f.reach(false);
    f.walk(1500, 1.4);
    const auto had = f.path()->complete;
    f.reach(true);
    for (int i = 0; i < 60 && (f.path()->lacks() || f.path()->complete < had + 1400); ++i)
        f.walk(10, 1.4);
    CHECK(!f.path()->lacks() && f.path()->complete > had + 1400);
    // It rings there, and says when it is found.
    REQUIRE(f.b.choose("Ring its alarm"));
    REQUIRE(f.until([&] { return f.a.shows("looks for this device"); }));
    REQUIRE(f.until([&] { return f.b.shows("It is ringing"); }));
    f.a.key(Key::select);
    CHECK(!f.a.shows("looks for this device"));
    REQUIRE(f.until([&] { return f.b.app->chat().size() == 1; }));
    CHECK(std::strstr(f.b.app->chat().at(0)->text.chars.data(), "Somebody has found me"));
    // It stays one over a restart, until its owner switches it off.
    f.a.boot();
    f.attach();
    f.walk(30, 1.4);
    sim::home(f.a);
    REQUIRE(f.a.choose("Places"));
    CHECK(f.a.shows("This device as a tracker") && f.a.shows("on"));
    REQUIRE(f.a.choose("This device as a tracker"));
    REQUIRE(f.a.choose("Stop being a tracker"));
    f.walk(60, 1.4);
    const auto last = f.path()->newest;
    f.walk(300, 1.4);
    CHECK(f.path()->newest == last && !f.a.app->place_data().shares.size());
    sim::home(f.b);
    REQUIRE(f.b.choose("Places"));
    REQUIRE(f.b.choose(lent.c_str()));
    CHECK(!f.b.shows("Ring its alarm"));
}
}  // namespace

int main() {
    nothing_is_lost();
    over_a_restart();
    its_owner_was_off();
    a_bad_radio_and_two_days();
    every_minute();
    how_often_it_sends();
    never_by_lora();
    an_alarm_wakes_it();
    a_new_owner();
    the_alarm();
    an_alarm_waits();
    out_of_reach();
    its_day();
    the_rule();
    its_moves_are_news();
    a_pager_as_a_tracker();
    return meshable_test::summary("tracker_owed");
}
