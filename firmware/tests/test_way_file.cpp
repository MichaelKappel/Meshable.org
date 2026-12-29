// The way on the memory card (place/way_file.hpp): restarts, pulled cards, cut
// writes, files of others.
#include "check.hpp"
#include "map_card.hpp"
#include "meshable/place/way_file.hpp"
#include "walker.hpp"
#include <memory>

using namespace meshable;
using namespace meshable::places;
using State = Way::State;
using Card = WayKeeper::Card;

namespace {
const std::string now_file = way_now, next_file = way_next;

struct Device {
    std::unique_ptr<Way> way = std::make_unique<Way>();
    std::unique_ptr<WayKeeper> keeper = std::make_unique<WayKeeper>();
    std::uint64_t now{10000};
    Device() { keeper->attach(way.get()); }
    // The main loop and the card's task, one after the other.
    void jobs(sim::MapCard& card, int most = 400) {
        for (int i = 0; i < most; ++i, now += 50)
            if (keeper->take(now)) {
                keeper->work(card);
                keeper->done();
                CHECK(card.closed());
            }
    }
};
struct Trip : Device {
    sim::Walker who;
    std::uint32_t when{1798491600};
    explicit Trip(sim::Walker::Corners corners) { who.way = std::move(corners); }
    void walk(sim::MapCard* card, int seconds) {
        for (int i = 0; i < seconds; ++i) {
            now += 1000;
            (void)way->take(who.step(), now, ++when);
            if (card) jobs(*card, 1);
        }
    }
};
std::string text(const sim::MapCard& card, const std::string& path) {
    const auto f = card.files.find(path);
    return f == card.files.end() ? "" : std::string(f->second.begin(), f->second.end());
}
unsigned count(const std::string& where, const std::string& what) {
    unsigned n = 0;
    for (auto at = where.find(what); at != where.npos; at = where.find(what, at + 1))
        ++n;
    return n;
}
// Every tag that is opened is closed, and nothing comes after the end.
bool whole(const std::string& gpx) {
    std::vector<std::string> open;
    for (std::size_t i = 0; i < gpx.size();) {
        const auto a = gpx.find('<', i);
        if (a == gpx.npos) break;
        const auto b = gpx.find('>', a);
        if (b == gpx.npos) return false;
        auto tag = gpx.substr(a + 1, b - a - 1);
        i = b + 1;
        if (tag.empty()) return false;
        if (tag[0] == '?' || tag.back() == '/') continue;
        if (tag[0] == '/') {
            if (open.empty() || open.back() != tag.substr(1)) return false;
            open.pop_back();
        } else {
            open.push_back(tag.substr(0, tag.find(' ')));
        }
    }
    return open.empty() && gpx.size() > 7 && gpx.compare(gpx.size() - 7, 7, "</gpx>\n") == 0;
}
bool alike(const Way& a, const Way& b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (a[i].at != b[i].at || a[i].when != b[i].when || a[i].gap != b[i].gap) return false;
    return true;
}
const sim::Walker::Corners corners = {{0, 0}, {300, 0}, {300, 400}, {800, 400}, {800, 1000}};

void kept_while_walking() {
    sim::MapCard card;
    Trip t(corners);
    CHECK(t.keeper->card() == Card::none);
    t.keeper->card_in();
    CHECK(t.keeper->card() == Card::reading);
    t.jobs(card);
    CHECK(t.keeper->card() == Card::kept && card.files.empty());
    t.way->start(77, t.now);
    t.way->call("2026-12-28 1405");
    t.walk(&card, 200);
    // Something is there soon, and every state of the file is whole.
    CHECK(whole(text(card, now_file)) && !card.files.count(next_file));
    CHECK(text(card, now_file).find("<cmt>recording</cmt><number>77</number>") !=
          std::string::npos);
    CHECK(text(card, now_file).find("<name>2026-12-28 1405</name>") != std::string::npos);
    const auto early = t.way->size();
    for (int i = 0; i < 12; ++i) {
        t.walk(&card, 60);
        CHECK(whole(text(card, now_file)));
        // At most the last 20 seconds and a few bends are missing.
        CHECK(count(text(card, now_file), "<trkpt") + 9 > t.way->size());
    }
    CHECK(t.way->size() > early);
    CHECK(text(card, now_file).find("<time>2026-12-2") != std::string::npos);

    // The device restarts in the middle of it and goes on by itself.
    Device after;
    after.keeper->card_in();
    after.jobs(card);
    CHECK(after.way->state() == State::recording && after.way->id() == 77);
    CHECK(std::string(after.way->name()) == "2026-12-28 1405");
    CHECK(after.way->size() == count(text(card, now_file), "<trkpt"));
    CHECK(after.keeper->card() == Card::kept);
    for (std::size_t i = 0; i < after.way->size(); ++i)
        CHECK((*after.way)[i].at == (*t.way)[i].at && (*after.way)[i].when == (*t.way)[i].when);

    // On the way back it says so, and a restart goes on with that.
    after.way->follow(false);
    after.jobs(card);
    CHECK(text(card, now_file).find("<cmt>back home</cmt>") != std::string::npos);
    CHECK(whole(text(card, now_file)));
    Device again;
    again.keeper->card_in();
    again.jobs(card);
    CHECK(again.way->state() == State::following && !again.way->forth());
    CHECK(alike(*again.way, *after.way));
    again.way->follow(true);
    again.jobs(card);
    Device forth;
    forth.keeper->card_in();
    forth.jobs(card);
    CHECK(forth.way->state() == State::following && forth.way->forth());
    forth.way->stop();
    forth.jobs(card);
    CHECK(text(card, now_file).find("<cmt>stopped  </cmt>") != std::string::npos);
    CHECK(card.files.size() == 1);
}

void a_new_one() {
    sim::MapCard card;
    Trip t(corners);
    t.keeper->card_in();
    for (int i = 0; i < 4; ++i) {  // four walks on the same day
        t.who.at_m = 0;
        t.way->start(static_cast<std::uint32_t>(100 + i), t.now);
        t.way->call("2026-12-28");
        t.walk(&card, 150);
        t.way->stop();
        t.jobs(card);
    }
    CHECK(card.files.size() == 4 && card.files.count("MESHABLE/ROUTES/2026-12-28.gpx") &&
          card.files.count("MESHABLE/ROUTES/2026-12-28 2.gpx") &&
          card.files.count("MESHABLE/ROUTES/2026-12-28 3.gpx"));
    CHECK(text(card, now_file).find("<number>103<") != std::string::npos);
    t.keeper->look();
    t.jobs(card);
    CHECK(t.keeper->listed() && t.keeper->kept() == 3);
    CHECK(std::string(t.keeper->kept(0)) == "2026-12-28 3" &&
          std::string(t.keeper->kept(2)) == "2026-12-28");
    // One of the older ones is taken up again; the last one keeps its place.
    t.keeper->open("2026-12-28");
    CHECK(t.keeper->opening());
    t.jobs(card);
    CHECK(!t.keeper->opening() && !t.keeper->take_unread());
    CHECK(t.way->state() == State::stopped && t.way->copy() && t.way->size() > 1);
    CHECK(card.files.size() == 5 && card.files.count("MESHABLE/ROUTES/2026-12-28 4.gpx"));
    CHECK(text(card, now_file).find("<src>copy</src>") != std::string::npos);
    CHECK(whole(text(card, now_file)));
    // Followed, over a restart, and left for another one: no copies pile up.
    t.way->follow(true);
    t.jobs(card);
    Device after;
    after.keeper->card_in();
    after.jobs(card);
    CHECK(after.way->copy() && after.way->state() == State::following && after.way->forth());
    after.way->stop();
    after.keeper->open("2026-12-28 2");
    after.jobs(card);
    CHECK(card.files.size() == 5 && after.way->copy());
    // Deleting a copy deletes the way it was made of.
    after.keeper->forget();
    after.jobs(card);
    CHECK(after.way->state() == State::none && card.files.size() == 3);
    CHECK(!card.files.count("MESHABLE/ROUTES/2026-12-28 2.gpx") && !card.files.count(now_file));
    // Going on from an older way makes a new one of it.
    after.keeper->open("2026-12-28 3");
    after.jobs(card);
    after.way->go_on(555, after.now);
    CHECK(!after.way->copy() && after.way->id() == 555);
    after.jobs(card);
    CHECK(text(card, now_file).find("<cmt>recording</cmt><number>555<") != std::string::npos);
    CHECK(card.files.count("MESHABLE/ROUTES/2026-12-28 3.gpx") && card.files.size() == 4);
}

void cards_come_and_go() {
    // Without a card the way is there all the same; the card gets it when it comes.
    sim::MapCard card, other;
    Trip t(corners);
    t.way->start(5, t.now);
    t.walk(nullptr, 400);
    t.keeper->card_in();
    t.jobs(card);
    CHECK(t.keeper->card() == Card::kept);
    CHECK(count(text(card, now_file), "<trkpt") == t.way->size());
    // Out for a while.
    t.keeper->card_out();
    t.walk(nullptr, 300);
    CHECK(t.keeper->card() == Card::none);
    t.keeper->card_in();
    t.jobs(card);
    CHECK(count(text(card, now_file), "<trkpt") == t.way->size() && card.files.size() == 1);
    // The same card, on which another device wrote a way meanwhile: both stay.
    Trip x(corners);
    x.keeper->card_in();
    x.way->start(9, x.now);
    x.way->call("Hers");
    x.walk(&other, 200);
    x.way->stop();
    x.jobs(other);
    t.keeper->card_out();
    t.keeper->card_in();
    t.jobs(other);
    CHECK(other.files.size() == 2 && other.files.count("MESHABLE/ROUTES/Hers.gpx"));
    CHECK(text(other, now_file).find("<number>5<") != std::string::npos);
    CHECK(whole(text(other, "MESHABLE/ROUTES/Hers.gpx")));
    // Deleted while its card is out: gone when that card is back, and nothing
    // on a card that has another way.
    t.keeper->card_out();
    t.keeper->forget();
    auto hers = other;
    (void)hers.remove(way_now);
    (void)hers.rename("MESHABLE/ROUTES/Hers.gpx", way_now);
    Device two;
    t.keeper->card_in();
    t.jobs(other);
    CHECK(!other.files.count(now_file) && t.way->state() == State::none);
    t.way->start(6, t.now);
    t.keeper->card_out();
    t.keeper->forget();
    t.keeper->card_in();
    t.jobs(hers);
    CHECK(hers.files.count(now_file) && t.way->id() == 9);
    // Pulled out while an old way is being read: half of it is none.
    sim::Walker::Corners zigzag;
    for (int i = 0; i < 200; ++i)
        zigzag.push_back({i * 12, i % 2 * 25});
    Trip far(zigzag);
    sim::MapCard big;
    far.keeper->card_in();
    far.way->start(3, far.now);
    far.walk(&big, 3500);
    CHECK(text(big, now_file).size() > 2 * 4096);
    Device half;
    half.keeper->card_in();
    half.jobs(big, 2);
    CHECK(half.way->size() > 5 && half.way->state() == State::none);
    half.keeper->card_out();
    CHECK(half.way->size() == 0);
    // Begun while the old one is being read: the new one counts, both are kept.
    half.keeper->card_in();
    half.jobs(big, 2);
    half.way->start(4, half.now);
    sim::Walker w;
    w.way = corners;
    for (int i = 0; i < 100; ++i)
        (void)half.way->take(w.step(), half.now += 1000, 0);
    half.jobs(big);
    CHECK(half.way->id() == 4 && half.way->state() == State::recording);
    CHECK(big.files.size() == 2 && text(big, now_file).find("<number>4<") != std::string::npos);
    CHECK(count(text(big, "MESHABLE/ROUTES/Route.gpx"), "<trkpt") + 9 > far.way->size());
}

// A card is somebody's identity. Where this device's owner walks is never written
// onto a friend's, and what is on that one stays as it is.
void somebody_elses_card() {
    sim::MapCard own, hers;
    hers.id = 78;
    Trip x(corners);
    x.keeper->card_in();
    x.way->start(9, x.now);
    x.walk(&hers, 200);
    x.way->stop();
    x.jobs(hers);
    const auto before = hers.files;
    const auto change = [](Trip& t, sim::MapCard& to) {
        t.keeper->card_out();
        t.keeper->card_in();
        t.jobs(to);
    };
    // While walking: it goes on in memory, and onto the own card afterwards.
    Trip t(corners);
    t.keeper->card_in();
    t.way->start(5, t.now);
    t.walk(&own, 200);
    change(t, hers);
    t.walk(&hers, 200);
    CHECK(t.keeper->card() == Card::other && hers.files == before);
    CHECK(t.way->id() == 5 && t.way->state() == State::recording);
    t.way->follow(false);
    t.walk(&hers, 30);
    t.way->stop();
    t.jobs(hers);
    CHECK(hers.files == before);
    t.keeper->look();
    t.jobs(hers);
    CHECK(t.keeper->listed() && !t.keeper->kept());
    t.way->go_on(5, t.now);
    change(t, own);
    CHECK(t.keeper->card() == Card::kept && whole(text(own, now_file)));
    CHECK(count(text(own, now_file), "<trkpt") == t.way->size() && own.files.size() == 1);
    // Not walked any more: it stays with its card, and hers is what there is now.
    t.way->stop();
    t.jobs(own);
    const auto mine = own.files;
    change(t, hers);
    CHECK(t.way->id() == 9 && t.keeper->card() == Card::kept && hers.files == before);
    change(t, own);
    CHECK(t.way->id() == 5 && t.keeper->card() == Card::kept && own.files == mine);
    // Deleted while hers is in: hers is not touched, the own one is, later.
    t.way->go_on(5, t.now);
    t.jobs(own);
    change(t, hers);
    t.keeper->forget();
    t.jobs(hers);
    CHECK(hers.files == before);
    change(t, own);
    CHECK(!own.files.count(now_file) && t.way->state() == State::none);
    // Begun with her card in: that is where it belongs then. Hers gets a name.
    change(t, hers);
    t.way->start(6, t.now);
    t.walk(&hers, 100);
    t.jobs(hers);
    CHECK(t.keeper->card() != Card::other && hers.files.size() == before.size() + 1);
}

// The power fails at any byte of any write: afterwards there is the way up to
// a moment before, and it goes on from there.
void cut_off() {
    sim::MapCard clean;
    Trip whole_trip(corners);
    whole_trip.keeper->card_in();
    whole_trip.way->start(8, whole_trip.now);
    whole_trip.walk(&clean, 700);
    const auto all = clean.writes;
    REQUIRE(all > 12);
    unsigned found = 0;
    for (std::size_t at = 1; at <= all; ++at)
        for (const std::size_t bytes : {0u, 1u, 30u, 100u, 700u}) {
            sim::MapCard card;
            card.write_after = at;
            card.torn_at = bytes;
            Trip t(corners);
            t.keeper->card_in();
            t.way->start(8, t.now);
            std::size_t sure = 0;
            for (int i = 0; i < 700 && card.writes < at; ++i) {
                sure = count(text(card, now_file), "<trkpt");
                t.walk(&card, 1);
            }
            card.write_after = static_cast<std::size_t>(-1);
            Device after;
            after.keeper->card_in();
            after.jobs(card);
            found += after.way->state() == State::recording;
            if (sure) CHECK(after.way->state() == State::recording && after.way->size() >= sure);
            for (std::size_t i = 0; i + 1 < after.way->size(); ++i)
                CHECK(metres((*after.way)[i].at, (*t.way)[i].at) < 1);
            if (after.way->size()) CHECK(whole(text(card, now_file)));
            CHECK(!card.files.count(next_file));
        }
    CHECK(found > all * 4);
}

// Damaged in its middle, whole at its end: it is made anew, not changed in a place
// that is no longer what it was. Fuzzing found the file's first line overwritten.
void damaged() {
    for (const char* what : {"<cmt>", "</cmt>", "recording", "<trk>", "\"43.0"}) {
        sim::MapCard card;
        Trip t(corners);
        t.keeper->card_in();
        t.way->start(1, t.now);
        t.walk(&card, 300);
        t.jobs(card);
        auto& file = card.files[now_file];
        const std::string mark = what;
        const auto at = std::search(file.begin(), file.end(), mark.begin(), mark.end());
        REQUIRE(at != file.end());
        *at = '#';
        Device d;
        d.keeper->card_in();
        d.jobs(card);
        REQUIRE(d.way->size() > 3);
        d.way->stop();
        d.jobs(card);
        const auto now = text(card, now_file);
        CHECK(whole(now) && now.rfind("<?xml version", 0) == 0);
        CHECK(count(now, "<cmt>stopped  </cmt>") == 1 && card.files.size() == 1);
        Device again;
        again.keeper->card_in();
        again.jobs(card);
        CHECK(alike(*again.way, *d.way) && again.way->state() == State::stopped);
    }
}
void a_card_that_fails() {
    sim::MapCard card;
    Trip t(corners);
    t.keeper->card_in();
    t.way->start(1, t.now);
    t.walk(&card, 60);
    card.read_only = true;
    t.walk(&card, 120);
    CHECK(t.keeper->card() == Card::failed && t.way->state() == State::recording);
    const auto tries = card.writes;
    t.walk(&card, 50);
    CHECK(card.writes - tries <= 2);  // not again and again
    card.read_only = false;
    t.walk(&card, 90);
    t.jobs(card);
    CHECK(t.keeper->card() != Card::failed && whole(text(card, now_file)));
    CHECK(count(text(card, now_file), "<trkpt") + 9 > t.way->size());
    // Reading that fails leaves nothing half read.
    card.broken = true;
    Device after;
    after.keeper->card_in();
    after.jobs(card);
    CHECK(after.way->state() == State::none && !after.way->size());
}

// Files of others: hiking pages and phones write them in many ways.
void files_of_others() {
    sim::MapCard card;
    const auto put = [&](const char* name, const std::string& s) {
        card.files["MESHABLE/ROUTES/" + std::string(name)].assign(s.begin(), s.end());
    };
    put("Lake.gpx",
        "<?xml version='1.0'?>\r\n<gpx creator=\"x\">\r\n<metadata><name>Site</name>"
        "<time>2020-01-01T00:00:00Z</time></metadata>\r\n<wpt lat=\"1\" lon=\"2\"><name>No</name>"
        "</wpt>\r\n<trk><name>Lake &amp; hill</name>\r\n<trkseg>\r\n"
        "<trkpt lon='-89.5' lat='43.25'>\r\n <ele>300</ele>\r\n "
        "<time>2026-07-01T10:00:05.123Z</time>"
        "\r\n</trkpt>\r\n<trkpt lat=\"43.251234567890\" "
        "lon=\"-89.50001\"/>\r\n</trkseg>\r\n<trkseg>"
        "<trkpt\n lat = \"43.26\"\n lon=\"-89.51\"><extensions><a:b>1</a:b></extensions></trkpt>"
        "</trkseg></trk></gpx>");
    put("Route.GPX",
        "<gpx><rte><name>R</name><rtept lat=\"50\" lon=\"8.5\"><name>A</name></rtept>"
        "<rtept lat=\"-0.5\" lon=\"8.6\"></rtept></rte></gpx>");
    put("Empty.gpx", "");
    put("Broken.gpx",
        "<gpx><trkpt lat=\"95\" lon=\"1\"/><trkpt lat=\"x\" lon=\"1\"/><trkpt lat=\"4\"");
    put("One.gpx", "<trkpt lat=\"4\" lon=\"5\"/>");
    put("photo.jpg", "x");
    put(".hidden.gpx", "x");
    Device d;
    d.keeper->card_in();
    d.keeper->look();
    d.jobs(card);
    REQUIRE(d.keeper->kept() == 5);
    CHECK(std::string(d.keeper->kept(0)) == "Route" && std::string(d.keeper->kept(4)) == "Broken");
    d.keeper->open("Lake");
    d.jobs(card);
    REQUIRE(d.way->size() == 3);
    CHECK(((*d.way)[0].at == Point{432500000, -895000000}) && (*d.way)[0].when == 1782900005);
    CHECK(((*d.way)[1].at == Point{432512345, -895000100}) && !(*d.way)[1].when);
    CHECK((*d.way)[2].gap && !(*d.way)[1].gap && std::string(d.way->name()) == "Lake");
    CHECK(whole(text(card, now_file)));
    for (const char* bad : {"Empty", "Broken", "One", "Missing"}) {
        d.keeper->open(bad);
        d.jobs(card);
        CHECK(d.keeper->take_unread() && d.way->state() == State::none);
    }
    // A file name in capitals is found under its own ending only on a real card,
    // where capitals do not count.
    card.files["MESHABLE/ROUTES/Route.gpx"] = card.files["MESHABLE/ROUTES/Route.GPX"];
    d.keeper->open("Route");
    d.jobs(card);
    CHECK(d.way->size() == 2 && ((*d.way)[1].at == Point{-5000000, 86000000}));

    // Damaged in every way: something or nothing, never a place that is none.
    std::mt19937 dice(5);
    const auto good = card.files["MESHABLE/ROUTES/Lake.gpx"];
    for (int i = 0; i < 3000; ++i) {
        auto bad = good;
        for (unsigned k = 0; k <= dice() % 4; ++k)
            bad[dice() % bad.size()] = static_cast<std::uint8_t>(dice());
        if (i % 3 == 0) bad.resize(dice() % bad.size());
        gpx::Reader r;
        r.feed(reinterpret_cast<const char*>(bad.data()), bad.size(),
               [](Point p, std::uint32_t, bool) { CHECK(p.valid()); });
        CHECK(r.end() <= bad.size() + 1);
    }
}

void names() {
    Way& w = *std::make_unique<Way>().release();
    w.call("a/b:c*d?\"<e>|\\&\x01 f. ");
    CHECK(std::string(w.name()) == "abcde f");
    w.call(std::string(80, 'x').c_str());
    CHECK(std::strlen(w.name()) == Way::name_max);
    delete &w;
}

}  // namespace

int main() {
    kept_while_walking();
    a_new_one();
    cards_come_and_go();
    somebody_elses_card();
    cut_off();
    damaged();
    a_card_that_fails();
    files_of_others();
    names();
    return meshable_test::summary("test_way_file");
}
