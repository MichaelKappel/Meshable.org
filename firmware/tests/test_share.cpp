// Passing maps on (v0.1.258): from one device to another, to and from a
// browser, and from card to card in one device. Real maps of the website and of
// the reference library, streams of every length that break at any byte, cards
// that are full, broken or pulled out, and visitors who are up to no good.
#include "check.hpp"
#include "lanes_sim.hpp"
#include "map_card.hpp"
#include "meshable/map/copy.hpp"
#include "meshable/map/share.hpp"
#include "meshable/map/viewer.hpp"
#include "town_map.hpp"

using namespace meshable::map;
using sim::MapCard;
using Bytes = std::vector<std::uint8_t>;
using Phase = Share::Phase;

namespace {
const Bytes& town() {
    static const Bytes b = town_map::bytes(town_map::dark);
    return b;
}
// A larger one: the same map with more behind it, as nothing reads that.
Bytes large(std::size_t bytes) {
    Bytes b = town();
    std::mt19937 dice(7);
    while (b.size() < bytes)
        b.push_back(static_cast<std::uint8_t>(dice()));
    return b;
}

// A device: its card, the list of its maps, what gives and gets them. As the
// card service calls them.
struct Device {
    MapCard card;
    Viewer viewer;
    Share share;
    std::uint64_t now{};
    Device() {
        viewer.card_in();
        share.card_in();
    }
    Shelf shelf() {
        Shelf s;
        viewer.changed();
        while (viewer.take()) {
            viewer.work(card);
            viewer.done();
        }
        viewer.shelf(s);
        return s;
    }
    void step(std::uint64_t ms = 100) {
        now += ms;
        if (!share.take(now)) return;
        share.work(card);
        share.done();
        CHECK(card.closed());
    }
};
void run(Device& a, Device& b, unsigned rounds) {
    while (rounds--) {
        a.step();
        b.step();
        const auto p = b.share.report().phase;
        if (p == Phase::done || p == Phase::failed) return;
    }
}
constexpr const char* town_path = "MESHABLE/MAPS/Old town.pmtiles";
}  // namespace

static void names() {
    CHECK(!std::strcmp(harmless("Town.pmtiles").data(), "Town"));
    CHECK(!std::strcmp(harmless("Old%20town.PMTiles", true).data(), "Old town"));
    CHECK(!std::strcmp(harmless("Old%20town").data(), "Old_20town"));
    CHECK(!std::strcmp(harmless("../../IDENT0.DAT").data(), "_.._IDENT0.DAT"));
    CHECK(!std::strcmp(harmless("..%2f..%2fMESHABLE%2fIDENT0.DAT", true).data(),
                       "_.._MESHABLE_IDENT0.DAT"));
    CHECK(!std::strcmp(harmless("").data(), "Map") && !std::strcmp(harmless("...").data(), "Map"));
    CHECK(!std::strcmp(harmless(".pmtiles").data(), "pmtiles"));
    CHECK(!std::strcmp(harmless("a\"b\\c\nd\x80").data(), "a_b_c_d_"));
    CHECK(!std::strcmp(harmless("%zz%", true).data(), "_zz_"));
    CHECK(std::strlen(harmless(std::string(300, 'x').c_str()).data()) == title_max);
    CHECK(!std::strcmp(title_of("MESHABLE/MAPS/A b.pmtiles").data(), "A b"));
    char path[path_max];
    place_for(harmless("A b"), 1, path);
    CHECK(!std::strcmp(path, "MESHABLE/MAPS/A b.pmtiles"));
    place_for(harmless(std::string(300, 'x').c_str()), 99, path);
    CHECK(ends_so(path, " 99.pmtiles") && std::strlen(path) < path_max - 1);
    // Nothing that comes out of it leaves the folder, whatever goes in.
    std::mt19937 dice(3);
    for (int i = 0; i < 20000; ++i) {
        std::string in;
        for (auto n = dice() % 90; n; --n)
            in += dice() % 3 ? "./%2f\\ ab"[dice() % 9] : static_cast<char>(dice() % 255 + 1);
        const auto t = harmless(in.c_str(), dice() % 2);
        const auto n = std::strlen(t.data());
        CHECK(n && n <= title_max && t[0] != '.' && t[0] != ' ' && t[n - 1] != '.');
        CHECK(!std::strpbrk(t.data(), "/\\:*?\"<>|%\n") && !ends_so(t.data(), maps_end));
        CHECK(!std::strcmp(harmless(t.data()).data(), t.data()));
    }
}

