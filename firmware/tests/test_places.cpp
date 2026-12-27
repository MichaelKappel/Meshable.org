// Places (v0.1.255): distance and direction, what a GPS receiver writes, when
// it has power, sharing a place with chosen people, and the pages about it.
#include "check.hpp"
#include "phone_sim.hpp"
#include "map_card.hpp"
#include "map_vectors.hpp"
#include "meshable/clock/keeper.hpp"
#include "meshable/contacts/touch.hpp"
#include <cstring>

using namespace meshable;
using namespace meshable::contacts;
using namespace sim;
namespace mt = meshable::mesh::meshtastic;
namespace {
constexpr places::Point chicago{418781000, -876298000}, milwaukee{430389000, -879065000},
    sydney{-338688000, 1512093000};
constexpr places::Point at(std::int32_t lat, std::int32_t lon) {
    return {lat, lon};
}
constexpr std::uint32_t evening = 1798311312;  // 2026-12-26 19:35:12 UTC

std::string far(double m, bool miles = false) {
    char t[24];
    places::distance_words(m, miles, t, sizeof t);
    return t;
}
std::string words(places::Point p) {
    char t[40];
    places::point_words(p, t, sizeof t);
    return t;
}

// ---- on the Earth -------------------------------------------------------------------
void geometry() {
    using namespace places;
    // Against the geographic library's sphere: 131.1 km, 14 911 km, one degree.
    CHECK(std::abs(distance(chicago, milwaukee) - 131084) < 200);
    CHECK(std::abs(distance(chicago, sydney) - 14870000) < 60000);
    CHECK(std::abs(distance(at(10000000, 0), at(20000000, 0)) - 111195) < 2);
    CHECK(distance(chicago, chicago) == 0);
    CHECK(std::abs(distance(at(0, 1799999000), at(0, -1799999000)) - 22.2) <
          0.1);  // over the date line
    // A metre is a metre: no rounding of coordinates on the way.
    CHECK(std::abs(distance(chicago, at(chicago.lat + 90, chicago.lon)) - 1.0) < 0.01);
    CHECK(bearing(at(0, 0), at(10000000, 0)) == 0 && bearing(at(0, 0), at(0, 10000000)) == 90 &&
          bearing(at(0, 0), at(-10000000, 0)) == 180 && bearing(at(0, 0), at(0, -10000000)) == 270);
    CHECK(bearing(chicago, milwaukee) == 350);
    const char* const names[] = {"north", "north-east", "east", "south-east",
                                 "south", "south-west", "west", "north-west"};
    for (unsigned d = 0; d < 360; ++d) {
        CHECK(std::strcmp(direction(d), names[(d + 22) / 45 % 8]) == 0 || d % 45 == 22 ||
              d % 45 == 23);
        CHECK(short_direction(d)[0] == direction(d)[0] - 32);
    }
    CHECK(!std::strcmp(direction(22), "north") && !std::strcmp(direction(23), "north-east"));
    CHECK(!std::strcmp(side(10, 350), "straight ahead") &&
          !std::strcmp(side(90, 0), "to your right"));
    CHECK(!std::strcmp(side(0, 180), "behind you") && !std::strcmp(side(270, 0), "to your left"));
    CHECK(!std::strcmp(side(44, 0), "straight ahead") &&
          !std::strcmp(side(45, 0), "to your right"));

    CHECK(chicago.valid() && !Point{}.valid() && !at(900000001, 1).valid() &&
          !at(1, -1800000001).valid() && at(900000000, -1800000000).valid());
    CHECK(from_e6(41878100, -87629800) == chicago && !from_e6(90000001, 5).valid() &&
          !from_e6(5, 180000001).valid() && !from_e6(0, 0).valid() && from_e6(0, 5).valid());
    // The poles and the date line are places; what an advert can hold beyond them is not.
    CHECK((from_e6(90000000, 180000000) == Point{900000000, 1800000000}) &&
          (from_e6(-90000000, -180000000) == Point{-900000000, -1800000000}));
    for (const std::int32_t far : {-180000001, 2147483647, -2147483647 - 1})
        CHECK(!from_e6(5, far).valid() && !from_e6(far, 5).valid());

    // Coarse as stock Meshtastic makes it (PositionPrecision.cpp): the first
    // bits, then the middle of the box.
    CHECK(coarse(0x12345678, 16) == 0x12348000 && coarse(0x12345678, 32) == 0x12345678 &&
          coarse(0x12345678, 0) == 0x12345678 && coarse(0x12345678, 1) == 0x40000000);
    CHECK(coarse(-1, 8) == static_cast<std::int32_t>(0xff800000u));
    CHECK(about_m(13) == 2915 && about_m(15) == 729 && about_m(16) == 364 && about_m(32) == 0);
    for (int i = 0; i < 400; ++i) {
        const Point p{chicago.lat + i * 7919, chicago.lon - i * 6101};
        for (const unsigned bits : {13u, 15u}) {
            const auto c = coarse(p, bits);
            CHECK(distance(p, c) <= about_m(bits) * 1.42 && coarse(c, bits) == c);
        }
    }

    CHECK(far(0) == "0 m" && far(4.4) == "4 m" && far(85.2) == "85 m" && far(847) == "850 m" &&
          far(994) == "990 m" && far(996) == "1.0 km" && far(1249) == "1.2 km" &&
          far(9949) == "9.9 km" && far(9951) == "10 km" && far(14870000) == "14870 km");
    CHECK(far(10, true) == "33 ft" && far(100, true) == "330 ft" && far(304, true) == "1000 ft" &&
          far(305, true) == "0.2 mi" && far(1609.344, true) == "1.0 mi" &&
          far(131084, true) == "81 mi");
    CHECK(far(-1) == "0 m" && far(std::nan("")) == "0 m");

    const places::Point tiny{-1, 1}, small{-50, 49}, corner{900000000, -1800000000};
    CHECK(words(chicago) == "41.87810, -87.62980" && words(tiny) == "0.00000, 0.00000" &&
          words(small) == "-0.00001, 0.00000");
    CHECK(words(corner) == "90.00000, -180.00000");
    Point p{};
    CHECK(read_point("My place: 41.87810, -87.62980 (about 729 m)", p) && p == chicago);
    CHECK(read_point("geo:41.8781,-87.6298", p) && p == chicago);
    CHECK(read_point("90.0000000, -180.000", p) && (p == Point{900000000, -1800000000}));
    CHECK(!read_point("90.0000001, 5.123", p) && !read_point("5.123, 180.0000001", p) &&
          !read_point("0041.123, 5.123", p) && !read_point("5.123, 1000.123", p));
    CHECK(read_point("41.87810001234, -87.62980009", p) && (p == Point{418781000, -876298000}));
    CHECK(read_point("see (-33.8688,151.2093)", p) && p == sydney);
    for (const char* t : {"", "41.87, -87.62", "Version 0.1.255, 12.345", "91.00000, 5.00000",
                          "41.87810 -87.62980", "0.00000, 0.00000", "a41.87810, -87.62980",
                          "41.87810,", "5.00000, 181.00000", "12345.67890, 1.00000", "- , -"})
        CHECK(!read_point(t, p));
    for (int i = 0; i < 300; ++i) {
        const Point q{chicago.lat - i * 2345600, chicago.lon + i * 4567800};
        CHECK(!q.valid() || (read_point(words(q).c_str(), p) && distance(p, q) < 1.2));
    }
}

// ---- the receiver's words --------------------------------------------------------------
std::string line(const std::string& body) {
    unsigned sum = 0;
    for (const char c : body)
        sum ^= static_cast<unsigned char>(c);
    char end[8];
    std::snprintf(end, sizeof end, "*%02X\r\n", sum);
    return "$" + body + end;
}
std::string rmc(const char* lat, const char* lon, const char* speed = "0.004",
                const char* course = "", const char* state = "A") {
    return line(std::string("GNRMC,193512.00,") + state + "," + lat + "," + lon + "," + speed +
                "," + course + ",261226,,,A,V");
}
std::string gga(int kind, int used, const char* hdop, const char* height = "180.5") {
    return line("GNGGA,193512.00,4152.68600,N,08737.78800,W," + std::to_string(kind) + "," +
                std::to_string(used) + "," + hdop + "," + height + ",M,-34.0,M,,");
}
constexpr const char *lat = "4152.68600,N", *lon = "08737.78800,W";

void receiver() {
    using clocks::Fix;
    const auto read = [](clocks::GpsLines& g, const std::string& t) {
        std::optional<Fix> last;
        for (const char c : t) {
            (void)g.feed(c);
            if (const auto f = g.take_fix()) last = f;
        }
        return last;
    };
    clocks::GpsLines g;
    CHECK(!read(g, rmc(lat, lon)));  // nothing yet says how good it is
    auto f = read(g, gga(1, 9, "1.02") + rmc(lat, lon, "2.500", "045.6"));
    REQUIRE(f);
    CHECK(f->at == chicago && f->about_m == 5 && f->satellites == 9 && f->height_m == 180);
    CHECK(f->speed_cm == 128 && f->course == 45);
    f = read(g, gga(2, 5, "4.00", "-12.7") + rmc("3352.12800,S", "15112.55800,E"));
    REQUIRE(f);
    CHECK(places::distance(f->at, sydney) < 1 && f->about_m == 20 && f->height_m == -12);
    // Each place needs a word on its quality of its own.
    CHECK(!read(g, rmc(lat, lon)));
    // Not good enough, or nothing at all.
    for (const auto& bad : {gga(0, 9, "1.0"), gga(6, 9, "1.0"), gga(1, 3, "1.0"),
                            gga(1, 9, "10.01"), gga(1, 9, "0.00"), gga(1, 9, ""), gga(1, 100, "1")})
        CHECK(!read(g, bad + rmc(lat, lon)));
    const auto good = gga(1, 9, "1.0");
    CHECK(!read(g, good + rmc(lat, lon, "0", "", "V")));
    CHECK(!read(g, rmc(lat, lon)));  // and the good word went with it
    for (const auto& [a, b] : {std::pair<const char*, const char*>{"0000.00000,N", "00000.00000,E"},
                               {"9100.00000,N", lon},
                               {"4160.00000,N", lon},
                               {"4152.68600,E", lon},
                               {lat, "18100.00000,W"},
                               {lat, "08737.78800,N"},
                               {",", ","},
                               {"-4152.68600,N", lon},
                               {"41x2.68600,N", lon},
                               {"4.1.2,N", lon}})
        CHECK(!read(g, good + rmc(a, b)));
    CHECK(read(g, good + rmc("9000.00000,N", "18000.00000,W")));
    // Satellites in view, added over the systems.
    (void)read(g, line("GPGSV,3,1,11,01,40,083,46") + line("GLGSV,1,1,04,65,10,010,20") +
                      line("GAGSV,1,1,02,01,40,083,"));
    CHECK(g.in_view() == 17);
    (void)read(g, line("GPGSV,1,1,00"));
    CHECK(g.in_view() == 6);
    // A course is a course only in range, a mad speed is capped.
    f = read(g, good + rmc(lat, lon, "99999", "361"));
    CHECK(f && f->speed_cm == 0xffff && f->course == 0);
}

// How long it has been looking, how old a place is, and the last moment of each.
void receiver_times() {
    using places::Finder;
    using State = Finder::State;
    Finder f;
    std::uint64_t now = 500000;
    CHECK(!f.wanted(now) && f.state(now) == State::off);
    f.need(now);
    f.sky(5);
    now += 60000;
    f.need(now);  // asked again and again while a page is open: one search
    CHECK(f.looking_for(now) == 60000 && f.in_view() == 5 && f.state(now) == State::looking);
    clocks::Fix fix{};
    fix.at = chicago;
    f.take(fix, now);
    CHECK(f.age(now + 7000) == 7000);
    CHECK(f.state(now + Finder::fresh_ms) == State::found &&
          f.state(now + Finder::fresh_ms + 1) == State::looking);
    CHECK(f.wanted(now + Finder::linger_ms - 1) && !f.wanted(now + Finder::linger_ms));
    CHECK(f.here(now + Finder::keep_ms) && !f.here(now + Finder::keep_ms + 1));
    f.service(now + Finder::keep_ms);
    CHECK(f.here(now + Finder::keep_ms));
    // Silent or absent: said for as long as it is wanted, and asked anew later.
    f.no_receiver(false);
    CHECK(f.state(now) == State::silent);
    f.no_receiver(true);
    CHECK(f.state(now) == State::absent);
    now += Finder::linger_ms;
    f.need(now);
    CHECK(f.state(now) == State::looking && f.looking_for(now) == 0 && f.in_view() == 0);
    f.stop();
    CHECK(!f.wanted(now) && !f.here(now));
}

// The two lists alone, at their edges.
void list_edges() {
    using contacts::PeoplePlaces;
    using contacts::Shares;
    const auto who = [](unsigned i) {
        contacts::DeviceId id{};
        id[0] = static_cast<std::uint8_t>(i + 1);
        return id;
    };
    PeoplePlaces people;
    constexpr std::uint64_t day = PeoplePlaces::keep_ms, start = 2 * day;
    people.put(who(0), chicago, 5, day + 1, start);
    CHECK(!people.find(who(0)));
    people.put(who(0), chicago, 5, day, start);
    CHECK(people.find(who(0)) && people.find(who(0))->when == start - day);
    people.service(start);
    CHECK(people.find(who(0)));
    people.service(start + 1);
    CHECK(!people.find(who(0)));
    // Two places of the same moment: the later word counts. An older one does not.
    people.put(who(1), chicago, 5, 1000, start);
    people.put(who(1), sydney, 7, 1000, start);
    CHECK(people.find(who(1))->at == sydney);
    people.put(who(1), chicago, 5, 1001, start);
    CHECK(people.find(who(1))->at == sydney && people.find(who(1))->about_m == 7);
    // Right after the start of the device nothing can be from before it.
    people.put(who(2), chicago, 5, 5000, 3000);
    CHECK(people.find(who(2))->when == 0);
    // A seventeenth person takes the oldest one's place.
    people.clear();
    for (unsigned i = 0; i < PeoplePlaces::capacity; ++i)
        people.put(who(i), chicago, 5, i == 9 ? 9000 : 100 + i, start);
    people.put(who(40), sydney, 5, 0, start);
    for (unsigned i = 0; i < PeoplePlaces::capacity; ++i)
        CHECK(!people.find(who(i)) == (i == 9));
    CHECK(people.find(who(40)));

    Shares shares;
    for (unsigned i = 0; i < Shares::capacity; ++i)
        CHECK(shares.start(who(i), i == 3, 32, 3600000, 1000));
    CHECK(!shares.start(who(7), false, 32, 3600000, 1000) && shares.size() == 4);
    CHECK(shares.start(who(2), false, 99, 3600000, 1000) && shares.size() == 4 &&
          shares.of(who(2))->bits == 32);
    CHECK(!shares.start(who(2), false, 0, 3600000, 1000) && shares.of(who(2)));
    shares.stop(who(1));
    // Listed without gaps, each once.
    CHECK(shares.at(0)->who == who(0) && shares.at(1)->who == who(2) &&
          shares.at(2)->who == who(3) && !shares.at(3));
    CHECK(shares.start(who(7), false, 32, 3600000, 1000) && shares.size() == 4);
    // The numbers go round inside their own room.
    std::uint32_t last = shares.next_token();
    CHECK(last == Shares::first_token);
    for (std::uint32_t i = Shares::first_token; i < Shares::last_token; ++i) {
        const auto t = shares.next_token();
        if (t != last + 1) CHECK(false);
        last = t;
    }
    CHECK(last == Shares::last_token && Shares::ours(last) && !Shares::ours(last + 1));
    CHECK(shares.next_token() == Shares::first_token && !Shares::ours(Shares::first_token - 1));
}

// ---- when it has power -------------------------------------------------------------------
struct Desk final : clocks::Board {
    bool there{true}, for_time{}, speaks{true};
    unsigned opened{}, closed{};
    std::string sky;
    bool gps_open(unsigned) noexcept override {
        if (!there) return false;
        ++opened;
        return true;
    }
    void gps_close() noexcept override { ++closed; }
    bool gps_for_time() noexcept override { return for_time; }
    std::size_t gps(char* out, std::size_t n) noexcept override {
        n = speaks ? std::min(n, sky.size()) : 0;
        std::memcpy(out, sky.data(), n);
        sky.erase(0, n);
        return n;
    }
    bool on() const { return opened != closed; }
};
void power() {
    using State = places::Finder::State;
    clocks::Clock clock;
    Desk desk;
    clocks::Keeper keeper(clock, desk);
    places::Finder finder;
    keeper.attach_finder(&finder);
    std::uint64_t now = 1000;
    const auto go = [&](std::uint64_t ms, bool need = false) {
        for (const auto end = now + ms; now < end; now += 50) {
            if (need) finder.need(now);
            keeper.step(now);
            finder.service(now);
        }
    };
    keeper.start(now);
    go(30000);
    // A device with a clock chip leaves the receiver without power.
    CHECK(!desk.opened && keeper.gps() == clocks::Keeper::Gps::idle &&
          finder.state(now) == State::off);
    // Somebody looks at a page about places.
    go(1000, true);
    CHECK(desk.on() && finder.state(now) == State::looking && !finder.here(now));
    desk.sky = line("GPGSV,3,1,07,01,40,083,46");
    go(200, true);
    CHECK(finder.in_view() == 7 && keeper.gps() == clocks::Keeper::Gps::found);
    desk.sky = gga(1, 9, "2.0") + rmc(lat, lon);
    go(300, true);
    REQUIRE(finder.here(now));
    CHECK(finder.here(now)->at == chicago && finder.state(now) == State::found && desk.on());
    CHECK(clock.source() == clocks::Source::satellites);  // the time comes with it
    // The page is left: it stays on for a while, then goes off by itself.
    go(places::Finder::linger_ms - 1000);
    CHECK(desk.on() && finder.wanted(now) && finder.state(now) == State::looking);
    go(2000);
    CHECK(!desk.on() && finder.state(now) == State::off && finder.here(now));
    // The place itself is forgotten later.
    go(places::Finder::keep_ms - 125000);
    CHECK(finder.here(now));
    go(10000);
    CHECK(!finder.here(now) && desk.opened == 1);
    // A receiver that says nothing: given up, and tried again when asked anew.
    desk.speaks = false;
    go(40000, true);
    CHECK(finder.state(now) == State::silent && !desk.on() &&
          keeper.gps() == clocks::Keeper::Gps::found);
    go(places::Finder::linger_ms + 1000);
    const auto tries = desk.opened;
    desk.speaks = true;
    go(500, true);
    CHECK(desk.opened == tries + 1 && finder.state(now) == State::looking);
    finder.stop();
    go(200);
    CHECK(!desk.on() && !finder.here(now));

    // No receiver at all.
    Desk bare;
    bare.there = false;
    clocks::Clock other;
    clocks::Keeper none(other, bare);
    places::Finder lost;
    none.attach_finder(&lost);
    none.start(0);
    for (std::uint64_t t = 0; t < 1000; t += 50) {
        lost.need(t);
        none.step(t);
    }
    CHECK(lost.state(1000) == State::absent && none.gps() == clocks::Keeper::Gps::absent);

    // A T-Deck Plus listens for the time from the start; a place that comes
    // with it, unasked, is kept nowhere.
    Desk deck;
    deck.for_time = true;
    clocks::Clock third;
    clocks::Keeper time(third, deck);
    places::Finder unasked;
    time.attach_finder(&unasked);
    time.start(0);
    time.step(0);
    CHECK(deck.on());
    deck.sky = gga(1, 9, "1.0") + rmc(lat, lon);
    for (std::uint64_t t = 50; t < 1000; t += 50)
        time.step(t);
    CHECK(third.known() && !deck.on() && !unasked.here(1000));
}

// ---- the lists ------------------------------------------------------------------------------
DeviceId id(std::uint8_t n) {
    DeviceId d{};
    d[0] = n;
    return d;
}
void lists() {
    PeoplePlaces p;
    const std::uint64_t now = 100ull * 3600 * 1000;
    p.put(id(1), chicago, 0, 0, now);
    p.put(id(1), milwaukee, 700, 60000, now);  // older than what is known
    REQUIRE(p.find(id(1)));
    CHECK(p.find(id(1))->at == chicago && !p.find(id(2)));
    p.put(id(1), milwaukee, 700, 0, now + 5);
    CHECK(p.find(id(1))->at == milwaukee && p.find(id(1))->about_m == 700);
    p.put(id(2), {}, 0, 0, now);
    p.put(id(2), chicago, 0, PeoplePlaces::keep_ms + 1, now);
    CHECK(!p.find(id(2)));
    for (std::uint8_t n = 2; n < 20; ++n)
        p.put(id(n), chicago, 0, 0, now + n);
    CHECK(p.find(id(1)) && !p.find(id(2)) && !p.find(id(4)) && p.find(id(5)) &&
          p.find(id(19)));  // the oldest go
    p.forget(id(19));
    CHECK(!p.find(id(19)));
    p.service(now + PeoplePlaces::keep_ms + 10);
    CHECK(!p.find(id(9)) && p.find(id(10)));

    Shares s;
    std::uint64_t t = 1000;
    const std::uint64_t hour = 3600000;
    CHECK(s.start(id(1), false, 32, hour, t) && s.running() && s.size() == 1);
    auto* due = s.due(chicago, t);
    REQUIRE(due);
    s.not_now(*due, t);
    CHECK(!s.due(chicago, t + Shares::retry_ms - 1) && s.due(chicago, t + Shares::retry_ms));
    t += Shares::retry_ms;
    const auto token = s.next_token();
    CHECK(Shares::ours(token) && !Shares::ours(1) && !Shares::ours(0xfffffff0u));
    s.told(*due, chicago, token, t);
    CHECK(!s.due(milwaukee, t + Shares::gap_ms - 1));              // moved, but too soon
    const places::Point near{chicago.lat + 8000, chicago.lon};     // 89 m
    const places::Point far_off{chicago.lat + 9100, chicago.lon};  // 101 m
    CHECK(!s.due(near, t + Shares::gap_ms) && s.due(far_off, t + Shares::gap_ms));
    CHECK(!s.due(chicago, t + Shares::still_ms - 1) && s.due(chicago, t + Shares::still_ms));
    s.answered(token + 1, true);
    CHECK(s.of(id(1))->state == Share::State::sent);
    s.answered(token, false);
    CHECK(s.of(id(1))->state == Share::State::failed);
    // Coarse: only another box is a move.
    CHECK(s.start(id(2), false, 13, hour, t));
    s.told(*s.due(chicago, t), chicago, 5, t);
    CHECK(s.of(id(2))->sent == places::coarse(chicago, 13) && s.of(id(2))->sent != chicago);
    s.stop(id(1));
    CHECK(!s.due(far_off, t + Shares::gap_ms) && s.due(milwaukee, t + Shares::gap_ms));
    // A group is told less often.
    s.clear();
    CHECK(s.start(id(3), true, 32, hour, t));
    s.told(*s.due(chicago, t), chicago, 0, t);
    CHECK(!s.due(milwaukee, t + Shares::group_gap_ms - 1) &&
          s.due(milwaukee, t + Shares::group_gap_ms));
    // Once: ends by itself, and the receiver is not kept on for it.
    s.clear();
    CHECK(s.start(id(4), false, 32, 0, t) && s.of(id(4))->once && s.running());
    s.service(t + Shares::once_ms - 1);
    CHECK(s.size() == 1);
    s.told(*s.due(chicago, t), chicago, 9, t);
    CHECK(!s.running() && !s.due(milwaukee, t + 50000) && s.size() == 1);
    s.service(t + Shares::done_ms);
    CHECK(!s.size());
    // Four at a time; one that is over gives its place away.
    for (std::uint8_t n = 1; n < 5; ++n)
        CHECK(s.start(id(n), false, 32, n == 2 ? 0 : hour, t));
    CHECK(!s.start(id(9), false, 32, hour, t) && s.start(id(1), false, 15, hour, t));
    s.told(*s.due(chicago, t), chicago, 9, t);
    s.told(*s.due(chicago, t), chicago, 9, t);
    CHECK(s.start(id(9), false, 32, hour, t) && s.size() == 4 && !s.of(id(2)));
    s.service(t + hour);
    CHECK(!s.size() && !s.start(id(9), false, 0, hour, t));
}

// ---- on the air --------------------------------------------------------------------------------
void message() {
    mt::Position p{};
    p.at = chicago;
    p.height_m = -5;
    p.has_height = true;
    p.time = evening;
    p.source = 2;
    p.bits = 32;
    std::uint8_t b[mt::position_max];
    const auto n = mt::encode_position(p, b, sizeof b);
    mt::Position q{};
    CHECK(n && mt::decode_position(b, n, q) && q.at == chicago && q.height_m == -5 &&
          q.has_height && q.time == evening && q.source == 2 && q.bits == 32);
    CHECK(b[0] == 0x0d && b[5] == 0x15);  // sfixed32, as the protocol says
    // A coarse one is coarse before it is packed, and says nothing of the height.
    p.bits = 15;
    const auto m = mt::encode_position(p, b, sizeof b);
    CHECK(m < n && mt::decode_position(b, m, q) && q.at == places::coarse(chicago, 15) &&
          q.at != chicago && !q.has_height && q.bits == 15);
    CHECK(!mt::encode_position(p, b, m - 1));
    for (std::size_t i = 0; i < m; ++i)
        CHECK(!mt::decode_position(b, i, q) || i == 0 || !q.at.valid() ||
              q.at == places::coarse(chicago, 15));
    const std::uint8_t wrong[] = {0x0d, 1, 2, 3, 0x7f, 0x15, 5, 6, 7, 8};  // north of the pole
    CHECK(mt::decode_position(wrong, sizeof wrong, q) && !q.at.valid());
}

clocks::Fix fix_at(places::Point at, std::uint16_t speed = 0, std::uint16_t course = 0) {
    clocks::Fix f{};
    f.at = at;
    f.about_m = 8;
    f.height_m = 180;
    f.satellites = 9;
    f.speed_cm = speed;
    f.course = course;
    return f;
}
struct Two {
    Air air;
    Ether ether;
    Phone a{air, ether, 0x10, Model::pager}, b{air, ether, 0x20, Model::tdeck_plus};
    std::optional<places::Point> at_a, at_b;  // what their receivers say
    void go(std::uint64_t ms) {
        for (std::uint64_t t = 0; t < ms; t += 20) {
            for (auto* p : {&a, &b}) {
                const auto& at = p == &a ? at_a : at_b;
                if (at && p->app->finder().wanted(p->now) && p->now % 1000 < 20)
                    p->app->finder().take(fix_at(*at), p->now);
            }
            a.tick(20);
            b.tick(20);
        }
    }
    const DeviceId& who(Phone& p) { return p.app->state().book.at(0)->card.id; }
    const Seen* seen(Phone& p) { return p.app->place_data().people.find(who(p)); }
    const Share* share(Phone& p) { return p.app->place_data().shares.of(who(p)); }
};

void share_live() {
    Two t;
    auto &a = t.a, &b = t.b;
    a.provision(false);
    b.provision(false);
    REQUIRE(pair(a, b));
    a.link.in_range = b.link.in_range = false;  // only LoRa from here on
    a.clock.set(clocks::Source::satellites, evening, a.now);
    b.clock.set(clocks::Source::satellites, evening, b.now);
    t.go(20000);
    REQUIRE(a.node.running() && b.node.running());
    // Nobody asked for anything: no receiver, no place, no pin.
    CHECK(!a.app->finder().wanted(a.now) && !a.app->sharing_place());

    t.at_a = chicago;
    CHECK(a.choose("Places and map") && a.shows("Looking for satellites"));
    CHECK(a.shows("Nobody has sent you their place yet."));
    t.go(1500);
    CHECK(a.app->finder().wanted(a.now) && a.shows("Your place is known to about 26 ft."));
    CHECK(a.choose("Where am I?") && a.shows("41.87810, -87.62980") &&
          a.shows("Good to about 26 ft, 9 satellites") && a.shows("590 ft above the sea"));
    a.key(Key::character, 'u');  // the other kind of distances
    t.go(20);
    CHECK(a.shows("Good to about 8 m") && a.clock.look().units == clocks::Units::metric);
    a.key(Key::back);
    // With whom, how exact, how long.
    CHECK(a.choose("Share my place") && a.shows("Only who you choose gets it"));
    const std::string name = b.app->state().name.chars.data();
    CHECK(a.choose(name.c_str()) && a.shows("Exactly where you are") && a.shows("about 700 m") &&
          a.shows("about 3 km"));
    CHECK(a.choose("Exactly where you are") && a.choose("For 1 hour"));
    CHECK(a.shows("Sharing your place") && a.shows("1 h 00 min more") && a.app->sharing_place());
    const auto quiet = a.node.stats().sent;
    t.go(8000);
    REQUIRE(t.seen(b));
    CHECK(t.seen(b)->at == chicago && t.seen(b)->about_m == 0);
    CHECK(a.shows("Their device got it") && a.node.stats().sent > quiet);
    // The pin stands in front of every title until it ends.
    ui::Screen s{};
    for (int i = 0; i < 3; ++i) {
        a.app->draw(s);
        CHECK(std::strchr(s.rows[0].text.data(), ui::ic::pin) != nullptr);
        a.key(Key::back);
    }
    CHECK(a.app->view() == App::View::list && a.shows("sharing"));

    // It was sealed for them: nobody else on the channel can read it.
    CHECK(a.node.stats().pki_sent > 0);

    // They look: how far, which way, how long ago.
    t.at_b = places::Point{chicago.lat - 90000, chicago.lon};  // 1 km south of there
    CHECK(b.choose("Places and map"));
    t.go(1500);
    const std::string mine = a.app->state().name.chars.data();
    CHECK(b.shows("0.6 mi N") && b.choose(mine.c_str()) && b.shows("0.6 mi to the north") &&
          b.shows("Seen there") && b.shows("41.87810, -87.62980"));
    b.app->finder().take(fix_at(*t.at_b, 120, 270), b.now);
    CHECK(b.shows("As you walk now: to your right"));
    // While standing still nothing more is sent, but for a sign every 15 minutes.
    const auto before = a.node.stats().sent;
    t.go(5 * 60000);
    const auto still = a.node.stats().sent - before;
    CHECK(still <= 1);  // at most their node info
    t.at_a = places::Point{chicago.lat + 20000, chicago.lon};
    t.go(65000);
    CHECK(t.seen(b)->at == *t.at_a && b.shows("0.8 mi to the north"));
    // On the map: the person in the middle, both marked.
    CHECK(b.choose("Show it on the map") && b.app->map_open());
    b.app->draw(s);
    REQUIRE(b.app->picture());
    CHECK(b.app->picture()->mark_count >= 2 && b.app->picture()->marks[0].x == 160);
    CHECK(b.shows("Map  ") && b.shows("No map card"));
    b.key(Key::character, 'q');
    CHECK(!b.app->map_open() && b.shows("Show it on the map"));

    // The hour ends: nothing more goes out, and the receiver goes off.
    t.go(56 * 60000);
    CHECK(!a.app->sharing_place() && !a.app->place_data().shares.size());
    const auto last = t.seen(b)->at;
    t.at_a = milwaukee;
    t.go(4 * 60000);
    CHECK(t.seen(b)->at == last && !a.app->finder().wanted(a.now));
    a.app->draw(s);
    CHECK(std::strchr(s.rows[0].text.data(), ui::ic::pin) == nullptr);
}

void share_choices() {
    Two t;
    auto &a = t.a, &b = t.b;
    a.provision(false);
    b.provision(false);
    REQUIRE(pair(a, b));
    a.link.in_range = b.link.in_range = false;
    t.go(20000);
    t.at_a = chicago;
    const std::string name = b.app->state().name.chars.data();
    // From the person's own page, coarse, once.
    CHECK(a.choose(name.c_str()) && a.choose("Places") &&
          a.shows("You do not know where they are."));
    CHECK(a.choose("Share my place with them") && a.choose("The area") && a.choose("Once, now"));
    t.go(8000);
    REQUIRE(t.seen(b));
    CHECK(t.seen(b)->at == places::coarse(chicago, 15) && t.seen(b)->about_m == 729);
    CHECK(a.shows("once") && a.shows("Their device got it"));
    t.go(70000);
    CHECK(!a.app->sharing_place() && a.shows("It has ended."));
    // What they see of a coarse place says that it is one.
    t.at_b = places::Point{chicago.lat + 900000, chicago.lon};
    home(b);
    const std::string mine = a.app->state().name.chars.data();
    CHECK(b.choose(mine.c_str()) && b.choose("Where they are"));
    t.go(1500);
    CHECK(b.shows("only to 0.5 mi") && b.shows("5.8 mi to the south"));
    // Asked: their device does not answer by itself, its owner is told.
    CHECK(b.choose("Ask where they are") && b.shows("Asked."));
    t.go(6000);
    home(a);
    t.go(20);
    CHECK(a.shows("Someone asks where you are"));
    CHECK(!a.app->sharing_place());
    CHECK(a.choose("Places and map") && a.shows("asks where you are."));
    // Stopped by hand.
    CHECK(a.choose("Share my place") && a.choose(name.c_str()) && a.choose("Exactly") &&
          a.choose("For 8 hours"));
    t.go(3000);
    CHECK(a.shows("8 h 00 min more") && a.choose("Stop sharing") && a.shows("Stopped."));
    CHECK(!a.app->sharing_place() && !a.shows("asks where you are."));
    // Four at once; and a restart ends them all.
    CHECK(a.choose("Share my place") && a.choose(name.c_str()) && a.choose("Exactly") &&
          a.choose("For 4 hours") && a.app->sharing_place());
    a.boot();
    t.go(200);
    CHECK(!a.app->sharing_place() && !a.app->place_data().people.find(t.who(a)));
    // A contact that is removed gets nothing more, and is not on the map.
    CHECK(b.app->place_data().people.find(t.who(b)) != nullptr);
    home(b);
    CHECK(b.choose(mine.c_str()) && b.choose("Remove contact"));
    b.key(Key::character, 'y');
    CHECK(!b.app->state().book.size() && b.choose("Places and map") &&
          b.shows("Nobody has sent you their place yet."));
}

void share_group() {
    Two t;
    auto &a = t.a, &b = t.b;
    a.provision(false);
    b.provision(false);
    REQUIRE(pair(a, b));
    t.go(20000);
    t.at_a = chicago;
    // On the public channel there is no "everyone".
    CHECK(a.choose("Places and map") && a.choose("Share my place") && !a.shows("everyone on it"));
    home(a);
    // The same private network on both.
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
    REQUIRE(a.node.running() && !a.app->state().channel.public_key());
    CHECK(a.choose("Places and map") && a.choose("Share my place") && a.shows("everyone on it") &&
          a.choose("everyone on it") && a.choose("Exactly") && a.choose("For 1 hour"));
    t.go(5000);
    REQUIRE(t.seen(b));
    CHECK(t.seen(b)->at == chicago);
    CHECK(a.app->place_data().shares.at(0)->group &&
          a.app->place_data().shares.at(0)->state == Share::State::sent);
}

void share_as_message() {
    Two t;
    auto &a = t.a, &b = t.b;
    a.provision(true);
    b.provision(true);
    REQUIRE(pair(a, b));
    a.link.in_range = b.link.in_range = false;
    t.go(20000);
    REQUIRE(a.core.running() && b.core.running());
    const std::string name = b.app->state().name.chars.data();
    CHECK(a.choose(name.c_str()) && a.choose("Places") && !a.shows("Ask where they are"));
    CHECK(a.choose("Share my place with them") && a.shows("as a message") &&
          a.choose("The region") && a.shows("Your place is not known yet."));
    t.at_a = chicago;
    t.go(1500);
    CHECK(a.choose("The region") && a.shows("Sent as a message."));
    CHECK(!a.app->sharing_place());
    t.go(20000);
    REQUIRE(t.seen(b));
    CHECK(t.seen(b)->at.valid() && t.seen(b)->about_m == 2915 &&
          places::distance(t.seen(b)->at, chicago) < 4200 &&
          places::distance(t.seen(b)->at, chicago) > 1);
    const std::string mine = a.app->state().name.chars.data();
    CHECK(b.choose(mine.c_str()) && b.choose("Where they are") && b.shows("Told you"));
    const auto& chat = b.app->chat();
    REQUIRE(chat.size());
    CHECK(chat.at(chat.size() - 1)->text.view().substr(0, 10) == "My place: ");
    // One that never arrived is not sent again later: they would take it for
    // where we are then. Other messages are, when Send is pressed on an empty line.
    const auto& sent = a.app->chat();
    const auto last = [&] { return sent.at(sent.size() - 1); };
    home(a);
    CHECK(a.choose(name.c_str()) && a.choose("Places") && a.choose("Share my place with them"));
    t.go(1500);
    b.link.in_range = b.mt_radio.in_range = b.mc_radio.in_range = false;
    CHECK(a.choose("Exactly"));
    for (int i = 0; i < 40 && last()->status != Status::failed; ++i)
        t.go(60000);
    CHECK(last()->status == Status::failed);
    home(a);
    CHECK(a.choose(name.c_str()) && a.choose("Message") &&
          a.shows("Not sent. Share your place again."));
    const auto tries = last()->attempts;
    a.key(Key::select);
    CHECK(a.shows("Share your place again: that one is old.") && last()->status == Status::failed &&
          last()->attempts == tries);
    // Nor one that no radio could carry: other words wait for as long as it takes.
    const auto tell = [&] {
        home(a);
        CHECK(a.choose(name.c_str()) && a.choose("Places") && a.choose("Share my place with them"));
        t.go(1500);
        CHECK(a.choose("Exactly") && a.shows("Sent as a message."));
    };
    b.link.in_range = b.mt_radio.in_range = b.mc_radio.in_range = true;
    home(a);
    CHECK(a.choose("Turn Bluetooth off"));
    for (const bool late : {false, true}) {
        const auto had = b.app->chat().size();
        tell();
        a.mc_radio.dead = a.mt_radio.dead = true;
        a.core.stop();
        a.node.stop();
        home(a);
        CHECK(a.choose(name.c_str()) && a.choose("Message"));
        for (const char ch : std::string(late ? "late" : "soon"))
            a.key(Key::character, ch);
        a.key(Key::select);
        t.go(late ? 40 * 60000 : 5 * 60000);
        CHECK(b.app->chat().size() == had);
        a.mc_radio.dead = a.mt_radio.dead = false;
        t.go(12 * 60000);
        CHECK(b.app->chat().size() == had + (late ? 1 : 2));
        CHECK(b.app->chat().at(had)->text.view().substr(0, 4) == (late ? "late" : "My p"));
    }
    // Words that only look like it are words.
    CHECK(a.choose("Places") == false);
}

// ---- the pages alone, with invented people -------------------------------------------------
struct Crowd final : contacts::PlaceHost {
    std::vector<Person> all;
    std::vector<std::pair<std::string, unsigned>> messages;
    std::size_t place_people() const noexcept override { return all.size(); }
    Person place_person(std::size_t i) const noexcept override { return all[i]; }
    bool ask_place(const DeviceId&) noexcept override { return false; }
    bool message_place(const DeviceId& who, unsigned bits) noexcept override {
        for (const auto& p : all)
            if (p.id == who) messages.emplace_back(p.name, bits);
        return true;
    }
};
struct Pages {
    contacts::PlacePages pages;
    contacts::PlaceData data;
    Crowd people;
    std::uint64_t now{1000000};
    ui::Page page{};

