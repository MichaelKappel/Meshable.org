// When a message came (v0.1.253): what stands beside it with and without a
// clock, across midnight, a corrected clock and a restart; the pages about the
// time; and what both networks get and give.
#include "check.hpp"
#include "kept_card.hpp"
#include "phone_sim.hpp"
#include "saved_before.hpp"
#include <memory>

using namespace sim;
namespace clocks = meshable::clocks;
namespace mt = meshable::mesh::meshtastic;
using clocks::Source;
using clocks::Summer;

namespace {
constexpr std::uint32_t evening = 1798335352u;  // 2026-12-26 19:35:52 in Chicago
constexpr clocks::Zone chicago{-360, Summer::america}, berlin{60, Summer::europe};
constexpr std::uint64_t minute = 60000, hour = 60 * minute;

// Two people who write to each other over Bluetooth.
struct Two {
    Air air;
    Ether ether;
    Phone a{air, ether, 0x10, Model::pager}, b{air, ether, 0x20, Model::tdeck_plus};
    Two() {
        a.provision(false);
        b.provision(false);
        CHECK(pair(a, b));
    }
    void pass(std::uint64_t ms) {  // long waits in few steps
        for (std::uint64_t t = 0; t < ms; t += ms / 100 + 1)
            for (auto* p : {&a, &b})
                p->tick(ms / 100 + 1);
    }
    void open(Phone& p) {
        home(p);
        const auto name = std::string(p.app->state().book.at(0)->card.name.chars.data());
        CHECK(p.choose(name.c_str()) && p.choose("Message"));
    }
    void say(Phone& from, const char* text) {
        open(from);
        from.type(text);
        from.key(Key::select);
        run(a, b, 200);
    }
};
// The row that has `text`, as a reader sees it; empty if there is none.
std::string line(const Phone& p, const char* text) {
    for (const auto& row : p.screen())
        if (std::strstr(row.data(), text)) return row.data();
    return {};
}
bool has(const std::string& row, const char* words) {
    return row.find(words) != std::string::npos;
}
int position(const Phone& p, const char* text) {
    const auto rows = p.screen();
    for (std::size_t i = 0; i < rows.size(); ++i)
        if (std::strstr(rows[i].data(), text)) return static_cast<int>(i);
    return -1;
}

void without_a_clock() {
    Two t;
    t.say(t.b, "hello");
    t.open(t.a);
    CHECK(has(line(t.a, "hello"), "hello  now"));
    t.pass(5 * minute + 1000);
    CHECK(has(line(t.a, "hello"), " 5 min"));
    t.pass(2 * hour);
    CHECK(has(line(t.a, "hello"), " 2 h"));
    t.pass(49 * hour);
    CHECK(has(line(t.a, "hello"), " 2 days"));
    t.say(t.b, "again");
    t.open(t.a);
    CHECK(has(line(t.a, "again"), " now") && has(line(t.a, "hello"), " 2 days"));
    // Mine on the other side of the bubble, its mark still behind it.
    t.open(t.b);
    const auto mine = line(t.b, "hello");
    CHECK(mine.find("2 days") < mine.find("hello"));
    CHECK(t.b.shows_with("hello", meshable::ui::ic::checks));
    char text[16];
    t.a.app->clock_text(text, sizeof text);
    CHECK(!text[0]);
    // The time alone is no help without the zone: still how long ago.
    CHECK(t.a.clock.set(Source::satellites, evening, t.a.now));
    t.a.tick(20);
    t.a.app->clock_text(text, sizeof text);
    CHECK(!text[0] && has(line(t.a, "hello"), " 2 days"));
}

void with_a_clock() {
    Two t;
    for (auto* p : {&t.a, &t.b}) {
        CHECK(p->clock.set(Source::computer, evening, p->now));
        p->clock.restore({chicago, true, false, p == &t.b});
    }
    t.say(t.b, "hello");
    t.open(t.a);
    CHECK(has(line(t.a, "hello"), "hello  7:35 PM"));
    CHECK(position(t.a, "Today") < 0);  // all of today: no line about it
    char text[16];
    t.a.app->clock_text(text, sizeof text);
    CHECK(std::string(text) == "7:35 PM");
    t.b.app->clock_text(text, sizeof text);
    CHECK(std::string(text) == "19:35");
    CHECK(has(line(t.b, "hello"), "19:35  hello"));
    t.pass(3 * minute);
    t.say(t.a, "good evening to you as well, and see you");
    CHECK(has(line(t.a, "hello"), "7:35 PM"));                        // it does not move on
    CHECK(position(t.a, "7:38 PM") == position(t.a, "and see you"));  // beside the last row

    // Past midnight a line says which day a message was.
    t.pass(5 * hour);
    CHECK(position(t.a, "Yesterday") >= 0 && position(t.a, "Yesterday") < position(t.a, "hello"));
    t.say(t.b, "morning");
    t.open(t.a);
    CHECK(position(t.a, "Today") > position(t.a, "and see you") &&
          position(t.a, "Today") + 1 == position(t.a, "morning"));
    CHECK(line(t.a, "Today") == std::string(17, ' ') + "Today" &&
          has(line(t.a, "morning"), "12:38 AM"));
    // Messages of one day follow each other without a gap.
    CHECK(position(t.a, "hello") + 1 == position(t.a, "good evening"));
    t.pass(24 * hour);
    CHECK(position(t.a, "Sat Dec 26") >= 0 && position(t.a, "Yesterday") > position(t.a, "hello") &&
          position(t.a, "Today") < 0);
    t.open(t.b);
    CHECK(position(t.b, "Sat 26 Dec") >= 0);

    // On the eight rows of the Pager the newest message and its time are there.
    t.open(t.a);
    t.a.app->set_rows(8);
    meshable::ui::Screen s{};
    t.a.app->draw(s);
    bool found = false;
    for (std::size_t i = 0; i < s.count; ++i) {
        char plain[80];
        meshable::ui::plain(s.rows[i].text.data(), plain, sizeof plain);
        found |= std::strstr(plain, "morning  12:38 AM") != nullptr;
    }
    CHECK(found);
}

// Where the time stands beside my own messages of every width, delivered and
// not; no row is ever wider than the screen, and the words are whole.
void every_width() {
    Two t;
    constexpr std::uint32_t morning = 1798301040u;  // 10:04 AM
    unsigned waited = 0;
    for (const bool there : {true, false}) {
        t.b.link.in_range = t.b.mt_radio.in_range = there;
        for (std::size_t n = 1; n <= 60; ++n) {
            CHECK(t.a.clock.set(Source::computer, morning, t.a.now));
            t.a.clock.restore({chicago, true, false, false});
            const char c = static_cast<char>('a' + n % 26);
            const std::string words(n, c);
            t.say(t.a, words.c_str());
            t.a.tick(20);
            const auto rows = t.a.screen();
            std::ptrdiff_t signs = 0;
            std::string last;  // the newest message's last row
            for (std::size_t r = 0; r < rows.size(); ++r) {
                CHECK(std::strlen(rows[r].data()) <= 40);
                const std::string text = rows[r].data();
                if (r == 0 || r + 2 >= rows.size()) continue;  // title, writing line, keys
                if (text.find(std::string(n % 27 ? n % 27 : 27, c)) == std::string::npos) continue;
                last = text;
            }
            for (const auto& row : rows)
                signs += std::count(row.data(), row.data() + std::strlen(row.data()), c);
            CHECK(signs >= static_cast<std::ptrdiff_t>(n));
            // The bubble is as wide as the longest row, two more columns at its
            // sides; behind it the mark, " waiting" with it, and a free column.
            const auto status = sim::last(t.a)->status;
            CHECK(there ? status == Status::delivered : status != Status::delivered);
            waited += status == Status::waiting;
            const std::size_t mark = status == Status::waiting ? 10 : 2;
            const std::size_t width = std::min<std::size_t>(n, 27) + 2 + mark + 1;
            const std::size_t left = 40 - width;
            const char* want = left >= 9 ? "10:04 AM  " : left >= 6 ? "10:04  " : "";
            const auto at = last.find(':');
            if (!*want) {
                CHECK(at == std::string::npos);
                continue;
            }
            REQUIRE(at != std::string::npos);
            CHECK(last.compare(at - 2, std::strlen(want) + 1, want + std::string(1, c)) == 0);
            CHECK(at - 2 + std::strlen(want) == left + 1);  // the bubble has not moved
            t.a.app->input(Key::back, 0, t.a.now);
            home(t.a);
            CHECK(t.a.choose("T-Deck") && t.a.choose("Delete messages") &&
                  t.a.choose("Delete them"));
        }
    }
    CHECK(waited > 40);
}

void learned_late() {
    Two t;
    t.say(t.b, "before");
    t.open(t.a);
    t.pass(10 * minute);
    CHECK(has(line(t.a, "before"), "10 min"));
    // The clock is set now; what came before gets its time from how long ago.
    CHECK(t.a.clock.set(Source::typed, evening, t.a.now));
    t.a.clock.restore({chicago, true, true, false});
    t.a.tick(20);
    CHECK(has(line(t.a, "before"), "7:25 PM"));
    CHECK(t.a.app->chat().at(0)->when / 60 == (evening - 600) / 60);
    const auto epoch = t.a.app->chat().epoch();
    t.pass(5 * hour);
    CHECK(t.a.app->chat().epoch() == epoch);  // nothing to write for that
    // A second off is nothing; an hour off is corrected.
    CHECK(t.a.clock.set(Source::computer, t.a.clock.at(t.a.now) + 2, t.a.now));
    t.a.tick(20);
    CHECK(t.a.app->chat().epoch() == epoch);
    CHECK(t.a.clock.set(Source::computer, t.a.clock.at(t.a.now) + 3600, t.a.now));
    t.a.tick(20);
    CHECK(has(line(t.a, "before"), "8:25 PM") && t.a.app->chat().epoch() == epoch + 1);
    // A message sent again on request is of the moment it went again.
    t.b.link.in_range = t.b.mt_radio.in_range = false;
    t.say(t.a, "late");
    t.pass(Chat::give_up_ms + 5 * minute);
    REQUIRE(last(t.a)->status == Status::failed);
    const auto first = last(t.a)->when;
    t.a.key(Key::select);
    t.a.tick(20);
    CHECK(last(t.a)->when >= first + 15 * 60);
}

void menu_pages() {
    Air air;
    Ether ether;
    Phone p(air, ether, 0x10, Model::pager);
    p.provision(false);
    CHECK(has(line(p, "Time"), "set up"));
    CHECK(p.choose("Time") && p.app->view() == App::View::time);
    CHECK(p.shows("The time is not known yet.") && p.shows("choose") && !p.app->typing());
    CHECK(p.shows("It comes from the computer you install") && p.shows("Enter: open  ALT: back"));
    p.key(Key::down);
    CHECK(p.shows("Enter: change  ALT: back"));
    // On a very small screen the chosen row is still in sight.
    p.key(Key::down);
    p.app->set_rows(5);
    {
        meshable::ui::Screen s{};
        p.app->draw(s);
        bool found = false;
        for (std::size_t i = 0; i < s.count; ++i)
            found |= std::strstr(s.rows[i].text.data(), "Set it by hand") != nullptr;
        CHECK(found);
    }
    p.app->set_rows(13);
    readable(p, "time");
    // By hand: the zone comes first, near the region of the radio.
    CHECK(p.choose("Set it by hand"));
    CHECK(p.shows("Choose your time zone first") && p.shows("> Chicago") && p.shows("UTC-6"));
    CHECK(p.choose("New York"));
    CHECK(p.clock.look().zone_known && p.clock.look().zone_picked &&
          p.clock.look().zone.minutes == -300);
    CHECK(has(line(p, "Time zone"), "New York, Toronto"));
    CHECK(p.choose("Set it by hand") && p.app->typing() && p.shows("  _...-..-..  ..:.."));
    p.type("20261");
    CHECK(p.shows("  2026-1_-..  ..:.."));
    p.key(Key::select);
    CHECK(p.shows("Type all twelve numbers.") && !p.clock.known());
    p.type("3x 1");  // only numbers count
    p.key(Key::up);
    p.key(Key::down);
    CHECK(p.shows("  2026-13-1_  ..:..") && !p.shows("Type all"));
    p.type("12035");
    p.key(Key::select);
    CHECK(p.shows("There is no such day or time.") && !p.clock.known());
    for (const char* wrong : {"202612262400", "202612262360", "202613262300", "202611310000"}) {
        for (int i = 0; i < 20; ++i)
            p.key(Key::erase);
        CHECK(p.shows("  _...-") && !p.shows("set it"));
        p.type(wrong);
        CHECK(p.shows("Enter: set it  ALT: back") && !p.shows("no such day"));
        p.key(Key::select);
        CHECK(p.shows("There is no such day or time.") && !p.clock.known());
    }
    for (int i = 0; i < 20; ++i)
        p.key(Key::erase);
    p.type("199912312359");
    p.key(Key::select);
    CHECK(p.shows("That day is too long ago") && !p.clock.known());
    for (int i = 0; i < 12; ++i)
        p.key(Key::erase);
    p.type("2026122620359");  // one too many
    CHECK(p.shows("  2026-12-26  20:35"));
    p.key(Key::select);
    CHECK(!p.app->typing() && p.shows("8:35 PM") && p.shows("Sat Dec 26 2026") &&
          p.shows("Time set by hand") && !p.shows("It comes from the computer"));
    CHECK(p.clock.source() == Source::typed && p.clock.at(p.now) == evening - 52);
    // 24 hours, and another zone while the time is known.
    CHECK(p.shows("12 hours") && p.choose("Clock") && p.shows("24 hours") && p.shows("20:35") &&
          p.shows("Sat 26 Dec 2026"));
    CHECK(p.clock.look().hours24 && p.clock.look_epoch() > 0);
    CHECK(p.choose("Time zone") && has(line(p, "> New York"), "20:35"));
    CHECK(p.choose("Berlin") && p.shows("2:35  Sun 27 Dec 2026"));
    CHECK(p.choose("Time zone") && p.shows("> Berlin"));
    p.key(Key::back);
    CHECK(p.shows("Set it by hand"));
    p.key(Key::back);
    CHECK(p.app->view() == App::View::list && has(line(p, "Time"), "2:35"));
    // A zone that is not in the list, from a computer.
    p.clock.change({{345, Summer::europe}, true, false, true});
    CHECK(p.choose("Time") && has(line(p, "Time zone"), "UTC+5:45"));
    p.key(Key::back);
    // Every row of the list can be reached and chosen.
    CHECK(p.choose("Time") && p.choose("Time zone"));
    for (int i = 0; i < 60; ++i)
        p.key(Key::up);
    CHECK(p.shows("> Honolulu"));
    for (int i = 0; i < 60; ++i)
        p.key(Key::down);
    CHECK(p.shows("> Tonga, Samoa"));
    p.key(Key::select);
    CHECK(p.clock.look().zone.minutes == 780);

    // A device without a clock object has no such row.
    FakeLink link(air, 0x77);
    MemoryStore store;
    auto bare = std::make_unique<App>(link, store, Model::pager, Version{0, 1, 253}, pager_keys);
    bare->show();
    bare->service(1000);
    App::Rows rows{};
    bare->draw(rows);
    for (const auto& row : rows)
        CHECK(!std::strstr(row.data(), "Time"));
}

// ---- on a card ------------------------------------------------------------------------
struct CardPhone : Hands<CardPhone> {
    FakeLink link;
    MemoryStore own;
    CardFiles card;
    std::optional<CardSlot> slot;
    clocks::Clock clock;
    std::optional<App> app;
    std::uint64_t now = 1000;
    CardPhone(Air& air, std::uint8_t last) : link(air, last) {
        air.links.push_back(&link);
        boot();
    }
    // As after a loss of power: the clock starts anew.
    void boot() {
        app.reset();
        slot.emplace(own, &card);
        clock = {};
        now = 1000;
        app.emplace(link, slot->ids, Model::pager, Version{0, 1, 253}, pager_keys);
        app->attach_clock(&clock);
        app->show();
        tick();
        tick();
    }
    void tick(std::uint64_t ms = 10) {
        now += ms;
        slot->step();
        app->service(now);
        slot->step();
    }
    App& the_app() { return *app; }
    const App& the_app() const { return *app; }
};

// A card with messages from v0.1.252 goes into an updated device: everything is
// there, nothing is claimed about when it was, and nothing goes out by itself.
void a_card_of_252() {
    Air air;
    CardPhone d(air, 0x10);
    const auto& old = saved_before::card_252();
    for (int i = 0; i < 2; ++i) {
        d.card.identity[i] = saved_before::bytes(old.identity[i]);
        d.card.chats[i] = saved_before::bytes(old.chats[i]);
    }
    const auto before = d.card.chats[d.card.chat_file().generation & 1u];
    d.card.identity_writes = d.card.chat_writes = 0;
    d.boot();
    d.clock.restore({chicago, true, false, false});
    CHECK(d.clock.set(Source::computer, evening, d.now));
    for (int i = 0; i < 50; ++i)
        d.tick(20);
    const auto& chat = d.app->chat();
    const auto what = [&](std::size_t i) { return chat.at(i)->text.view(); };
    REQUIRE(chat.size() == 5 && d.app->state().book.size() == 1 && d.app->unread() == 1);
    CHECK(what(0) == "See you at the lake" && what(1) == "Bring the map" &&
          what(2) == "Which way?" && what(3) == "On my way" && what(4) == "Left at the mill");
    CHECK(chat.at(0)->status == Status::delivered && chat.at(2)->status == Status::failed &&
          chat.at(3)->status == Status::failed && chat.at(4)->unread);
    for (std::size_t i = 0; i < chat.size(); ++i)
        CHECK(chat.at(i)->when == 0 && chat.at(i)->earlier);
    for (std::uint64_t t = 0; t < 86400000; t += 600000)
        CHECK(!chat.due(d.now + t));
    // Put in and only looked at, a card stays as v0.1.252 can read it.
    CHECK(d.card.chat_writes == 0 && d.card.identity_writes == 0 &&
          d.card.chats[d.card.chat_file().generation & 1u] == before);
    CHECK(d.choose("Pager 3F20") && d.choose("Message") && d.shows("Left at the mill"));
    d.tick();
    CHECK(d.app->unread() == 0 && !d.shows("Today") && !d.shows("7:35") && !d.shows("ago"));
    // The first change writes it in the new way, beside the old copy.
    CHECK(d.card.chat_writes == 1);
    const auto now = d.card.chat_file();
    CHECK(now.version == chat_file::kind.version && now.version == 2);
    d.boot();
    CHECK(d.app->chat().size() == 5 && d.app->unread() == 0 &&
          d.app->chat().at(4)->text.view() == "Left at the mill");
}

void kept_on_a_card() {
    Air air;
    CardPhone a(air, 0x10), b(air, 0x20);
    const auto both = [&](int n, std::uint64_t ms = 10) {
        for (int i = 0; i < n; ++i) {
            a.tick(ms);
            b.tick(ms);
        }
    };
    for (auto* d : {&a, &b})
        CHECK(d->choose("Turn Bluetooth on"));
    both(3);
    for (auto* d : {&a, &b})
        CHECK(d->choose("Pair a nearby device"));
    both(4, App::settle_ms);
    for (auto* d : {&a, &b})
        d->key(Key::character, 'y');
    both(4);
    const auto say = [&](CardPhone& from, const char* text) {
        while (from.app->view() != App::View::list)
            from.key(Key::back);
        CHECK(from.choose("Pager 3F") && from.choose("Message"));
        from.type(text);
        from.key(Key::select);
        both(3);
    };
    const auto row = [](const CardPhone& d, const char* text) -> std::string {
        for (const auto& r : d.screen())
            if (std::strstr(r.data(), text)) return r.data();
        return {};
    };
    const auto open = [&](CardPhone& d) {
        while (d.app->view() != App::View::list)
            d.key(Key::back);
        CHECK(d.choose("Pager 3F") && d.choose("Message"));
    };
    say(b, "no clock yet");
    a.boot();
    both(2);
    open(a);
    CHECK(has(row(a, "no clock yet"), "no clock yet") && !has(row(a, "no clock yet"), "now") &&
          !has(row(a, "no clock yet"), "min"));  // nobody knows, so nothing is said
    a.clock.restore({chicago, true, false, false});
    CHECK(a.clock.set(Source::computer, evening, a.now));
    say(b, "with a clock");
    open(a);
    CHECK(has(row(a, "with a clock"), "7:35 PM") && !has(row(a, "no clock yet"), ":"));
    CHECK(row(a, "Today").empty() && row(a, "Yesterday").empty() && row(a, "1970").empty());
    // The clock is lost with the power, the time of the message is not.
    a.boot();
    a.clock.restore({chicago, true, false, false});
    both(2);
    open(a);
    CHECK(has(row(a, "with a clock"), "7:35 PM"));
    CHECK(a.app->chat().at(1)->when == evening && a.app->chat().at(1)->earlier);
    CHECK(a.clock.set(Source::computer, evening + 86400 * 3, a.now));
    a.tick();
    CHECK(!row(a, "Sat Dec 26").empty() && a.app->chat().at(1)->when == evening);
    // Without a zone the age counts, also over the restart.
    a.clock.restore({});
    CHECK(has(row(a, "with a clock"), "3 days"));
    // Nothing is written again and again for a clock that runs.
    const auto writes = a.card.chat_writes;
    both(200, 60000);
    CHECK(a.card.chat_writes == writes);
}

// ---- the networks ---------------------------------------------------------------------
void hand(AirRadio& r, const mt::Header& h, const std::vector<std::uint8_t>& body,
          std::uint32_t port, const Channel& channel = {}) {
    mt::Data d{};
    d.portnum = port;
    d.payload = body.data();
    d.payload_size = body.size();
    meshable::mesh::LoRaRadio::Frame f{};
    f.size = mt::build(h, d, channel, meshtastic::long_fast, f.data.data(), f.data.size());
    CHECK(f.size > 0);
    f.snr_db = 5;
    r.inbox.push_back(f);
}
std::vector<std::uint8_t> position_of(std::uint32_t utc, std::uint8_t source) {
    std::vector<std::uint8_t> b{0x0d, 1, 2, 3, 4, 0x15, 5, 6, 7, 8, 0x25};  // latitude, longitude
    for (int i = 0; i < 4; ++i)
        b.push_back(static_cast<std::uint8_t>(utc >> (8 * i)));
    b.insert(b.end(), {0x28, source, 0x98, 0x01, 9});
    return b;
}

// The time a node takes from such a message, or 0.
std::uint32_t time_in(const std::vector<std::uint8_t>& b) {
    mt::Position p{};
    if (!mt::decode_position(b.data(), b.size(), p)) return 0;
    return p.source >= 2 ? p.time : 0;
}

void from_the_mesh() {
    const auto good = position_of(evening, 2);
    CHECK(time_in(good) == evening);
    CHECK(time_in(position_of(evening, 3)) == evening);
    for (const std::uint8_t source : {std::uint8_t{0}, std::uint8_t{1}, std::uint8_t{4}})
        CHECK(!time_in(position_of(evening, source)));
    CHECK(!time_in({good.begin(), good.end() - 5}));  // no source in it
    for (std::size_t n = 0; n < good.size(); ++n) {
        const std::vector<std::uint8_t> cut(good.begin(),
                                            good.begin() + static_cast<std::ptrdiff_t>(n));
        const auto t = time_in(cut);
        CHECK(t == 0 || t == evening);
    }

    Air air;
    Ether ether;
    Phone p(air, ether, 0x10, Model::tdeck_plus);
    p.provision(false);
    p.tick(20);
    REQUIRE(p.node.running());
    std::uint32_t id = 100;
    const auto from = [&](std::uint32_t node, const std::vector<std::uint8_t>& body,
                          const Channel& channel = {}) {
        mt::Header h{};
        h.to = mt::broadcast;
        h.from = node;
        h.id = ++id;
        h.flags = mt::flags(3, false);
        hand(p.mt_radio, h, body, mt::port_position, channel);
        p.tick(20);
        p.tick(20);
    };
    from(0x501, position_of(evening, 1));  // a place set by hand has no time of its own
    CHECK(!p.clock.known());
    Channel other{};
    other.name.assign("Else");
    from(0x501, position_of(evening, 2), other);  // not a channel of ours
    CHECK(!p.clock.known());
    from(0x501, position_of(1577836800u, 2));  // a receiver that starts in 2020
    CHECK(!p.clock.known());
    from(0x501, good);
    CHECK(p.clock.source() == Source::nearby);
    const auto now = p.clock.at(p.now);
    CHECK(now == evening || now == evening + 1);
    from(0x666, position_of(evening + 90000, 2));
    from(0x666, position_of(evening + 90000, 2));
    CHECK(p.clock.at(p.now) <= evening + 1);  // one voice against it
    CHECK(p.choose("Time") && p.shows("Which time zone are you in?"));
}

void to_meshcore() {
    using meshable::mesh::CoreNode;
    Air air;
    Ether ether;
    Phone a(air, ether, 0x10, Model::pager), b(air, ether, 0x20, Model::tdeck_plus);
    a.link.in_range = b.link.in_range = false;
    a.provision(true);
    b.provision(true);
    run(a, b, 100);
    REQUIRE(a.core.running() && b.core.running());
    CHECK(a.core.clock_now() < clocks::earliest);  // counts from what was saved
    CHECK(a.clock.set(Source::computer, evening, a.now));
    run(a, b, 100);
    CHECK(a.core.clock_now() >= evening && a.core.clock_now() <= evening + 1);
    // Its adverts bring the time to a device that has none, for its own stamps
    // only: what it shows needs a better source.
    run(a, b, 40000);
    CHECK(b.core.clock_now() >= evening && b.core.clock_now() <= evening + 60);
    CHECK(!b.clock.known());

    // A device whose clock is known does not follow others, and one that had
    // been led far ahead comes back.
    Phone c(air, ether, 0x30, Model::pager);
    c.link.in_range = false;
    c.provision(true);
    run(a, c, 100);
    CHECK(c.clock.set(Source::computer, evening + 5 * 86400, c.now));
    c.tick(20);
    CHECK(c.core.clock_now() >= evening + 5 * 86400);
    run(a, c, 40000);
    CHECK(a.core.clock_now() < evening + 200);
    CHECK(c.clock.set(Source::computer, evening, c.now));
    c.tick(20);
    CHECK(c.core.clock_now() >= evening && c.core.clock_now() <= evening + 1);
    // Unless it is close: then it waits, so that no stamp is used twice.
    CHECK(c.clock.set(Source::computer, evening - 300, c.now));
    std::uint32_t before = 0;
    for (int i = 0; i < 100; ++i) {
        c.tick(1000);
        CHECK(c.core.clock_now() >= before);
        before = c.core.clock_now();
    }
    // Over a restart of the radio and of the device.
    c.provision(true);
    run(a, c, 100);
    CHECK(c.core.clock_now() >= c.clock.at(c.now) && c.core.clock_now() < evening + 200);
}

// Another identity on the same device keeps the device's clock.
void other_identity() {
    Air air;
    FakeLink link(air, 0x41);
    MemoryStore own;
    CardFiles card;
    CardSlot slot(own);
    clocks::Clock clock;
    CHECK(clock.set(Source::computer, evening, 0));
    clock.restore({berlin, true, true, true});
    App app(link, slot.ids, Model::pager, Version{0, 1, 253}, pager_keys);
    app.attach_clock(&clock);
    app.show();
    app.service(1000);
    slot.insert(card);
    app.service(2000);
    app.service(3000);
    char text[16];
    app.clock_text(text, sizeof text);
    CHECK(slot.ids.identity() == Identity::card && std::string(text) == "2:35");
}
}  // namespace

int main() {
    without_a_clock();
    with_a_clock();
    every_width();
    learned_late();
    menu_pages();
    kept_on_a_card();
    a_card_of_252();
    from_the_mesh();
    to_meshcore();
    other_identity();
    return meshable_test::summary("message_times");
}