static void from_device_to_device() {
    for (const std::size_t largest : {1u << 20, 1460u, 13u, 1u}) {
        sim::LaneAir air;
        air.largest = largest;
        sim::Giver out(air);
        sim::Getter in(air);
        Device a, b;
        a.card.files[town_path] = town();
        a.card.files["MESHABLE/IDENT0.DAT"] = {1, 2, 3};
        a.card.files["Harbour.pmtiles"] = large(town().size() + 5000);
        a.share.give(out, a.shelf(), false);
        CHECK(a.share.active() && !b.share.active());
        b.share.ask(in);
        run(a, b, 5000);
        REQUIRE(b.share.report().phase == Phase::done && b.share.offers_size() == 2);
        const auto offer = b.share.offers()[0];
        CHECK(!std::strcmp(offer.name.data(), "Old town") && offer.bytes == town().size());
        CHECK(!std::strcmp(b.share.offers()[1].name.data(), "Harbour"));
        b.share.fetch(in, offer);
        CHECK(b.share.report().of == town().size() && !b.share.take_change());
        run(a, b, 200000);
        REQUIRE(b.share.report().phase == Phase::done);
        CHECK(b.card.files[town_path] == town() && b.card.files.size() == 1);
        CHECK(b.share.take_change() && !b.share.take_change());
        a.step();
        CHECK(a.share.report().given == 1 && a.share.report().phase == Phase::waiting);
        CHECK(b.shelf().size == 1);
        // Again: beside it, never over it.
        b.share.fetch(in, offer);
        run(a, b, 200000);
        CHECK(b.card.files["MESHABLE/MAPS/Old town 2.pmtiles"] == town());
        a.share.stop();
        b.share.stop();
        CHECK(!a.share.active() && !b.share.active());
        a.step();
        CHECK(a.card.files.size() == 3 && a.card.files[town_path] == town());
    }
}

static void broken_streams() {
    const auto map = large(150000);
    std::mt19937 dice(5);
    unsigned most = 0;
    for (int i = 0; i < 60; ++i) {
        sim::LaneAir air;
        air.dice.seed(static_cast<unsigned>(i));
        air.largest = i % 2 ? 1460 : 5000;
        sim::Giver out(air);
        sim::Getter in(air);
        Device a, b;
        a.card.files[town_path] = map;
        a.share.give(out, a.shelf(), false);
        b.share.fetch(in, {0, static_cast<std::uint32_t>(map.size()), harmless("Old town")});
        // Up to four breaks, anywhere: it goes on where it was.
        unsigned cuts = 1 + dice() % 4;
        for (int n = 0; n < 5000 && b.share.report().phase != Phase::done; ++n) {
            if (cuts && air.cut_after < 0) {
                air.cut_after = static_cast<long>(dice() % 60000);
                --cuts;
            }
            run(a, b, 1);
        }
        REQUIRE(b.share.report().phase == Phase::done);
        CHECK(b.card.files[town_path] == map && !b.card.has_part());
        most = std::max(most, in.dials);
    }
    CHECK(most >= 4);
    // The other device is gone for good, before and in the middle.
    for (const bool middle : {false, true}) {
        sim::LaneAir air;
        sim::Giver out(air);
        sim::Getter in(air);
        Device a, b;
        a.card.files[town_path] = map;
        a.share.give(out, a.shelf(), false);
        if (!middle) air.reachable = false;
        b.share.fetch(in, {0, static_cast<std::uint32_t>(map.size()), harmless("Old town")});
        run(a, b, 5);
        CHECK(b.card.has_part());
        CHECK((b.share.report().at > 0) == middle);
        air.reachable = false;
        air.cut();
        run(a, b, 5000);
        CHECK(b.share.report().phase == Phase::failed && b.share.report().trouble == Trouble::lost);
        b.step();
        CHECK(b.card.files.empty());
    }
}

