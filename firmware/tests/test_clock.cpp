// The device's clock (v0.1.253): days and hours, time zones, whose time is
// believed, the clock chip's registers, a GPS receiver's lines, the installer
// page's line, and the keeper that ties them to a simulated board.
//
// `test_clock --zones` prints every change of the offset for the places in the
// list; tools/check_zones.py compares them with the time zone database.
#include "check.hpp"
#include "meshable/clock/keeper.hpp"
#include "zone_cities.hpp"
#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

using namespace meshable::clocks;

namespace {
constexpr std::uint32_t evening = 1798335352u;  // 2026-12-27 01:35:52 UTC
constexpr Zone chicago{-360, Summer::america}, berlin{60, Summer::europe},
    sydney{600, Summer::australia}, auckland{720, Summer::new_zealand}, delhi{330, Summer::none};

// ---- days and hours -----------------------------------------------------------
void calendar() {
    static_assert(days_of(1970, 1, 1) == 0 && days_of(2000, 3, 1) == 11017);
    static_assert(leap(2028) && !leap(2026) && !leap(2100) && leap(2000));
    static_assert(month_days(2028, 2) == 29 && month_days(2027, 2) == 28);
    CHECK(month_days(2027, 0) == 0 && month_days(2027, 13) == 0);
    // Every day of a hundred years, there and back, in order.
    std::int32_t days = 0;
    unsigned weekday = 4;  // a Thursday
    for (std::int32_t y = 1970; y < 2070; ++y)
        for (unsigned m = 1; m <= 12; ++m)
            for (unsigned d = 1; d <= month_days(y, m); ++d, ++days, weekday = (weekday + 1) % 7) {
                REQUIRE(days_of(y, m, d) == days);
                const auto back = date_of(days);
                REQUIRE(back.year == y && back.month == m && back.day == d &&
                        back.weekday == weekday);
            }
    const auto m = moment_of(evening);
    CHECK(m.date.year == 2026 && m.date.month == 12 && m.date.day == 27 && m.date.weekday == 0);
    CHECK(m.hour == 1 && m.minute == 35 && m.second == 52);
    CHECK(seconds_of(2026, 12, 27, 1, 35, 52) == evening);
    CHECK(moment_of(-5).days == 0 && moment_of(-5).hour == 0);
    CHECK(real_date(2028, 2, 29) && !real_date(2027, 2, 29) && !real_date(2027, 4, 0) &&
          !real_date(2027, 13, 1));
}

std::string shown(const Zone& z, std::int64_t utc) {
    const auto m = local(z, utc);
    char t[40];
    std::snprintf(t, sizeof t, "%d-%02u-%02u %02u:%02u", static_cast<int>(m.date.year),
                  m.date.month, m.date.day, m.hour, m.minute);
    return t;
}
void zones() {
    // The minute before and the minute of each change, from published rules.
    CHECK(shown(chicago, seconds_of(2027, 3, 14, 7, 59, 0)) == "2027-03-14 01:59");
    CHECK(shown(chicago, seconds_of(2027, 3, 14, 8, 0, 0)) == "2027-03-14 03:00");
    CHECK(shown(chicago, seconds_of(2027, 11, 7, 6, 59, 0)) == "2027-11-07 01:59");
    CHECK(shown(chicago, seconds_of(2027, 11, 7, 7, 0, 0)) == "2027-11-07 01:00");
    CHECK(shown(berlin, seconds_of(2027, 3, 28, 0, 59, 0)) == "2027-03-28 01:59");
    CHECK(shown(berlin, seconds_of(2027, 3, 28, 1, 0, 0)) == "2027-03-28 03:00");
    CHECK(shown(berlin, seconds_of(2027, 10, 31, 0, 59, 0)) == "2027-10-31 02:59");
    CHECK(shown(berlin, seconds_of(2027, 10, 31, 1, 0, 0)) == "2027-10-31 02:00");
    CHECK(shown(sydney, seconds_of(2027, 4, 3, 15, 59, 0)) == "2027-04-04 02:59");
    CHECK(shown(sydney, seconds_of(2027, 4, 3, 16, 0, 0)) == "2027-04-04 02:00");
    CHECK(shown(sydney, seconds_of(2027, 10, 2, 16, 0, 0)) == "2027-10-03 03:00");
    CHECK(shown(auckland, seconds_of(2027, 9, 25, 13, 59, 0)) == "2027-09-26 01:59");
    CHECK(shown(auckland, seconds_of(2027, 9, 25, 14, 0, 0)) == "2027-09-26 03:00");
    CHECK(shown(delhi, evening) == "2026-12-27 07:05");
    CHECK(shown(chicago, evening) == "2026-12-26 19:35");
    // New Year's Eve in the year that the zone itself is in.
    CHECK(shown(sydney, seconds_of(2026, 12, 31, 13, 30, 0)) == "2027-01-01 00:30");
    CHECK(shown(berlin, seconds_of(2026, 12, 31, 23, 30, 0)) == "2027-01-01 00:30");

    // From local time back, for every hour of two years in every zone.
    for (const auto& place : places) {
        REQUIRE(place.zone.valid());
        CHECK(std::strlen(place.name) <= 20);
        for (std::int64_t t = seconds_of(2027, 1, 1, 0, 0, 0); t < seconds_of(2029, 1, 1, 0, 0, 0);
             t += 3600) {
            const auto there = local_seconds(place.zone, t);
            const auto back = utc_of(place.zone, there);
            // The hour shown twice comes back as the first of the two.
            REQUIRE(back == t || (back == t - 3600 && !summer_time(place.zone, t) &&
                                  summer_time(place.zone, back)));
            REQUIRE(local_seconds(place.zone, back) == there);
        }
    }
    for (std::size_t i = 1; i < place_count; ++i) {
        CHECK(places[i - 1].zone.minutes <= places[i].zone.minutes);
        CHECK(place_of(places[i].zone) == i);  // each zone once
    }
    CHECK(place_of({345, Summer::europe}) == place_count);
    CHECK((!Zone{-721, Summer::none}.valid() && !Zone{841, Summer::none}.valid()));
    CHECK((Zone{-720, Summer::none}.valid() && Zone{840, Summer::none}.valid()));
    CHECK((!Zone{0, static_cast<Summer>(5)}.valid()));
    // The other changes south of the equator, from published rules.
    CHECK(shown(sydney, seconds_of(2027, 10, 2, 15, 59, 0)) == "2027-10-03 01:59");
    CHECK(shown(auckland, seconds_of(2027, 4, 3, 13, 59, 0)) == "2027-04-04 02:59");
    CHECK(shown(auckland, seconds_of(2027, 4, 3, 14, 0, 0)) == "2027-04-04 02:00");
    // Where the list opens: every region near its own hour, others at UTC.
    const std::pair<int, Zone> near[] = {{1, chicago},
                                         {2, berlin},
                                         {3, berlin},
                                         {29, berlin},
                                         {32, berlin},
                                         {14, {120, Summer::europe}},
                                         {9, {180, Summer::none}},
                                         {24, {300, Summer::none}},
                                         {10, delhi},
                                         {25, {345, Summer::none}},
                                         {12, {420, Summer::none}},
                                         {4, {480, Summer::none}},
                                         {21, {480, Summer::none}},
                                         {5, {540, Summer::none}},
                                         {6, sydney},
                                         {11, auckland},
                                         {26, {-180, Summer::none}},
                                         {0, {0, Summer::none}},
                                         {13, {0, Summer::none}}};
    for (const auto& [region, zone] : near)
        CHECK(places[place_near(static_cast<std::uint8_t>(region))].zone == zone);
}

void print_zones() {
    for (std::size_t i = 0; i < place_count; ++i) {
        const auto& zone = places[i].zone;
        int before = 100000;
        for (std::int64_t t = seconds_of(2026, 12, 1, 0, 0, 0); t < seconds_of(2036, 1, 1, 0, 0, 0);
             t += 900) {
            const int offset = static_cast<int>((local_seconds(zone, t) - t) / 60);
            if (offset != before)
                std::printf("%lld %d %s\n", static_cast<long long>(t), offset, zone_cities[i]);
            before = offset;
        }
    }
}

// ---- words --------------------------------------------------------------------
template <typename F>
std::string text(F f) {
    char t[40]{};
    f(t, sizeof t);
    return t;
}
void words() {
    auto time = [](unsigned h, unsigned m, bool long_day) {
        Moment x{};
        x.hour = h;
        x.minute = m;
        return text([&](char* o, std::size_t n) { time_words(x, long_day, o, n); });
    };
    CHECK(time(0, 5, true) == "0:05" && time(0, 5, false) == "12:05 AM");
    CHECK(time(12, 0, true) == "12:00" && time(12, 0, false) == "12:00 PM");
    CHECK(time(11, 59, false) == "11:59 AM" && time(19, 35, false) == "7:35 PM" &&
          time(23, 59, true) == "23:59");
    const auto today = moment_of(seconds_of(2027, 1, 2, 12, 0, 0));
    auto day = [&](std::int32_t y, unsigned m, unsigned d, bool long_day) {
        const auto x = moment_of(seconds_of(y, m, d, 1, 0, 0));
        return text([&](char* o, std::size_t n) { day_words(x, today, long_day, o, n); });
    };
    CHECK(day(2027, 1, 2, true) == "Today" && day(2027, 1, 1, true) == "Yesterday");
    CHECK(day(2026, 12, 31, true) == "Thu 31 Dec 2026" &&
          day(2026, 12, 31, false) == "Thu Dec 31 2026");
    CHECK(day(2027, 1, 3, true) == "Sun 3 Jan" && day(2027, 1, 3, false) == "Sun Jan 3");
    auto age = [](std::uint64_t s) {
        return text([&](char* o, std::size_t n) { age_words(s, o, n); });
    };
    CHECK(age(0) == "now" && age(59) == "now" && age(60) == "1 min" && age(3599) == "59 min");
    CHECK(age(3600) == "1 h" && age(48 * 3600 - 1) == "47 h" && age(48 * 3600) == "2 days");
    CHECK(age(~std::uint64_t{0}) == "694 days");
    auto offset = [](std::int16_t m) {
        return text([&](char* o, std::size_t n) { offset_words({m, Summer::none}, o, n); });
    };
    CHECK(offset(-360) == "UTC-6" && offset(0) == "UTC+0" && offset(330) == "UTC+5:30" &&
          offset(-210) == "UTC-3:30");
    for (unsigned s = 0; s <= static_cast<unsigned>(last_source); ++s)
        CHECK(std::strlen(source_words(static_cast<Source>(s))) > 5);
}

// ---- whose time is believed ------------------------------------------------------
void believing() {
    Clock c;
    CHECK(!c.known() && c.at(5000) == 0 && !c.here(5000));
    CHECK(!c.set(Source::none, evening, 0) && !c.set(static_cast<Source>(5), evening, 0));
    CHECK(!c.set(Source::computer, earliest - 1, 0) && !c.set(Source::computer, latest, 0));
    CHECK(!c.heard(1, 1577836800u, 0));  // a clock that was never set
    CHECK(!c.known() && c.epoch() == 0);

    // The first device nearby is believed, its clock runs on.
    CHECK(c.heard(1, evening, 10000) && c.source() == Source::nearby && c.epoch() == 1);
    CHECK(c.at(10000) == evening && c.at(10999) == evening && c.at(71000) == evening + 61);
    CHECK(!c.here(10000));  // no zone yet
    // One device that says otherwise changes nothing, however often.
    for (int i = 0; i < 5; ++i)
        CHECK(!c.heard(2, evening + 5000, 10000));
    CHECK(c.at(10000) == evening);
    // A second one that agrees with it does.
    CHECK(c.heard(3, evening + 5000 + Clock::agree_s, 10000));
    CHECK(c.at(10000) == evening + 5000 + Clock::agree_s && c.epoch() == 2);
    // Two that disagree with each other do not, and one that agrees with this
    // device's clock ends the doubt.
    CHECK(!c.heard(4, evening + 90000, 10000) && !c.heard(5, evening + 95000, 10000));
    CHECK(!c.heard(6, evening + 5000, 10000));
    CHECK(!c.heard(4, evening + 95000, 10000) && c.epoch() == 2);

    // The same time said a moment later or a little early is no other time.
    const auto ours = c.at(10000);
    CHECK(!c.heard(5, ours, 10000));
    CHECK(!c.heard(9, ours + 90300, 310000) && !c.heard(5, ours - 90, 10000));
    CHECK(!c.heard(8, ours + 90000, 10000) && c.epoch() == 2);  // the doubt had ended before
    CHECK(c.heard(9, ours + 90300, 310000) && c.at(310000) == ours + 90300 && c.epoch() == 3);

    // Better sources, in order; a worse one never speaks over them.
    CHECK(c.set(Source::typed, evening, 0) && c.at(0) == evening);
    CHECK(!c.heard(7, evening + 9000, 0) && !c.heard(8, evening + 9000, 0));
    CHECK(c.set(Source::computer, evening + 60, 0) && c.at(0) == evening + 60);
    CHECK(c.set(Source::satellites, evening + 61, 0));
    CHECK(!c.set(Source::computer, evening + 100, 0) && c.at(0) == evening + 61);
    CHECK(c.set(Source::satellites, evening + 62, 0));
    // The user has the last word, and a computer may correct it again.
    CHECK(c.set(Source::typed, evening + 600, 0) && c.source() == Source::typed);
    CHECK(c.set(Source::computer, evening, 0) && c.source() == Source::computer);

    // Set late in a long run.
    Clock late;
    const std::uint64_t month = 30ull * 86400 * 1000;
    CHECK(late.set(Source::computer, evening, month) && late.at(month) == evening);
    CHECK(late.at(month - 1000) == evening - 1);
    // A clock that ran past what can be believed says nothing.
    CHECK(late.at(month + 1000ull * 86400 * 365 * 20) == 0);

    Look l{chicago, true, false, false};
    late.restore(l);
    CHECK(late.look() == l && late.look_epoch() == 0);
    late.change(l);
    CHECK(late.look_epoch() == 0);
    l.hours24 = true;
    late.change(l);
    CHECK(late.look_epoch() == 1 && late.look().hours24);
    l.zone.minutes = 2000;
    late.change(l);
    late.restore(l);
    CHECK(late.look_epoch() == 1 && late.look().zone == chicago);
    const auto here = late.here(month);
    REQUIRE(here.has_value());
    CHECK(here->hour == 19 && here->minute == 35 && here->date.day == 26);
    CHECK(!late.here_at(0));
}

// ---- the clock chip ---------------------------------------------------------------
void chip_registers() {
    using namespace pcf85063;
    const auto r = encode(Source::computer, evening);
    const Registers want{0x20, 0, 0, 0xa3, 0x52, 0x35, 0x01, 0x27, 0, 0x12, 0x26};
    CHECK(r == want);
    CHECK(!decode(r).utc);  // still stopped
    auto runs = r;
    runs[control] = running;
    CHECK(decode(runs).utc == evening && decode(runs).source == Source::computer);
    // Every source, and times across years, leap days and midnight.
    for (unsigned s = 1; s <= static_cast<unsigned>(last_source); ++s)
        for (std::uint32_t t = earliest; t < latest; t += 86400 * 11 + 3599) {
            auto x = encode(static_cast<Source>(s), t);
            x[control] = running;
            REQUIRE(decode(x).utc == t && decode(x).source == static_cast<Source>(s));
        }
    auto broken = [&](std::size_t at, unsigned value) {
        auto x = runs;
        x[at] = static_cast<std::uint8_t>(value);
        return !decode(x).utc && decode(x).source == Source::none;
    };
    CHECK(broken(memory, 0) && broken(memory, 0xa0) && broken(memory, 0xa5) &&
          broken(memory, 0xb3));             // somebody else's
    CHECK(broken(seconds, 0x52 | was_off));  // it had stopped
    CHECK(broken(control, stopped) && broken(control, twelve_hours) && broken(control, test_mode));
    CHECK(broken(4, 0x60) && broken(4, 0x1a) && broken(5, 0x60) && broken(6, 0x24));
    CHECK(broken(7, 0x32) && broken(7, 0) && broken(9, 0x13) && broken(9, 0) && broken(10, 0xa0));
    CHECK(broken(10, 0x25) && broken(10, 0x40));  // before and after what can be
    // Bits the chip does not define are not read.
    auto noise = runs;
    noise[5] |= 0x80;
    noise[6] |= 0xc0;
    noise[7] |= 0xc0;
    noise[8] = 0xff;
    noise[9] |= 0xe0;
    CHECK(decode(noise).utc == evening);
}

// ---- a GPS receiver ----------------------------------------------------------------
std::string nmea(const std::string& body) {
    unsigned sum = 0;
    for (const char c : body)
        sum ^= static_cast<unsigned char>(c);
    char end[8];
    std::snprintf(end, sizeof end, "*%02X\r\n", sum);
    return "$" + body + end;
}
std::uint32_t gps(GpsLines& g, const std::string& s) {
    std::uint32_t last = 0;
    for (const char c : s)
        if (const auto t = g.feed(c)) last = *t;
    return last;
}
void gps_lines() {
    GpsLines g;
    const std::string good = "GNRMC,013552.00,A,4150.0000,N,08738.0000,W,0.01,,271226,,,A,V";
    CHECK(gps(g, nmea(good)) == evening && g.lines() == 1);
    CHECK(gps(g, nmea("GPRMC,013552,A,,,,,,,271226,,,A")) == evening);
    // Known sentence from the standard's examples: too old to be true.
    CHECK(gps(g, "$GPRMC,225446,A,4916.45,N,12311.12,W,000.5,054.7,191194,020.3,E*68\r\n") == 0);
    CHECK(g.lines() == 3);
    // No fix, other lines, a wrong sum, a line cut short: no time.
    CHECK(!gps(g, nmea("GNRMC,013552.00,V,,,,,,,271226,,,N,V")));
    CHECK(!gps(g, nmea("GNGGA,013552.00,4150.0,N,08738.0,W,1,8,1.0,180,M,,M,,")));
    CHECK(!gps(g, nmea("GNRMC,013552.00,A,,,,,,")) && !gps(g, nmea("GNRMC,0135,A,,,,,,,271226,")));
    CHECK(!gps(g, nmea("GNRMC,013552.00,A,,,,,,,2712,,")));
    CHECK(!gps(g, nmea("GNRMC,243552.00,A,,,,,,,271226,,")) &&
          !gps(g, nmea("GNRMC,013552.00,A,,,,,,,311126,,")) &&
          !gps(g, nmea("GNRMC,01355a.00,A,,,,,,,271226,,")));
    const auto lines = g.lines();
    auto wrong = nmea(good);
    wrong[10] = '9';
    CHECK(!gps(g, wrong) && !gps(g, "$*00\r\n$\r\n$GNRMC*zz\r\n\r\n") && g.lines() == lines);
    CHECK(!gps(g, "$" + std::string(200, 'A') + "*00\r\n") && !gps(g, "GNRMC,1*00\n"));
    // Noise before and inside; the next whole line counts.
    CHECK(gps(g, "\xff\x01$GNR$GN\x7f" + nmea(good)) == evening);
    // A sign that no line has ends this one, also when the sum would be right.
    for (const char odd : {'\x1f', '\x7f'}) {
        auto body = good;
        body[25] = odd;
        const auto n = g.lines();
        CHECK(!gps(g, nmea(body)) && g.lines() == n);
        // Nor when it is right without that sign.
        CHECK(!gps(g, nmea(good).insert(25, 1, odd)) && g.lines() == n);
    }
    auto space = good, tilde = good;  // the first and the last sign there can be
    space[25] = ' ';
    tilde[25] = '~';
    CHECK(gps(g, nmea(space)) == evening && gps(g, nmea(tilde)) == evening);
    // The longest line that is read, and one more; nothing without its start.
    const auto padded = [&](std::size_t n) { return good + std::string(n - good.size() - 3, 'x'); };
    CHECK(gps(g, nmea(padded(96))) == evening && !gps(g, nmea(padded(97))));
    CHECK(!gps(g, nmea(good).substr(1)));
    // Each sign of the line's name and of the numbers matters.
    for (const std::size_t at : {2u, 3u, 4u, 5u}) {
        auto other = good;
        other[at] = other[at] == ',' ? ';' : 'X';
        CHECK(!gps(g, nmea(other)));
    }
    for (std::size_t k = 0; k < 12; ++k)
        for (const char odd : {'/', ':'}) {
            auto other = good;
            other[k < 6 ? 6 + k : good.find("271226") + k - 6] = odd;
            CHECK(!gps(g, nmea(other)));
        }
    // The last second of a day, a leap second, and what comes after them.
    CHECK(gps(g, nmea("GNRMC,235959.00,A,,,,,,,271226")) == evening - 5752 + 86399);
    CHECK(gps(g, nmea("GNRMC,235960.00,A,,,,,,,271226")) == evening - 5752 + 86400);
    CHECK(!gps(g, nmea("GNRMC,235961.00,A,,,,,,,271226")) &&
          !gps(g, nmea("GNRMC,236059.00,A,,,,,,,271226")) &&
          !gps(g, nmea("GNRMC,240000.00,A,,,,,,,271226")));
    CHECK(!gps(g, nmea("GNRMC,01355,A,,,,,,,271226")) &&
          !gps(g, nmea("GNRMC,013552,AA,,,,,,,271226")) &&
          !gps(g, nmea("GNRMC,013552,A,,,,,,271226")) && !gps(g, nmea("GNRMC")));
    // Every sum there can be, in both spellings; and signs beside the digits.
    unsigned sums = 0;
    for (int c = 32; c < 127; ++c) {
        if (c == '*' || c == '$') continue;
        const std::string body = std::string("GNTXT") + static_cast<char>(c);
        auto one = nmea(body);
        const auto n = g.lines();
        (void)gps(g, one);
        for (std::size_t k = one.size() - 4; k < one.size() - 2; ++k)
            if (one[k] >= 'A') one[k] = static_cast<char>(one[k] + 32);
        (void)gps(g, one);
        sums += g.lines() - n;
        for (const char odd : {'/', ':', '@', 'G', '`', 'g'})
            for (const std::size_t k : {one.size() - 4, one.size() - 3}) {
                auto bad = one;
                bad[k] = odd;
                CHECK(!gps(g, bad) && g.lines() == n + 2);
            }
    }
    CHECK(sums == 2 * 93);
    const auto short_ones = g.lines();
    CHECK(!gps(g, "$*0\r\n$*\r\n$A\r\n") && g.lines() == short_ones);
    CHECK(!gps(g, "$A*41\r\n") && g.lines() == short_ones + 1);  // the shortest line there is
    // Lower case sums are allowed.
    auto lower = nmea(good);
    for (auto& c : lower)
        if (&c > &lower[lower.size() - 5] && c >= 'A' && c <= 'F') c = static_cast<char>(c + 32);
    CHECK(gps(g, lower) == evening);
}

// ---- the installer page's line --------------------------------------------------------
std::optional<ComputerTime> usb(UsbLine& u, const std::string& s) {
    std::optional<ComputerTime> last;
    for (const char c : s)
        if (const auto t = u.feed(c)) last = t;
    return last;
}
void usb_lines() {
    UsbLine u;
    const auto t = usb(u, "MESHABLE-TIME 1 1798335352 -360 1 12\n");
    REQUIRE(t.has_value());
    CHECK(t->utc == evening && t->zone == chicago && !t->hours24);
    const auto d = usb(u, "noise\r\n\nMESHABLE-TIME 1 1798335352 330 0 24\r\n");
    REQUIRE(d.has_value());
    CHECK(d->zone == delhi && d->hours24);
    for (const char* bad : {"MESHABLE-TIME 1 1798335352 -360 1\n",
                            "MESHABLE-TIME 1 1798335352 -360 1 12 \n",
                            "MESHABLE-TIME 1 1798335352 -360 1 13\n",
                            "MESHABLE-TIME 1 1798335352 -360 5 12\n",
                            "MESHABLE-TIME 1 1798335352 -721 1 12\n",
                            "MESHABLE-TIME 1 1798335352 841 1 12\n",
                            "MESHABLE-TIME 1 1798335352 -360 -1 12\n",
                            "MESHABLE-TIME 1 1798335352  -360 1 12\n",
                            "MESHABLE-TIME 1 - 0 1 12\n",
                            "MESHABLE-TIME 1 1577836800 -360 1 12\n",
                            "MESHABLE-TIME 1 17983353520 -360 1 12\n",
                            "MESHABLE-TIME 2 1798335352 -360 1 12\n",
                            "xMESHABLE-TIME 1 1798335352 -360 1 12\n",
                            "MESHABLE-TIME 1\n",
                            "MESHABLE-TIME\n",
                            "\n",
                            "MESHABLE-TIME 1 1798335352 -360 1 12\x01\n",
                            "MESHABLE-TIME 1x1798335352 -360 1 12\n",
                            "MESHABLE-TIME 1 1798335352x-360 1 12\n",
                            "MESHABLE-TIME 1 1798335352 -360 1 12~\n",
                            "MESHABLE-TIME 1 1798335352 -360 1 12\x7f\n"})
        CHECK(!usb(u, bad));
    CHECK(!usb(u, std::string(300, 'M') + "\n"));
    // The outermost zones and rules there are.
    CHECK(usb(u, "MESHABLE-TIME 1 1798335352 -720 0 12\n") &&
          usb(u, "MESHABLE-TIME 1 1798335352 840 4 24\n"));
    CHECK(usb(u, "MESHABLE-TIME 1 1798335352 -360 1 12\n").has_value());  // and works again
}

// ---- the keeper on a simulated board -----------------------------------------------------
struct Desk final : Board {
    bool chip{true}, chip_writes{true}, receiver{};
    std::uint64_t* now{};  // for looks_at
    std::vector<std::uint64_t> looks_at;
    unsigned tries{};
    unsigned speed{9600}, open_at{}, opened{}, closed{}, writes{}, looks{}, look_failures{},
        remembered_times{};
    pcf85063::Registers registers{};
    pcf85063::Reading memory{};
    std::string typed, sky;
    std::optional<LookRecord> look;
    std::vector<std::string> said;