    void add(const char* name, bool live, bool once, bool group = false) {
        contacts::DeviceId id{};
        id[0] = static_cast<std::uint8_t>(people.all.size() + 1);
        people.all.push_back({id, name, live, once, group});
    }
    void look(std::uint64_t later = 0) {
        now += later;
        data.shares.service(now);
        pages.service(data, people, now);
        page = {};
        pages.draw(page, data, people, now, {});
    }
    std::vector<std::string> lines() {
        look();
        std::vector<std::string> all;
        ui::Screen s{};
        ui::layout(page, s.rows.size(), s);
        for (std::size_t i = 0; i < s.count; ++i) {
            std::string plain;
            for (const char* t = s.rows[i].text.data(); *t; ++t)
                if (static_cast<unsigned char>(*t) >= 32) plain += *t;
            all.push_back(plain);
        }
        return all;
    }
    bool shows(const std::string& text) {
        for (const auto& l : lines())
            if (l.find(text) != std::string::npos) return true;
        return false;
    }
    void key(Key k, char c = 0) {
        CHECK(pages.input(k, c, data, people, 13, now));
        look();
    }
    // The n-th thing that can be chosen on the page.
    void choose(unsigned n) {
        for (int i = 0; i < 40; ++i)
            key(Key::up);
        for (unsigned i = 0; i < n; ++i)
            key(Key::down);
        key(Key::select);
    }
    const contacts::Share* share(std::size_t person) {
        return data.shares.of(people.all[person].id);
    }
};
void pages_alone() {
    using Page = contacts::PlacePages::Page;
    Pages t;
    t.pages.open();
    // Nobody at all, and nobody within reach.
    t.choose(1);
    CHECK(t.pages.page() == Page::who && t.shows("Nobody to share with yet."));
    t.add("Away", false, false);
    CHECK(t.shows("Nobody to share with yet.") && !t.shows("Away"));
    t.add("Mail", false, true);
    CHECK(!t.shows("Nobody to share with yet.") && t.shows("Mail"));
    t.add("Ann", true, false);
    t.add("Bob", true, false);
    t.add("Family", true, false, true);
    t.add("Cid", true, false);
    t.add("Dora", true, false);
    CHECK(t.shows("Only who you choose gets it") && t.shows("everyone on it"));

    // What the words promise is what is sent, in both kinds of distances.
    // Rows on "who": Mail, Ann, Bob, Family, Cid, Dora.
    const struct {
        unsigned row, bits;
        const char *metric, *miles;
    } kinds[] = {{0, 32, "Exactly where you are", "Exactly where you are"},
                 {1, 15, "The area, about 700 m", "The area, about half a mile"},
                 {2, 13, "The region, about 3 km", "The region, about 2 miles"}};
    for (const auto& kind : kinds) {
        t.pages.open();
        t.choose(1);
        t.choose(1);  // Ann
        CHECK(t.pages.page() == Page::exact && t.shows("Ann gets") && !t.shows("It goes once"));
        for (const bool miles : {false, true}) {
            t.data.miles = miles;
            for (const auto& other : kinds)
                CHECK(t.shows(miles ? other.miles : other.metric));
        }
        t.data.miles = false;
        t.choose(kind.row);
        t.choose(1);  // an hour
        REQUIRE(t.share(2));
        CHECK(t.pages.page() == Page::sharing && t.share(2)->bits == kind.bits &&
              t.shows(kind.metric) && t.shows("With Ann, 1 h 00 min more"));
        CHECK(t.shows("Waiting for satellites. Go outside.") && t.shows("The pin at the top"));
        t.choose(0);
        CHECK(!t.share(2) && t.shows("Stopped."));
        // The same words for somebody who gets a message.
        t.pages.open();
        t.choose(1);
        t.choose(0);
        CHECK(t.shows("It goes once, as a message"));
        t.choose(kind.row);
        CHECK(t.people.messages.empty() && t.shows("Your place is not known yet."));
        t.data.finder.take(fix_at(chicago), t.now);
        t.choose(kind.row);
        REQUIRE(t.people.messages.size() == 1);
        CHECK(t.people.messages[0].first == "Mail" && t.people.messages[0].second == kind.bits);
        CHECK(!t.data.shares.size());
        t.people.messages.clear();
        t.data.finder.stop();
    }

    // Four at once and not one more; each is listed with the time it has left.
    const unsigned rows[] = {1, 2, 3, 4, 5};
    const char* const lengths[] = {"once", "1 h 00 min", "4 h 00 min", "8 h 00 min"};
    for (unsigned i = 0; i < 5; ++i) {
        t.pages.open();
        t.choose(1);
        t.choose(rows[i]);
        t.choose(0);
        t.choose(i % 4);
        if (i < 4)
            CHECK(t.pages.page() == Page::sharing && t.data.shares.size() == i + 1);
        else
            CHECK(t.pages.page() == Page::menu && t.data.shares.size() == 4 &&
                  t.shows("Four sharings run already."));
    }
    for (const auto* length : lengths)
        CHECK(t.shows(length));
    CHECK(t.shows("Sharing with Family") && !t.shows("Sharing with Dora"));
    t.look(20 * 60000);
    CHECK(t.shows("40 min"));
    t.data.shares.clear();

    // The advice comes at once where one asks for the place, elsewhere after a minute.
    t.data.finder.stop();
    t.pages.open();
    CHECK(t.shows("Looking for satellites...") && !t.shows("Under the open sky"));
    for (int i = 0; i < 60; ++i)
        t.look(1000);
    CHECK(!t.shows("Under the open sky"));
    t.look(1000);
    CHECK(t.shows("Under the open sky"));
    t.choose(2);
    CHECK(t.shows("Where am I?") && t.shows("Under the open sky"));
    t.data.finder.no_receiver(true);
    CHECK(t.shows("This device has no GPS receiver."));
    t.data.finder.no_receiver(false);
    CHECK(t.shows("The GPS receiver does not answer."));

    // Everybody whose place is known, the nearest first, and one after the other on the map.
    auto fix = fix_at(chicago);
    t.data.finder.take(fix, t.now);
    const struct {
        std::size_t who;
        std::int32_t north;
    } far[] = {{2, 3000000}, {3, 40000}, {5, 700000}};
    for (const auto& f : far)
        t.data.people.put(t.people.all[f.who].id, {chicago.lat + f.north, chicago.lon}, 0, 0,
                          t.now);
    t.pages.open();
    t.look();
    const auto l = t.lines();
    const auto line_of = [&](const char* text) {
        for (std::size_t i = 0; i < l.size(); ++i)
            if (l[i].find(text) != std::string::npos) return i;
        return l.size();
    };
    CHECK(line_of("Bob") < line_of("Cid") && line_of("Cid") < line_of("Ann") &&
          line_of("Ann") < l.size());
    CHECK(l[line_of("Bob")].find("440 m N") != std::string::npos);
    t.choose(0);
    REQUIRE(t.pages.map_open());
    for (const char* name : {"Bob", "Cid", "Ann", "Bob"}) {
        t.key(Key::character, 'p');
        CHECK(t.shows(std::string("Map  ") + name));
    }
    CHECK(places::distance(map::point_of(t.pages.map().view()),
                           {chicago.lat + 40000, chicago.lon}) < 30);
    // Nobody's walk moves the map while it shows somebody.
    fix.at.lat -= 3000000;
    t.data.finder.take(fix, t.now);
    const auto held = t.pages.map().view();
    t.look(1000);
    CHECK(t.pages.map().view() == held);
    // The own place is followed from "Where am I?".
    t.key(Key::character, 'q');
    CHECK(t.pages.page() == Page::menu);
    t.choose(2);
    t.choose(0);
    REQUIRE(t.pages.map_open());
    fix.at.lat += 1000000;
    t.data.finder.take(fix, t.now);
    t.look(1000);
    CHECK(places::distance(map::point_of(t.pages.map().view()), fix.at) < 30);
    t.key(Key::back);
    CHECK(t.pages.page() == Page::here);

    // One person's page: close by, walking, coarse, and without our own place.
    t.pages.open(&t.people.all[3].id);
    fix.at = {chicago.lat + 40000 - 2000, chicago.lon};
    fix.speed_cm = 80;
    fix.course = 90;
    t.data.finder.take(fix, t.now);
    CHECK(t.shows("Close to you") && !t.shows("As you walk now"));
    fix.at = chicago;
    t.data.finder.take(fix, t.now);
    t.look(1000);
    CHECK(t.shows("440 m to the north") && t.shows("As you walk now: to your left"));
    fix.speed_cm = 79;
    t.data.finder.take(fix, t.now);
    CHECK(!t.shows("As you walk now"));
    t.data.people.put(t.people.all[3].id, {chicago.lat + 40000, chicago.lon}, 729, 0, t.now);
    t.look(1000);
    CHECK(t.shows("Close to you") && t.shows("only to 730 m"));
    t.data.finder.stop();
    t.look(1000);
    CHECK(!t.shows("Close to you") && !t.shows("to the north") &&
          t.shows("Looking for satellites"));
    CHECK(!t.pages.input(Key::back, 0, t.data, t.people, 13, t.now));  // out of the pages
    // Back from "how exact" leads to where it was asked: the person, reached from the list.
    t.pages.open();
    t.key(Key::up);
    for (int i = 0; i < 20; ++i)
        t.key(Key::down);
    t.key(Key::select);
    REQUIRE(t.pages.page() == Page::person);
    t.choose(1);
    CHECK(t.pages.page() == Page::exact);
    t.key(Key::back);
    CHECK(t.pages.page() == Page::person);
    t.key(Key::back);
    CHECK(t.pages.page() == Page::menu);
    // Somebody's question stays for ten minutes, not longer.
    t.data.asked_by = t.people.all[2].id;
    t.data.asked_at = t.now;
    t.look(10 * 60000 - 1);
    CHECK(t.shows("Ann asks where you are."));
    t.look(1);
    CHECK(!t.shows("asks where you are."));
    // Only people who are reached over LoRa: they are somebody, too.
    Pages few;
    few.add("Ann", true, false);
    few.pages.open();
    few.choose(1);
    CHECK(!few.shows("Nobody to share with yet.") && few.shows("Ann"));
    // The map from the menu starts at the own place and goes along.
    auto walk = fix_at(chicago);
    few.pages.open();
    few.data.finder.take(walk, few.now);
    few.choose(0);
    REQUIRE(few.pages.map_open());
    walk.at.lat += 1000000;
    few.data.finder.take(walk, few.now);
    few.look(1000);
    CHECK(places::distance(map::point_of(few.pages.map().view()), walk.at) < 30);
    // Asked while no radio can.
    t.pages.open(&t.people.all[3].id);
    t.choose(2);
    CHECK(t.shows("LoRa is not on, or busy."));
}

// ---- one identity after the other ------------------------------------------------------------
void map_keys() {
    Air air;
    Ether ether;
    Phone p(air, ether, 0x10, Model::tdeck_plus);
    p.provision(false);
    p.tick(20);
    sim::MapCard card;
    card.put("MESHABLE/MAPS/world.pmtiles", map_vectors::archive_few);
    p.maps.card_in();
    const auto card_task = [&] {
        for (int i = 0; i < 100 && p.maps.take(); ++i) {
            p.maps.work(card);
            p.maps.done();
        }
    };
    CHECK(p.choose("Places and map") && p.choose("Map") && p.app->map_open());
    for (int i = 0; i < 4; ++i) {
        p.tick(20);
        card_task();
    }
    p.tick(20);
    ui::Screen s{};
    p.app->draw(s);
    REQUIRE(p.app->picture());
    CHECK(p.app->picture()->base && p.app->picture()->credit && !p.shows("No map card"));
    const auto at = [&] { return p.maps.shown(); };
    const auto look = [&] {
        p.tick(20);
        card_task();
        p.app->draw(s);
        return at();
    };
    const auto start = look();
    p.key(Key::character, 'd');
    CHECK(look().x == start.x + 64);
    p.key(Key::character, 'a');
    p.key(Key::character, 's');
    CHECK(look() == (map::View{start.zoom, start.x, start.y + 64}));
    p.key(Key::character, 'w');
    p.key(Key::character, 'O');
    CHECK(look().zoom == start.zoom);  // no further out than this
    for (int i = 0; i < 3; ++i)
        p.key(Key::character, 'I');
    CHECK(look().zoom == start.zoom + 2);  // two steps beyond the finest tiles
    p.key(Key::character, 'o');
    CHECK(look().zoom == start.zoom + 1);
    p.key(Key::down);
    CHECK(look().zoom == start.zoom);
    p.key(Key::select);
    CHECK(look().zoom == start.zoom + 1);
    p.key(Key::character, 'm');
    CHECK(p.shows("Your place is not known yet."));
    p.key(Key::character, 'p');
    CHECK(p.shows("Nobody has sent you their place yet."));
    p.app->finder().take(fix_at(sydney), p.now);
    p.key(Key::character, 'm');
    CHECK(places::distance(map::point_of(look()), sydney) < 9000);
    // A finger: pushes the map, brings a spot to the middle, and the title
    // leads back at the second touch.
    using Kind = Gestures::Kind;
    const auto here = look();
    Gestures::Result g{};
    g.kind = Kind::swipe_aside;
    g.dx = -50;
    g.dy = 10;
    CHECK(map_gesture(*p.app, g) && look().x == here.x + 50 && at().y == here.y - 10);
    g = {};
    CHECK(map_gesture(*p.app, g));
    g.kind = Kind::tap;
    g.x = 200;
    g.y = 16 + 88;
    CHECK(map_gesture(*p.app, g) && look().x == here.x + 90);
    g.y = 5;
    CHECK(map_gesture(*p.app, g) && p.app->map_open() && p.shows("Tap here again"));
    CHECK(map_gesture(*p.app, g) && !p.app->map_open() && !map_gesture(*p.app, g));
    CHECK(!p.app->picture());
    p.tick(20);
    CHECK(!p.maps.base());  // its memory is free again
    // Leaving everything stops the search for satellites.
    home(p);
    p.tick(200000);
    CHECK(!p.app->finder().wanted(p.now));
}
}  // namespace

int main() {
    geometry();
    receiver();
    receiver_times();
    list_edges();
    power();
    lists();
    message();
    share_live();
    share_choices();
    share_group();
    share_as_message();
    pages_alone();
    map_keys();
    return meshable_test::summary("test_places");
}