// From the website (v0.1.269): what is on the card already is never asked for again,
// whatever ended it: a line that stays away, the owner, a card pulled out, no power.
static void nothing_comes_twice() {
    constexpr std::size_t piece = 12 * 1024;
    const auto map = large(3000000);
    constexpr const char *note = "MESHABLE/MAPS/COMING.TXT",
                         *rest = "MESHABLE/MAPS/REST 3000000 Old town.PRT";
    struct Far {
        sim::LaneAir air;
        sim::Giver out{air};
        sim::Getter in{air};
        Device site;
        Share::Offer offer;
        explicit Far(const Bytes& b)
            : offer{0, static_cast<std::uint32_t>(b.size()), harmless("Old town")} {
            site.card.files[town_path] = b;
            site.share.give(out, site.shelf(), false);
        }
        void fetch(Device& d) {
            air.reachable = true;
            d.share.fetch(Share::Source{&in, "map", "", true}, offer);
        }
        // Until so many bytes are there, or it has ended.
        void go(Device& d, std::uint32_t bytes = 0xffffffff) {
            for (unsigned i = 0; i < 60000 && d.share.report().at < bytes; ++i) {
                run(site, d, 1);
                if (d.share.report().phase == Phase::failed ||
                    d.share.report().phase == Phase::done)
                    return;
            }
        }
    };
    const auto whole = [&](Device& d) {
        d.step();
        d.step();
        CHECK(d.card.files.size() == 1 && d.card.files[town_path] == map && !d.card.has_part());
    };
    for (const int how : {0, 1, 2, 3}) {
        Far f(map);
        Device d;
        f.fetch(d);
        f.go(d, 1700000);
        CHECK(d.card.has_part() && d.card.files.count(note));
        std::size_t kept = 0;
        Device after;
        Device* then = &d;
        if (how == 0) {  // the line stays away: it waits for minutes, then says so
            const auto began = d.now;
            f.air.reachable = false;
            f.air.cut();
            f.go(d);
            CHECK(d.share.report().phase == Phase::failed &&
                  d.share.report().trouble == Trouble::lost);
            CHECK(d.now - began > 9 * 60000 && d.now - began < 12 * 60000);
        } else if (how == 1) {  // stopped by hand
            d.share.stop();
            d.step();
        } else if (how == 2) {  // pulled out, and put in again
            d.share.card_out();
            d.share.card_in();
            d.step();
        } else {  // no power: another start finds what was made sure of
            after.card.files = d.card.files;
            auto& part = after.card.files[meshable::map::part_file];
            part.resize(part.size() / (64 * piece) * (64 * piece));
            then = &after;
            after.step();
        }
        REQUIRE(then->card.files.size() == 1 && then->card.files.count(rest));
        kept = then->card.files[rest].size();
        CHECK(kept % piece == 0 && kept > (how == 3 ? 700000u : 1600000u));
        Far again(map);
        again.fetch(*then);
        again.go(*then, 1);
        CHECK(then->share.report().at >= kept);
        again.go(*then);
        REQUIRE(then->share.report().phase == Phase::done);
        whole(*then);
    }
    // The map there has changed, or it is another one: what is left of it goes.
    Far f(map);
    Device d;
    d.card.files["MESHABLE/MAPS/REST 2999999 Old town.PRT"] = Bytes(piece);
    d.card.files["MESHABLE/MAPS/REST 88 Elsewhere.PRT"] = Bytes(piece);
    d.card.files[rest] = Bytes(piece + 1);  // not as we write it
    f.fetch(d);
    f.go(d);
    REQUIRE(d.share.report().phase == Phase::done);
    whole(d);
    // No room for what is missing: what is there stays.
    Device full;
    full.card.files[rest] = Bytes(map.begin(), map.begin() + 50 * piece);
    full.card.free = 100000;
    Far g(map);
    g.fetch(full);
    g.go(full);
    CHECK(full.share.report().trouble == Trouble::no_room);
    full.step();
    CHECK(full.card.files.size() == 1 && full.card.files[rest].size() == 50 * piece);
    full.card.free = std::uint64_t{1} << 30;
    g.fetch(full);
    g.go(full);
    whole(full);
    // A server that never says a word is waited for a minute and a half.
    Far h(map);
    Device e;
    h.fetch(e);
    h.air.reachable = false;
    h.go(e);
    CHECK(e.share.report().trouble == Trouble::lost && e.now > 80000 && e.now < 130000);
    e.step();
    CHECK(e.card.files.empty());
}