    bool chip_read(pcf85063::Registers& out) noexcept override {
        out = registers;
        return chip;
    }
    bool chip_write(std::uint8_t first, const std::uint8_t* data, std::size_t n) noexcept override {
        ++writes;
        if (!chip_writes) return false;
        for (std::size_t i = 0; i < n; ++i)
            registers.at(first + i) = data[i];
        return true;
    }
    pcf85063::Reading remembered() noexcept override { return memory; }
    void remember(Source s, std::uint32_t utc) noexcept override {
        memory = {s, utc};
        ++remembered_times;
    }
    std::size_t computer(char* out, std::size_t n) noexcept override { return take(typed, out, n); }
    bool gps_open(unsigned baud) noexcept override {
        ++tries;
        if (!receiver) return false;
        ++opened;
        open_at = baud;
        return true;
    }
    void gps_close() noexcept override { ++closed; }
    std::size_t gps(char* out, std::size_t n) noexcept override {
        if (open_at == speed) return take(sky, out, n);
        out[0] = '~';  // the wrong speed reads as noise
        return 1;
    }
    bool load_look(std::uint8_t* out, std::size_t n) noexcept override {
        if (!look || n != look->size()) return false;
        std::memcpy(out, look->data(), n);
        return true;
    }
    bool save_look(const std::uint8_t* data, std::size_t n) noexcept override {
        ++looks;
        if (now) looks_at.push_back(*now);
        if (look_failures) {
            --look_failures;
            return false;
        }
        LookRecord r{};
        CHECK(n == r.size());
        std::memcpy(r.data(), data, n);
        look = r;
        return true;
    }
    void say(const char* line) noexcept override { said.emplace_back(line); }

private:
    static std::size_t take(std::string& from, char* out, std::size_t n) {
        const auto k = from.size() < n ? from.size() : n;
        std::memcpy(out, from.data(), k);
        from.erase(0, k);
        return k;
    }
};

void computer_sets_everything() {
    Desk desk;
    Clock clock;
    Keeper keeper(clock, desk);
    keeper.start(0);
    CHECK(!clock.known() && desk.said.back() == "Clock: not set (the clock chip is there)");
    keeper.step(20);
    CHECK(desk.writes == 0 && desk.looks == 0);
    desk.typed = "\nMESHABLE-TIME 1 1798335352 -360 1 12\n";
    keeper.step(40);
    CHECK(clock.source() == Source::computer && clock.at(40) == evening);
    CHECK(clock.look().zone == chicago && clock.look().zone_known && !clock.look().zone_picked &&
          !clock.look().hours24);
    CHECK(desk.said.back() == "Clock: Sat 26 Dec 2026, 19:35:52, from your computer");
    CHECK(pcf85063::decode(desk.registers).utc == evening && desk.writes == 2);
    CHECK(desk.memory.utc == evening && desk.memory.source == Source::computer);
    CHECK(desk.looks == 1);
    for (std::uint64_t t = 60; t < 100000; t += 20)
        keeper.step(t);
    CHECK(desk.writes == 2 && desk.looks == 1);                            // once each
    CHECK(desk.remembered_times == 2 && desk.memory.utc == evening + 60);  // and every minute

    // A restart: the chip ran on, the look is there, nothing is written again.
    Clock again;
    Keeper second(again, desk);
    second.start(1000);
    CHECK(again.source() == Source::computer && again.at(1000) == evening);
    CHECK(again.look() == clock.look());
    CHECK(desk.said.back() == "Clock chip: Sat 26 Dec 2026, 19:35:52, from your computer");
    second.step(1020);
    CHECK(desk.writes == 2 && desk.looks == 1);

    // A zone the user picked stays, whatever a computer says; the time comes.
    auto look = again.look();
    look.zone = berlin;
    look.zone_picked = true;
    again.change(look);
    desk.typed = "MESHABLE-TIME 1 1798335412 -360 1 24\n";
    second.step(2000);
    CHECK(again.look().zone == berlin && !again.look().hours24 && again.at(2000) == evening + 60);
    CHECK(desk.looks == 2 && decode(*desk.look)->zone_picked);
}

void without_a_chip() {
    Desk desk;
    desk.chip = false;
    Clock clock;
    Keeper keeper(clock, desk);
    keeper.start(0);
    CHECK(desk.said.back() == "Clock: not set");
    CHECK(clock.set(Source::typed, evening, 0));
    keeper.step(20);
    CHECK(desk.writes == 0 && desk.memory.utc == evening);
    Clock again;
    Keeper second(again, desk);
    desk.memory.utc += 5;  // that memory runs on
    second.start(0);
    CHECK(again.at(0) == evening + 5 && again.source() == Source::typed);
    CHECK(desk.said.back() == "Clock kept: Sun 27 Dec 2026, 01:35:57 UTC, set by hand");
}

void chip_that_fails() {
    Desk desk;
    desk.chip_writes = false;
    Clock clock;
    Keeper keeper(clock, desk);
    keeper.start(0);
    CHECK(clock.set(Source::typed, evening, 0));
    for (std::uint64_t t = 0; t < 120000; t += 20)
        keeper.step(t);
    CHECK(desk.writes == Keeper::retries);
    CHECK(desk.said.back() == "Clock chip: could not be set");
    // The next new time is a new try, and one that works in the end is the
    // time of that moment, not of the first try.
    CHECK(clock.set(Source::typed, evening + 1000, 120000));
    keeper.step(120000);
    desk.chip_writes = true;
    for (std::uint64_t t = 120020; t < 140000; t += 20)
        keeper.step(t);
    CHECK(pcf85063::decode(desk.registers).utc == evening + 1000 + Keeper::retry_ms / 1000);

    // Settings that cannot be saved are tried again, after a while and not for
    // ever.
    desk.look_failures = 2;
    clock.change({chicago, true, true, true});
    std::uint64_t at = 140000;
    desk.now = &at;
    for (; at < 200000; at += 20)
        keeper.step(at);
    desk.now = nullptr;
    CHECK(desk.looks == 3 && desk.look && decode(*desk.look)->hours24);
    CHECK(desk.looks_at == std::vector<std::uint64_t>(
                               {140000, 140000 + Keeper::retry_ms, 140000 + 2 * Keeper::retry_ms}));
    CHECK(desk.tries == 1);  // there is no GPS here, and it is asked once
    desk.look_failures = 10;
    clock.change({chicago, true, true, false});
    for (std::uint64_t t = 200000; t < 300000; t += 20)
        keeper.step(t);
    CHECK(desk.looks == 6);
}

void satellites() {
    Desk desk;
    desk.chip = false;
    desk.receiver = true;
    Clock clock;
    Keeper keeper(clock, desk);
    keeper.start(0);
    std::uint64_t t = 0;
    const auto fix = [](unsigned minute) {
        char body[64];
        std::snprintf(body, sizeof body, "GNRMC,01%02u52.00,A,,,,,,,271226,,,A,V", minute);
        return nmea(body);
    };
    // The wrong speed first, then the right one, then a while without a fix.
    for (; t < 10000; t += 20) {
        if (t % 1000 == 0) desk.sky += nmea("GNRMC,,V,,,,,,,,,,N,V");
        keeper.step(t);
    }
    CHECK(keeper.gps() == Keeper::Gps::found && desk.opened == 2 && desk.open_at == 9600 &&
          !clock.known());
    CHECK(std::count(desk.said.begin(), desk.said.end(),
                     "GPS receiver found, waiting for the time") == 1);
    CHECK(desk.said.back() == "GPS receiver found, waiting for the time");
    desk.sky += fix(35);
    keeper.step(t);
    keeper.step(t += 20);
    CHECK(clock.source() == Source::satellites && clock.at(t) == evening);
    CHECK(desk.closed == 2 && desk.opened == 2);
    // Later again, at the speed that worked.
    for (const auto end = t + Keeper::gps_again_ms + 5000; t < end; t += 1000) {
        if (desk.sky.size() < 200) desk.sky = fix(40);
        keeper.step(t);
    }
    CHECK(desk.opened == 3 && desk.open_at == 9600 && desk.closed == 3);
    // Anything a computer says now is only good for the zone.
    const auto before = clock.at(t);
    desk.typed = "MESHABLE-TIME 1 1800000000 60 2 24\n";
    keeper.step(t);
    CHECK(clock.source() == Source::satellites && clock.at(t) == before);
    CHECK(clock.look().zone == berlin && clock.look().hours24);

    // Each speed gets three seconds.
    {
        Desk slow;
        slow.receiver = true;
        slow.speed = 1;
        Clock c;
        Keeper k(c, slow);
        k.start(0);
        for (const auto& [at, speed] :
             {std::pair{0ull, 38400u}, std::pair{2980ull, 38400u}, std::pair{3020ull, 9600u},
              std::pair{5900ull, 9600u}, std::pair{6040ull, 115200u}}) {
            for (static std::uint64_t n = 0; n <= at; n += 20)
                k.step(n);
            CHECK(slow.open_at == speed);
        }
    }
    // A board with none of it: the clock stays unknown, nothing goes wrong.
    {
        struct Bare final : Board {
            std::string said;
            void say(const char* line) noexcept override { said = line; }
        } bare;
        Clock c;
        Keeper k(c, bare);
        k.start(0);
        CHECK(bare.said == "Clock: not set" && !c.known());
        CHECK(c.set(Source::typed, evening, 0));
        c.change({chicago, true, true, true});
        for (std::uint64_t n = 0; n < 60000; n += 20)
            k.step(n);
        CHECK(c.source() == Source::typed && c.at(0) == evening && k.gps() == Keeper::Gps::absent &&
              !k.chip());
    }
    // Nothing that speaks: a few rounds, then peace.
    Desk quiet;
    quiet.receiver = true;
    quiet.speed = 1;
    Clock c;
    Keeper k(c, quiet);
    k.start(0);
    k.step(0);
    CHECK(k.gps() == Keeper::Gps::looking && k.chip());
    for (std::uint64_t n = 0; n < 200000; n += 20)
        k.step(n);
    CHECK(quiet.opened == 9 && quiet.closed == 9 && k.gps() == Keeper::Gps::silent);
}

void look_record() {
    const Look l{{-210, Summer::america}, true, true, true};
    const auto r = encode(l);
    const LookRecord want{'M', 'T', 'Z', 1, 0x2e, 0xff, 1, 7};
    CHECK(r == want && decode(r) == l);
    CHECK(decode(encode(Look{})) == Look{});
    for (std::size_t i = 0; i < 4; ++i) {
        auto x = r;
        x[i] ^= 1;
        CHECK(!decode(x));
    }
    auto x = r;
    x[6] = 5;
    CHECK(!decode(x));
    x = r;
    x[7] = 8;  // v0.1.255: distances in kilometres
    CHECK(decode(x) && decode(x)->units == Units::metric);
    CHECK(decode(encode(*decode(x))) == decode(x));
    x[7] = 23;
    CHECK(decode(x) && decode(x)->units == Units::miles && decode(x)->hours24);
    x[7] = 24;
    CHECK(!decode(x));
    x = r;
    x[5] = 0x7f;
    CHECK(!decode(x));
}
}  // namespace

int main(int argc, char** argv) {
    if (argc == 2 && std::strcmp(argv[1], "--zones") == 0) {
        print_zones();
        return 0;
    }
    calendar();
    zones();
    words();
    believing();
    chip_registers();
    gps_lines();
    usb_lines();
    computer_sets_everything();
    without_a_chip();
    chip_that_fails();
    satellites();
    look_record();
    return meshable_test::summary("clock");
}