static void cards_in_trouble() {
    const auto map = large(100000);
    const auto attempt = [&](Device& b, std::uint32_t bytes = 0) {
        sim::LaneAir air;
        sim::Giver out(air);
        sim::Getter in(air);
        Device a;
        a.card.files[town_path] = map;
        a.share.give(out, a.shelf(), false);
        b.share.fetch(
            in, {0, bytes ? bytes : static_cast<std::uint32_t>(map.size()), harmless("Old town")});
        run(a, b, 3000);
        const auto r = b.share.report();
        b.share.stop();
        b.step();
        CHECK(!b.card.has_part() && !b.card.writing());
        return r.phase == Phase::done ? Trouble::none : r.trouble;
    };
    {
        Device b;
        b.card.free = 200000;  // some has to stay for messages
        CHECK(attempt(b) == Trouble::no_room && b.card.files.empty());
        b.card.knows_room = false;
        b.card.free = 50000;
        CHECK(attempt(b) == Trouble::card_error && b.card.files.empty());
        b.card.free = 200000;
        CHECK(attempt(b) == Trouble::none && b.card.files.size() == 1);
    }
    {
        Device b;
        b.card.read_only = true;
        CHECK(attempt(b) == Trouble::card_error);
        // It says another length than was offered: nothing is taken for the map.
        b.card.read_only = false;
        CHECK(attempt(b, 99999) == Trouble::refused && b.card.files.empty());
        for (std::size_t n = 0; n < 9; ++n) {
            b.card.writes = 0;
            b.card.write_after = n;
            CHECK(attempt(b) == Trouble::card_error && b.card.files.empty());
        }
        b.card.write_after = 9;
        b.card.writes = 0;
        CHECK(attempt(b) == Trouble::none);
    }
    {  // not a map, or not one this device can show: it does not stay
        sim::LaneAir air;
        sim::Giver out(air);
        sim::Getter in(air);
        Device a, b;
        Shelf s;
        s.size = 1;
        std::snprintf(s.at[0].path, sizeof s.at[0].path, "%s", town_path);
        for (const bool other : {false, true}) {
            a.card.files[town_path] = town();
            a.card.files[town_path][other ? 99 : 0] = 3;  // JPEG pictures, or no map
            s.at[0].bytes = static_cast<std::uint32_t>(town().size());
            a.share.give(out, s, false);
            b.share.fetch(in, {0, s.at[0].bytes, harmless("Old town")});
            run(a, b, 5000);
            CHECK(b.share.report().trouble == Trouble::unsuited && b.card.files.empty());
        }
    }
    {  // the card is pulled, on either side
        sim::LaneAir air;
        sim::Giver out(air);
        sim::Getter in(air);
        Device a, b;
        a.card.files[town_path] = map;
        a.share.give(out, a.shelf(), false);
        b.share.fetch(in, {0, static_cast<std::uint32_t>(map.size()), harmless("Old town")});
        run(a, b, 4);
        CHECK(b.share.report().phase == Phase::going);
        b.share.card_out();
        CHECK(b.share.report().trouble == Trouble::no_card && !b.share.active());
        b.step();
        a.share.card_out();
        CHECK(a.share.report().phase == Phase::failed);
        // What was left of it goes when the card is back.
        CHECK(b.card.has_part());
        b.share.card_in();
        b.step();
        CHECK(!b.card.has_part());
    }
}

// ---- a browser -------------------------------------------------------------------
namespace {
struct Browser {
    sim::LaneAir* air;
    int wire;
    std::string got;
    bool over{};
    explicit Browser(sim::LaneAir& a) : air(&a), wire(a.connect()) {}
    sim::LaneAir::Wire& w() { return air->wires[static_cast<std::size_t>(wire)]; }
    std::string out;
    void say(const std::string& text) { out += text; }
    void step() {
        if (wire < 0 || over) return;
        if (!out.empty()) {
            const int n = air->write(w(), 1, out.data(), out.size());
            if (n > 0) out.erase(0, static_cast<std::size_t>(n));
        }
        char b[4096];
        for (int n; (n = air->read(w(), 1, b, sizeof b)) != 0;) {
            if (n < 0) {
                over = true;
                air->close(w(), 1);
                return;
            }
            got.append(b, static_cast<std::size_t>(n));
        }
    }
    std::string body() const {
        const auto at = got.find("\r\n\r\n");
        return at == got.npos ? "" : got.substr(at + 4);
    }
    int status() const { return got.size() > 12 ? std::atoi(got.c_str() + 9) : 0; }
};
struct Site {
    sim::LaneAir air;
    sim::Giver lanes{air};
    Device device;
    explicit Site(bool uploads) {
        device.card.files[town_path] = town();
        device.card.files["MESHABLE/IDENT0.DAT"] = {'k', 'e', 'y'};
        device.share.give(lanes, device.shelf(), uploads);
    }
    Browser get(const std::string& request, unsigned rounds = 3000) {
        Browser b(air);
        b.say(request);
        while (rounds-- && !b.over) {
            b.step();
            device.step(20);
            if (device.share.take_change()) device.share.maps(device.shelf());
        }
        return b;
    }
};
std::string head(const std::string& method, const std::string& path, const std::string& more = "") {
    return method + " " + path + " HTTP/1.1\r\nHost: 192.168.4.1\r\n" + more + "\r\n";
}
}  // namespace

static void a_browser() {
    Site site(true);
    const std::string all(town().begin(), town().end());
    auto b = site.get(head("GET", "/"));
    CHECK(b.over && b.status() == 200 && b.body() == share_page);
    CHECK(b.got.find("Content-Length: " + std::to_string(sizeof share_page - 1)) != b.got.npos);
    b = site.get(head("GET", "/maps.json"));
    CHECK(b.body() == "{\"add\":true,\"maps\":[{\"name\":\"Old town\",\"bytes\":" +
                          std::to_string(all.size()) + ",\"zoom\":[" + std::to_string(town()[100]) +
                          "," + std::to_string(town()[101]) + "]}]}");
    b = site.get(head("GET", "/list"));
    CHECK(b.body() == "MESHABLE-MAPS 1\n0 " + std::to_string(all.size()) + " Old town\n");
    b = site.get(head("GET", "/map/0/Old%20town.pmtiles"));
    CHECK(b.status() == 200 && b.body() == all);
    CHECK(b.got.find("filename=\"Old town.pmtiles\"") != b.got.npos);
    CHECK(site.get(head("GET", "/map/0")).body() == all);
    // Parts of it, as a browser that goes on asks for them.
    b = site.get(head("GET", "/map/0", "Range: bytes=100-\r\n"));
    CHECK(b.status() == 206 && b.body() == all.substr(100));
    b = site.get(head("GET", "/map/0", "range:bytes=5-9\r\n"));
    CHECK(b.status() == 206 && b.body() == all.substr(5, 5) &&
          b.got.find("Content-Range: bytes 5-9/" + std::to_string(all.size())) != b.got.npos);
    CHECK(site.get(head("GET", "/map/0", "Range: bytes=0-99999999\r\n")).body() == all);
    CHECK(site.get(head("GET", "/map/0", "Range: bytes=99999999-\r\n")).status() == 416);
    CHECK(site.get(head("GET", "/map/0", "Range: bytes=-5\r\n")).status() == 200);
    b = site.get(head("HEAD", "/map/0"));
    CHECK(b.status() == 200 && b.body().empty() &&
          b.got.find("Content-Length: " + std::to_string(all.size())) != b.got.npos);
    CHECK(site.get(head("HEAD", "/")).body().empty());

    // Nothing else is given out, however it is asked for.
    for (const char* path :
         {"/map/1", "/map/0/Harbour.pmtiles", "/map/0x", "/map/-1", "/map/", "/map/99999999999",
          "/MESHABLE/IDENT0.DAT", "/map/../MESHABLE/IDENT0.DAT", "/map/0/../../MESHABLE/IDENT0.DAT",
          "/map/0/%2e%2e%2fIDENT0.DAT", "/listing", "/maps.json?x", "//", "/index.html"}) {
        b = site.get(head("GET", path));
        CHECK(b.status() == 404 && b.got.find("key") == b.got.npos);
    }
    CHECK(site.get(head("DELETE", "/map/0")).status() == 405);
    CHECK(site.get(head("POST", "/new/x")).status() == 405);
    CHECK(site.get("GET / HTTP/1.1\r\n" + std::string(2000, 'x')).status() == 400);
    CHECK(site.get(std::string("GET \0/ HTTP/1.1\r\n\r\n", 20) + std::string(1100, 'x')).status() ==
          400);
    // One that says nothing makes room for the next.
    CHECK(site.get("", 2000).over && site.get("GET", 2000).over);
    CHECK(site.device.card.files[town_path] == town());

    // Four at the same time, each its own part.
    std::vector<Browser> many;
    for (std::size_t i = 0; i < 4; ++i) {
        many.emplace_back(site.air);
        many[i].say(head("GET", "/map/0", "Range: bytes=" + std::to_string(i * 1000) + "-\r\n"));
    }
    CHECK(Browser(site.air).wire < 0);
    for (int n = 0; n < 3000; ++n) {
        for (auto& m : many)
            m.step();
        site.device.step(20);
    }
    for (std::size_t i = 0; i < 4; ++i)
        CHECK(many[i].over && many[i].body() == all.substr(i * 1000));
}

static void put_on_the_card() {
    const auto map = large(80000);
    const std::string body(map.begin(), map.end());
    const auto put = [&](const std::string& name, const std::string& what) {
        return head("PUT", "/new/" + name,
                    "Content-Length: " + std::to_string(what.size()) + "\r\n") +
               what;
    };
    {
        Site site(true);
        auto b = site.get(put("My%20harbour.pmtiles", body));
        CHECK(b.status() == 201 &&
              site.device.card.files["MESHABLE/MAPS/My harbour.pmtiles"] == map);
        CHECK(site.device.share.report().came == 1);
        b = site.get(head("GET", "/maps.json"));
        CHECK(b.body().find("My harbour") != b.body().npos);
        // A name that tries to go elsewhere stays in the folder.
        b = site.get(put("..%2F..%2FMESHABLE%2FIDENT0.DAT", body));
        CHECK(b.status() == 201 && site.device.card.files["MESHABLE/IDENT0.DAT"].size() == 3);
        CHECK(site.device.card.files.count("MESHABLE/MAPS/_.._MESHABLE_IDENT0.DAT.pmtiles") == 1);
        // The same name again: beside the first.
        CHECK(site.get(put("My%20harbour.pmtiles", body)).status() == 201);
        CHECK(site.device.card.files.count("MESHABLE/MAPS/My harbour 2.pmtiles") == 1);
        const auto before = site.device.card.files.size();
        std::string broken = body;
        broken[3] = 'x';
        CHECK(site.get(put("x", broken)).status() == 415);
        CHECK(site.get(put("x", "short")).status() == 411);
        CHECK(site.get(head("PUT", "/new/x") + body).status() == 411);
        CHECK(site.get(put("x", body).substr(0, 40000), 1500).status() ==
              0);  // stops in the middle
        site.device.step();
        CHECK(site.device.card.files.size() == before && !site.device.card.has_part());
        // While others get maps: each has its own place in what it moves. Both
        // counted in the same place until the thread test of idf_wifi.hpp saw it.
        std::vector<Browser> many;
        many.emplace_back(site.air);
        many[0].say(put("Meanwhile", body));
        for (int i = 0; i < 3; ++i) {
            many.emplace_back(site.air);
            many.back().say(head("GET", "/map/0"));
        }
        for (int n = 0; n < 4000; ++n) {
            for (auto& m : many)
                m.step();
            site.device.step(20);
        }
        CHECK(many[0].status() == 201 &&
              site.device.card.files["MESHABLE/MAPS/Meanwhile.pmtiles"] == map);
        for (int i = 1; i < 4; ++i)
            CHECK(many[static_cast<std::size_t>(i)].body().size() ==
                  site.device.shelf().at[0].bytes);
        site.device.card.files.erase("MESHABLE/MAPS/Meanwhile.pmtiles");
        CHECK(site.device.shelf().size + 1 == before);
        // The one after it works.
        site.device.card.free = 100;
        CHECK(site.get(put("y", body)).status() == 507);
        site.device.card.free = 1u << 30;
        site.device.card.writes = 0;
        site.device.card.write_after = 2;
        CHECK(site.get(put("y", body)).status() == 500);
        site.device.card.write_after = 1u << 30;
        CHECK(site.get(put("y", body)).status() == 201);
        // Two at once: the second waits its turn.
        Browser one(site.air), two(site.air);
        one.say(put("one", body));
        for (int i = 0; i < 3; ++i)
            one.step(), site.device.step(20);
        two.say(put("two", body));
        for (int i = 0; i < 2000 && !(one.over && two.over); ++i)
            one.step(), two.step(), site.device.step(20);
        CHECK(one.status() == 201 && two.status() == 503);
        // Eight are as many as the device looks at.
        while (site.device.shelf().size < Shelf::capacity)
            site.device.card
                .files["maps/" + std::to_string(site.device.shelf().size) + ".pmtiles"] = town();
        site.device.share.maps(site.device.shelf());
        CHECK(site.get(put("z", body)).status() == 507);
    }
    {  // giving one map to somebody does not open the card to everyone
        Site site(false);
        CHECK(site.get(put("x", body)).status() == 403 && site.device.card.files.size() == 2);
        CHECK(site.get(head("GET", "/maps.json")).body().find("\"add\":false") == 1);
    }
}

// Whatever a visitor or the other device sends: no crash, nothing written that
// is no map, nothing given that is not on the list.
static void nonsense() {
    std::mt19937 dice(11);
    const std::string bits[] = {"GET ",
                                "PUT /new/",
                                "/map/0",
                                "HTTP/1.1",
                                "\r\n",
                                "\r\n\r\n",
                                "Content-Length: ",
                                "Range: bytes=",
                                "99999999999",
                                "0",
                                "-",
                                "%",
                                "HTTP/1.1 200 OK\r\n",
                                "HTTP/1.1 206 x\r\n",
                                "MESHABLE-MAPS 1\n",
                                "0 500 x\n",
                                "\0",
                                "Host:"};
    const auto noise = [&] {
        std::string s;
        for (auto n = dice() % 40; n; --n)
            s += dice() % 6 ? bits[dice() % std::size(bits)]
                            : std::string(dice() % 200, static_cast<char>(dice()));
        return s;
    };
    for (int i = 0; i < 1500; ++i) {
        Site site(i % 2);
        site.air.largest = 1 + dice() % 2000;
        std::string text = noise();
        if (i % 3 == 0) text = head("PUT", "/new/a", "Content-Length: 500\r\n") + text;
        auto b = site.get(text, 60);
        CHECK(b.got.find("key") == b.got.npos);
        CHECK(site.device.card.files["MESHABLE/IDENT0.DAT"].size() == 3 &&
              site.device.card.files[town_path] == town());
        CHECK(site.device.card.files.size() == (site.device.card.has_part() ? 3u : 2u));
    }
    for (int i = 0; i < 3000; ++i) {  // now the other device talks nonsense
        sim::LaneAir air;
        sim::Getter in(air);
        Device b;
        if (i % 2)
            b.share.ask(in);
        else
            b.share.fetch(in, {0, 500, harmless("x")});
        std::string left = noise();
        if (i % 5 == 0) left = "HTTP/1.1 200 OK\r\nContent-Length: 500\r\n\r\n" + left;
        for (int n = 0; n < 40; ++n) {
            b.step();
            for (auto& w : air.wires)
                if (w.used) {
                    char sink[500];
                    (void)air.read(w, 0, sink, sizeof sink);
                    const int k = air.write(w, 0, left.data(), left.size());
                    if (k > 0) left.erase(0, static_cast<std::size_t>(k));
                    if (left.empty()) air.close(w, 0);
                }
        }
        b.share.stop();
        b.step();
        CHECK(b.card.files.empty() && b.share.offers_size() <= Shelf::capacity);
        for (std::size_t k = 0; k < b.share.offers_size(); ++k)
            CHECK(std::strlen(b.share.offers()[k].name.data()));
    }
}

static void stopped_and_started_again() {
    // The owner changes the mind at any time, also while the task works.
    const auto map = large(60000);
    std::mt19937 dice(9);
    sim::LaneAir air;
    sim::Giver out(air);
    sim::Getter in(air);
    Device a, b;
    a.card.files[town_path] = map;
    const Share::Offer offer{0, static_cast<std::uint32_t>(map.size()), harmless("Old town")};
    for (int i = 0; i < 400; ++i) {
        a.share.give(out, a.shelf(), false);
        b.share.fetch(in, offer);
        for (auto n = dice() % 12; n; --n) {
            a.step();
            if (b.share.take(b.now += 100)) {
                if (dice() % 9 == 0) b.share.stop();
                b.share.work(b.card);
                if (dice() % 9 == 0) b.share.stop();
                b.share.done();
            }
        }
        b.share.stop();
        in.close(0);
        b.step();
        CHECK(b.share.report().phase == Phase::idle && !b.card.has_part());
        b.card.files.clear();
    }
    b.share.fetch(in, offer);
    run(a, b, 3000);
    CHECK(b.share.report().phase == Phase::done && b.card.files.size() == 1);
}

// One slot, two cards. The user changes them when the device says so.
static void from_card_to_card() {
    using Step = Copy::Step;
    const auto map = large(300000);
    MapCard own, other, third;
    own.files[town_path] = map;
    own.id = 1;
    other.id = 2;
    third.id = 3;
    const auto item = [&] {
        Viewer v;
        v.card_in();
        v.look();
        while (v.take())
            v.work(own), v.done();
        Shelf s;
        v.shelf(s);
        return s.at[0];
    }();
    MapCard* in = &own;
    const auto work = [&](Copy& c) {
        while (c.take()) {
            c.work(*in);
            c.done();
        }
    };
    const auto swap = [&](Copy& c, MapCard& to) {
        c.card_out();
        in = &to;
        return c.card_in(to.id);
    };
    {
        Copy c;
        CHECK(c.step() == Step::idle && !c.guests() && Copy::rounds(300000) == 1);
        CHECK(Copy::rounds(Copy::hold_max + 1) == 2);
        c.begin(item);
        CHECK(!c.guests());
        work(c);
        CHECK(c.step() == Step::to_other && c.guests() && c.rounds_left() == 1);
        CHECK(swap(c, own));  // out and in again
        CHECK(c.step() == Step::to_other);
        CHECK(!swap(c, other) && c.step() == Step::writing);
        work(c);
        CHECK(c.step() == Step::to_own && c.all_written() && c.guests());
        CHECK(other.files[town_path] == map && other.files.size() == 1 && !other.writing());
        CHECK(!swap(c, third) && c.wrong_card() && c.guests() && third.files.empty());
        CHECK(swap(c, own) && c.step() == Step::done && !c.guests() && !c.wrong_card());
        c.stop();
        CHECK(!c.take_leaving() && c.step() == Step::idle);
        // It has it now.
        c.begin(item);
        work(c);
        (void)swap(c, other);
        work(c);
        CHECK(c.step() == Step::failed && c.trouble() == Trouble::there_already && c.guests());
        CHECK(other.files.size() == 1);
        CHECK(swap(c, own) && !c.guests());  // the own card is waited for all the same
        in = &own;
    }
    {  // larger than the memory: in turns
        const auto whole = large(Copy::hold_max * 2 + 1000);
        own.files[town_path] = whole;
        other.files.clear();
        auto big = item;
        big.bytes = static_cast<std::uint32_t>(whole.size());
        Copy c;
        c.begin(big);
        for (unsigned round = 3; round; --round) {
            work(c);
            REQUIRE(c.step() == Step::to_other && c.rounds_left() == round);
            if (round < 3) CHECK(!swap(c, third) && c.wrong_card() && c.step() == Step::to_other);
            CHECK(!swap(c, other));
            work(c);
            REQUIRE(c.step() == Step::to_own && c.all_written() == (round == 1));
            CHECK(swap(c, own));
        }
        CHECK(c.step() == Step::done && other.files[town_path] == whole && !other.has_part());
        own.files[town_path] = map;
    }
    // Everything that can go wrong, at every step.
    for (int trouble = 0; trouble < 9; ++trouble) {
        Copy c;
        in = &own;
        other = {};
        other.id = 2;
        c.begin(item);
        if (trouble == 0) {  // pulled out while it is read: like any removal
            CHECK(c.take());
            c.work(own);
            c.done();
            c.card_out();
            CHECK(c.step() == Step::failed && c.trouble() == Trouble::no_card && !c.guests());
            continue;
        }
        if (trouble == 1) own.files[town_path].pop_back();  // not what it was
        if (trouble == 2) c.stop();
        work(c);
        if (trouble == 1) {
            CHECK(c.step() == Step::failed && c.trouble() == Trouble::card_error);
            own.files[town_path] = map;
            continue;
        }
        if (trouble == 2) {
            CHECK(c.step() == Step::idle && !c.take_leaving());
            continue;
        }
        if (trouble == 3) {  // given up with the own card still in
            c.stop();
            CHECK(c.take_leaving() && !c.guests() && !c.take_leaving());
            continue;
        }
        if (trouble == 4) other.free = 1000;
        if (trouble == 5) other.write_after = 2;
        if (trouble == 6) other.read_only = true;
        (void)swap(c, other);
        if (trouble == 7) {  // pulled out while it is written
            CHECK(c.take());
            c.work(other);
            c.done();
            c.card_out();
            CHECK(c.step() == Step::failed && c.trouble() == Trouble::no_card && c.guests());
            CHECK(!c.card_in(other.id) && c.guests() && !c.take());
            CHECK(c.card_in(own.id) && !c.guests());
            continue;
        }
        if (trouble == 8) {
            CHECK(c.take());
            c.stop();  // while the task works
            CHECK(c.take_leaving());
            c.work(other);
            c.done();
            CHECK(!c.take() && c.step() == Step::idle);
            continue;
        }
        work(c);
        CHECK(c.step() == Step::failed && !other.files.count(town_path));
        CHECK(c.trouble() == (trouble == 4 ? Trouble::no_room : Trouble::card_error));
    }
}

int main() {
    from_card_to_card();
    names();
    from_device_to_device();
    broken_streams();
    nothing_comes_twice();
    cards_in_trouble();
    a_browser();
    put_on_the_card();
    nonsense();
    stopped_and_started_again();
    return meshable_test::summary("test_share");
}
