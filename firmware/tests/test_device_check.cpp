// "Check this device" (v0.1.254): the report, when it goes to the boot log,
// and whole simulated devices whose owner goes through the check.
#include "check.hpp"
#include "meshable/contacts/touch.hpp"
#include "meshable/clock/usb_line.hpp"
#include "phone_sim.hpp"
#include <algorithm>
#include <initializer_list>
#include <string>
#include <tuple>
#include <vector>

using namespace sim;
namespace checks = meshable::checks;
namespace ui = meshable::ui;
using checks::Part;
using checks::Report;
using checks::Result;

namespace {
bool starts(const std::string& s, const char* with) {
    return s.rfind(with, 0) == 0;
}
std::size_t lines_of(const std::vector<std::string>& log, const char* with) {
    return static_cast<std::size_t>(
        std::count_if(log.begin(), log.end(), [&](const auto& l) { return starts(l, with); }));
}
std::string last_line(const std::vector<std::string>& log, const char* with) {
    for (std::size_t i = log.size(); i-- > 0;)
        if (starts(log[i], with)) return log[i];
    return "";
}

// What was measured and what was tried, together.
void one_finding() {
    Report r;
    for (std::size_t i = 0; i < checks::part_count; ++i)
        CHECK(!r.has(static_cast<Part>(i)) && r.result(static_cast<Part>(i)) == Result::none);
    CHECK(r.count(Result::none) == checks::part_count);
    // Not there: what was tried cannot bring it back.
    r.tried(Part::sound, Result::works, "heard");
    CHECK(r.result(Part::sound) == Result::none);
    const struct {
        Result measured, tried, both;
    } table[] = {
        {Result::untried, Result::none, Result::untried},
        {Result::untried, Result::untried, Result::untried},
        {Result::untried, Result::works, Result::works},
        {Result::untried, Result::fails, Result::fails},
        {Result::untried, Result::look, Result::look},
        {Result::works, Result::untried, Result::works},
        {Result::works, Result::look, Result::look},
        {Result::works, Result::fails, Result::fails},
        {Result::look, Result::works, Result::look},
        {Result::look, Result::fails, Result::fails},
        {Result::look, Result::untried, Result::look},
        {Result::fails, Result::works, Result::fails},
        {Result::fails, Result::look, Result::fails},
        {Result::off, Result::none, Result::off},
        {Result::off, Result::works, Result::works},
    };
    for (const auto& row : table) {
        r.measured(Part::radio, row.measured, "%s", "m");
        r.tried(Part::radio, row.tried, "t");
        CHECK(r.result(Part::radio) == row.both);
    }

    char line[128];
    Report w;
    w.measured(Part::sound, Result::untried, "volume %u%%", 60u);
    w.line(Part::sound, line, sizeof line);
    CHECK(std::string(line) == "Check: sound untried: volume 60%");
    w.tried(Part::sound, Result::works, "heard");
    w.line(Part::sound, line, sizeof line);
    CHECK(std::string(line) == "Check: sound works: heard; volume 60%");
    w.measured(Part::keys, Result::untried, "%s", "");
    w.line(Part::keys, line, sizeof line);
    CHECK(std::string(line) == "Check: keys untried");
    w.tried(Part::keys, Result::fails, "wanted ?, got k");
    w.line(Part::keys, line, sizeof line);
    CHECK(std::string(line) == "Check: keys fails: wanted ?, got k");
    CHECK(w.count(Result::works) == 1 && w.count(Result::fails) == 1);
    // Longer than its place: cut, and the line still fits the caller's.
    const std::string longer(200, 'x');
    w.measured(Part::radio, Result::works, "%s", longer.c_str());
    w.tried(Part::radio, Result::works, longer.c_str());
    w.line(Part::radio, line, sizeof line);
    CHECK(std::string(line) ==
          "Check: radio works: " + longer.substr(0, 47) + "; " + longer.substr(0, 47));
}

void when_it_is_told() {
    Report r;
    r.measured(Part::radio, Result::untried, "%s", "");
    r.measured(Part::sound, Result::untried, "%s", "");
    r.measured(Part::start, Result::works, "power on");
    char line[128];
    std::vector<std::string> log;
    checks::Reporter t("T-Deck Plus", "0.1.254");
    const auto run = [&](std::uint64_t from, std::uint64_t to) {
        for (auto now = from; now < to; now += 20)
            if (t.step(now, r, line, sizeof line)) log.emplace_back(line);
    };
    run(0, checks::Reporter::first_ms);
    CHECK(log.empty() && !t.printing());
    CHECK(t.step(checks::Reporter::first_ms, r, line, sizeof line) && t.printing());
    CHECK(std::string(line) == "Check: Meshable 0.1.254 on a T-Deck Plus, running for 60 s");
    run(60020, 61000);
    REQUIRE(log.size() == 4);
    CHECK(log[0] == "Check: radio untried" && log[1] == "Check: sound untried" &&
          log[2] == "Check: start works: power on" &&
          log[3] == "Check: end, 1 work, 0 to look at, 0 fail, 2 not tried");
    // Then only what changes, once; a new detail is not a change.
    log.clear();
    run(61000, 62000);
    CHECK(log.empty());
    r.measured(Part::radio, Result::works, "3 sent, 1 heard");
    run(62000, 63000);
    r.measured(Part::radio, Result::works, "3 sent, 2 heard");
    run(63000, 64000);
    REQUIRE(log.size() == 1);
    CHECK(log[0] == "Check: radio works: 3 sent, 1 heard");
    // Asked for: whole again. Asked while it is being told: once more after it.
    log.clear();
    t.ask();
    run(64000, 64060);
    t.ask();
    run(64060, 65000);
    CHECK(lines_of(log, "Check: Meshable") == 2 && lines_of(log, "Check: end") == 2 &&
          log.size() == 10);

    // The page asks right after the start: as soon as the parts had their time,
    // and the one after a minute is then not told again.
    checks::Reporter early("T-LoRa Pager", "0.1.254");
    log.clear();
    early.ask();
    for (std::uint64_t now = 0; now < 120000; now += 20) {
        if (early.step(now, r, line, sizeof line)) log.emplace_back(line);
        if (now + 20 == checks::Reporter::ready_ms) CHECK(log.empty());
    }
    CHECK(lines_of(log, "Check: Meshable") == 1 && lines_of(log, "Check: end") == 1);
    CHECK(log[0] == "Check: Meshable 0.1.254 on a T-LoRa Pager, running for 22 s");
}

void usb_line() {
    meshable::clocks::UsbLine in;
    const auto feed = [&in](const char* text) {
        bool time = false;
        for (; *text; ++text)
            time |= in.feed(*text).has_value();
        return time;
    };
    CHECK(!in.take_check());
    CHECK(!feed("MESHABLE-CHECK 1") && !in.take_check());
    CHECK(!feed("\n") && in.take_check() && !in.take_check());
    for (const char* wrong : {"MESHABLE-CHECK\n", "MESHABLE-CHECK 2\n", "MESHABLE-CHECK 1 \n",
                              " MESHABLE-CHECK 1\n", "MESHABLE-CHECK 11\n", "\n", "MESHABLE\n"})
        CHECK(!feed(wrong) && !in.take_check());
    // As the page sends them: both lines at once, after a line end.
    CHECK(feed("\nMESHABLE-TIME 1 1798301040 -360 1 12\nMESHABLE-CHECK 1\n") && in.take_check());
    // A line that was too long does not count, whatever its end looks like.
    CHECK(!feed((std::string(80, 'x') + "\n").c_str()) && !in.take_check());
}

struct TagReader final : meshable::contacts::Nfc {
    bool there{true}, running{};
    unsigned started{}, stopped{}, idle_polls{};
    std::vector<Result> say;  // the next answers, else pending
    bool start_read() noexcept override {
        ++started;
        return running = there;
    }
    bool start_write(const std::uint8_t*, std::size_t) noexcept override { return false; }
    Result poll(std::uint8_t*, std::size_t, std::size_t& size) noexcept override {
        size = 0;
        idle_polls += !running;
        if (!running || say.empty()) return Result::pending;
        const auto r = say.front();
        say.erase(say.begin());
        return r;
    }
    void stop() noexcept override {
        running = false;
        ++stopped;
    }
};

using View = App::View;

void open_check(Phone& p) {
    home(p);
    CHECK(p.choose("Check this device") && p.app->view() == View::check);
}
Result result(const Phone& p, Part part) {
    return p.check->report().result(part);
}
std::string tried(const Phone& p, Part part) {
    return p.check->report().tried(part).detail.data();
}
// Everything the Pager has: sound, a motor, a lit keyboard and a tag reader.
void equip(Phone& p, TagReader* tags) {
    p.app->set_sound(App::Sound::ready, 0);
    if (p.model == Model::pager) p.app->set_vibration(App::Toggle::off);
    p.app->set_key_light(App::KeyLight::off);
    if (tags) p.app->attach_nfc(tags);
}

void whole_walk_on_a_pager() {
    Row r;
    r.all();
    TagReader tags;
    equip(r.a, &tags);
    r.run(40000);  // they know each other's keys and names by now
    auto& a = r.a;
    home(a);
    CHECK(a.choose("My network and tags") && a.choose("People nearby") && a.choose("Ben"));
    open_check(a);
    const auto row_of = [&a](const char* words) {
        const auto rows = a.screen();
        for (std::size_t i = 0; i < rows.size(); ++i)
            if (std::strstr(rows[i].data(), words)) return i;
        return rows.size();
    };
    // What nobody knows yet before what works.
    CHECK(row_of("> ") == 1 && row_of("Start the check") == 1 && row_of("Sound") == 2 &&
          row_of("Keys") > 2 && row_of("Keys") < row_of("LoRa radio"));
    CHECK(!a.shows("GPS") && !a.shows("Touch") && a.shows("0 fail"));
    readable(a, "the check");
    a.app->set_rows(13);

    // Sound: played at once, although the volume is at 0.
    CHECK(!a.app->trying(Part::sound) && !a.app->take_check_chime());
    CHECK(a.choose("Start the check") && a.app->trying(Part::sound));
    CHECK(a.shows("Sound, 1 of 7") && a.app->take_check_chime() && !a.app->take_check_chime());
    CHECK(a.choose("Play it again") && a.app->take_check_chime() && a.app->trying(Part::sound));
    CHECK(a.choose("Yes, I hear it") && result(a, Part::sound) == Result::works);
    // Vibration.
    CHECK(a.app->trying(Part::vibration) && a.shows("Vibration, 2 of 7") &&
          a.app->take_check_shake() && a.choose("Once more") && a.app->take_check_shake());
    CHECK(a.choose("No, nothing") && result(a, Part::vibration) == Result::fails &&
          tried(a, Part::vibration) == "not felt");
    // The keys blink, whatever the user has set; then the setting holds again.
    CHECK(a.app->trying(Part::light));
    unsigned on = 0, off = 0;
    for (int i = 0; i < 120; ++i) {
        r.run(20);
        ++(a.app->key_light(false) ? on : off);
    }
    CHECK(on == 60 && off == 60);
    CHECK(a.choose("Yes, they blink") && result(a, Part::light) == Result::works);
    CHECK(!a.app->key_light(false) && a.app->key_light(true));
    // The wheel: any order, each once.
    CHECK(a.shows("Wheel, 4 of 7") && a.shows("press"));
    a.key(Key::down);
    a.key(Key::select);
    a.key(Key::down);
    CHECK(a.app->view() == View::check && !a.app->typing());
    a.key(Key::up);
    CHECK(result(a, Part::roller) == Result::works);
    // The keys: a wrong sign is named and does not count.
    CHECK(a.app->typing() && a.shows("Keys, 5 of 7") && a.shows("Hi 12?!"));
    a.type("Hi 1w");
    CHECK(a.shows("That came as \"w\". Wanted: \"2\"") && a.shows("Hi 1_"));
    a.type("2?!");
    CHECK(result(a, Part::keys) == Result::works &&
          tried(a, Part::keys) == "all came, after 1 others" && !a.app->typing());
    // A tag that is taken away too soon, then read.
    CHECK(a.shows("NFC tags, 6 of 7") && tags.running && tags.started == 1);
    tags.say = {TagReader::Result::pending, TagReader::Result::failed};
    r.run(100);
    CHECK(tags.running && tags.started == 2 && a.app->trying(Part::tags));
    tags.say = {TagReader::Result::read};
    r.run(100);
    CHECK(!tags.running && result(a, Part::tags) == Result::works);
    // Somebody answers over LoRa. Bluetooth has no part in it.
    CHECK(a.shows("LoRa radio, 7 of 7") && a.shows("Ben") && a.shows("Nobody is near"));
    readable(a, "who is near");
    a.app->set_rows(13);
    CHECK(a.choose("Ben") && a.shows("Asking Ben over LoRa...") && !a.shows("Nobody"));
    a.key(Key::select);
    a.key(Key::down);
    CHECK(a.shows("Asking Ben over LoRa..."));
    r.run(9000);
    CHECK(result(a, Part::radio) == Result::works &&
          tried(a, Part::radio) == "a contact answered, heard at 6 dB");
    // Back on the list of parts, with the report on its way.
    CHECK(a.shows("Go through it again") && a.shows("Report: meshable.org/install") &&
          a.shows("1 fail"));
    r.run(1000);
    CHECK(last_line(a.log, "Check: sound") == "Check: sound works: heard; volume 0%");
    CHECK(last_line(a.log, "Check: vibration") ==
          "Check: vibration fails: not felt; turned off in the list");
    CHECK(starts(last_line(a.log, "Check: radio"),
                 "Check: radio works: a contact answered, heard at 6 dB; "));
    CHECK(starts(a.log.back(), "Check: end, "));
    for (const auto& line : a.log)  // no names in it
        CHECK(line.find("Ben") == std::string::npos && line.find("Ann") == std::string::npos &&
              line.size() < meshable::contacts::CheckService::line_size - 1);
    // What fails stands first, also when it is no longer failing: the rows stay
    // where they are until the list is opened again.
    CHECK(row_of("Vibration") == 2 && row_of("Sound") > 3);
    // A part by itself: what is known, what to do, and once more.
    CHECK(a.choose("Vibration") && a.shows("It does not work.") && a.shows("Not felt."));
    readable(a, "one part");
    a.app->set_rows(13);
    CHECK(a.choose("Try it now") && a.shows("Do you feel it?") && !a.shows("of 7") &&
          a.app->take_check_shake());
    CHECK(a.choose("Yes, I feel it") && a.shows("It works.") && a.shows("Felt."));
    a.key(Key::back);
    CHECK(a.app->view() == View::check && a.shows("0 fail") && row_of("Vibration") == 2);
    a.key(Key::back);
    CHECK(a.app->view() == View::list);
}

// The T-Deck Plus has a touch screen instead of a motor and a tag reader.
struct Deck {
    Air air;
    Ether ether;
    Phone d{air, ether, 0x20, Model::tdeck_plus};
    ui::Screen screen{};
    bool panel{true};
    Deck() {
        d.provision(false);
        d.app->set_rows(13);
        equip(d, nullptr);
        run(1000);
    }
    void run(std::uint64_t ms) {
        for (std::uint64_t t = 0; t < ms; t += 20) {
            d.now += 20;
            d.app->service(d.now);
            d.check->step(
                d.now,
                [&](Report& r) {
                    r.measured(Part::touch, panel ? Result::untried : Result::fails, "%s",
                               panel ? "the panel answers" : "no panel found");
                },
                [&](const char* line) { d.log.emplace_back(line); });
        }
    }
    bool tap(int x, int y) { return meshable::contacts::check_tap(*d.app, screen, x, y); }
    void to_touch() {
        open_check(d);
        CHECK(d.choose("Touch screen") && d.choose("Try it now") && d.app->trying(Part::touch));
    }
    // Where the words to tap are, read off the screen.
    std::pair<int, int> target() {
        d.app->draw(screen);
        for (std::size_t i = 0; i < screen.count; ++i) {
            char t[ui::line_bytes + 1];
            ui::plain(screen.rows[i].text.data(), t, sizeof t);
            if (const char* at = std::strstr(t, "Tap here"))
                return {static_cast<int>(at - t) * 8 + 32, static_cast<int>(i) * 16 + 8};
        }
        return {-1, -1};
    }
};

void touch() {
    Deck k;
    CHECK(!k.tap(10, 10));  // not while something else is on the screen
    k.to_touch();
    std::vector<std::pair<int, int>> seen;
    for (int i = 0; i < 3; ++i) {
        const auto [x, y] = k.target();
        REQUIRE(x > 0 && x < 320 && y > 16 && y < 208);
        for (const auto& s : seen)
            CHECK(std::abs(s.second - y) >= 40 && std::abs(s.first - x) >= 60);
        seen.emplace_back(x, y);
        // The edges of a word count, too.
        CHECK(k.tap(x + (i == 0 ? 60 : i == 1 ? -60 : 0), y + (i == 0 ? 10 : i == 1 ? -10 : 0)));
    }
    CHECK(result(k.d, Part::touch) == Result::works &&
          tried(k.d, Part::touch) == "3 of 3 taps right" && !k.d.app->trying(Part::touch));

    // Another row than the one under the finger: said, counted, and in the report.
    k.to_touch();
    auto [x, y] = k.target();
    CHECK(k.tap(x + 5, y + 32) && k.d.shows("That tap came 5 right, 32 down of it."));
    readable(k.d, "a tap beside");
    k.d.app->set_rows(13);
    for (int i = 0; i < 3; ++i) {
        const auto [tx, ty] = k.target();
        CHECK(k.tap(tx, ty));
    }
    CHECK(result(k.d, Part::touch) == Result::look &&
          tried(k.d, Part::touch) == "3 right, 1 beside: 5 right, 32 down");
    // Never right: four are enough.
    k.to_touch();
    for (int i = 0; i < 4; ++i) {
        CHECK(k.d.app->trying(Part::touch));
        CHECK(k.tap(x - 100, y));
    }
    CHECK(!k.d.app->trying(Part::touch) && result(k.d, Part::touch) == Result::fails &&
          tried(k.d, Part::touch) == "0 right, 4 beside: -100 right, 0 down");
    // Nothing comes at all.
    k.to_touch();
    k.d.key(Key::select);
    CHECK(result(k.d, Part::touch) == Result::fails && tried(k.d, Part::touch) == "no tap came");
    // A panel that is not found cannot be called working by anyone.
    k.panel = false;
    k.run(1000);
    CHECK(result(k.d, Part::touch) == Result::fails && k.d.shows("No panel found."));
}

// ---- the pages by themselves: every word, colour and edge ----------------------
using meshable::contacts::CheckPages;
using Wish = CheckPages::Wish;

struct Desk {
    Report r;
    CheckPages pages;
    CheckPages::Peers peers;
    ui::Page p{};
    std::uint64_t now = 1000;
    const meshable::contacts::KeyLabels& keys;
    explicit Desk(const meshable::contacts::KeyLabels& k = meshable::contacts::pager_keys)
        : keys(k) {}
    void draw() {
        p.clear();
        pages.draw(p, r, peers, keys);
    }
    bool key(Key k, char c = 0) { return pages.input(k, c, r, peers, now); }
    static std::string plain(const ui::Line& l) {
        char t[ui::line_bytes + 1];
        ui::plain(l.text.data(), t, sizeof t);
        return t;
    }
    // The body line with these words; its index, or none.
    std::size_t line(const char* words) {
        draw();
        for (std::size_t i = 0; i < p.size; ++i)
            if (plain(p.body[i]).find(words) != std::string::npos) return i;
        return ui::Page::none;
    }
    bool says(const char* words) { return line(words) != ui::Page::none; }
    // Opens the check on this one part's page.
    void part(Part which, Result result, const char* detail = "") {
        r = Report{};
        r.measured(which, result, "%s", detail);
        pages.open(r);
        pages.cursor() = 1;
        CHECK(pages.rows(peers) == 2);
        CHECK(key(Key::select));
    }
    std::string muted() {
        draw();
        std::string all;
        for (std::size_t i = 0; i < p.size; ++i)
            if (p.body[i].role == ui::Role::muted) all += plain(p.body[i]) + " ";
        return all;
    }
    bool wishes(Wish w) { return pages.take(w); }
};

void every_word() {
    const struct {
        Result result;
        const char *word, *sentence;
        int hue;  // -1: grey
        ui::Role role;
    } table[] = {
        {Result::works, "works", "It works.", ui::mint, ui::Role::strong},
        {Result::look, "look", "Worth a look.", ui::amber, ui::Role::warn},
        {Result::fails, "fails", "It does not work.", ui::coral, ui::Role::warn},
        {Result::untried, "not tried", "Not tried yet.", -1, ui::Role::strong},
        {Result::off, "off", "It is off.", -1, ui::Role::strong},
    };
    for (std::size_t i = 0; i < checks::part_count; ++i) {
        const auto part = static_cast<Part>(i);
        for (const auto& t : table) {
            Desk d;
            const bool set = part == Part::clock && t.result == Result::untried;
            const bool none_in = part == Part::card && t.result == Result::off;
            const char* word = set ? "not set" : none_in ? "none in" : t.word;
            const char* sentence = set       ? "The time is not known yet."
                                   : none_in ? "No card is in."
                                             : t.sentence;
            d.r.measured(part, t.result, "%s", "");
            d.pages.open(d.r);
            d.draw();
            REQUIRE(d.p.size == 2 && d.p.anchor == 0);
            const auto row = Desk::plain(d.p.body[1]);
            CHECK(row.find(word) != std::string::npos && row[0] == ' ');
            const char ink =
                t.hue < 0 ? ui::mk::ink_muted : ui::mk::ink(static_cast<std::uint8_t>(t.hue));
            CHECK(std::strstr(d.p.body[1].text.data(), (std::string(1, ink) + word).c_str()));
            // The icon in the colour of the result, too.
            CHECK(std::strchr(d.p.body[1].text.data(), ui::mk::ink(static_cast<std::uint8_t>(
                                                           t.hue < 0 ? int{ui::sky} : t.hue))));
            d.pages.cursor() = 1;
            d.draw();
            CHECK(d.p.anchor == 1 && Desk::plain(d.p.body[0])[0] == ' ' &&
                  Desk::plain(d.p.body[1])[0] == '>');
            CHECK(d.p.footer[0].role ==
                  (t.result == Result::fails ? ui::Role::warn : ui::Role::muted));
            CHECK(d.key(Key::select));
            const auto at = d.line(sentence);
            REQUIRE(at == 0);
            CHECK(d.p.body[0].role == t.role);
            if (t.result == Result::works) CHECK(d.muted().empty());
            for (std::size_t k = 0; k < d.p.size; ++k)
                CHECK(d.p.body[k].columns() <= 39 || d.p.body[k].role == ui::Role::focus);
            CHECK(!d.says("Try it now") ==
                  (part == Part::radio || part == Part::bluetooth || part == Part::card ||
                   part == Part::storage || part == Part::battery || part == Part::clock ||
                   part == Part::gps || part == Part::memory || part == Part::start));
            CHECK(d.key(Key::back) && d.says("Start the check") && !d.key(Key::back));
        }
    }
    // What to do about it, where it differs by what is wrong.
    const struct {
        Part part;
        Result result;
        const char* words;  // null: nothing to do
    } advice[] = {
        {Part::radio, Result::fails, "does not start"},
        {Part::radio, Result::off, "Choose your region"},
        {Part::radio, Result::look, "same region and channel"},
        {Part::radio, Result::untried, "Nobody was heard yet"},
        {Part::bluetooth, Result::fails, "Restart the device"},
        {Part::bluetooth, Result::off, "Turn it on"},
        {Part::sound, Result::fails, "louder"},
        {Part::sound, Result::untried, nullptr},
        {Part::vibration, Result::fails, "report it"},
        {Part::vibration, Result::untried, nullptr},
        {Part::light, Result::fails, "too old"},
        {Part::light, Result::untried, nullptr},
        {Part::keys, Result::fails, "which key"},
        {Part::keys, Result::look, nullptr},
        {Part::roller, Result::fails, "Clean"},
        {Part::roller, Result::untried, nullptr},
        {Part::touch, Result::fails, "report the numbers"},
        {Part::touch, Result::look, "report the numbers"},
        {Part::touch, Result::untried, nullptr},
        {Part::tags, Result::fails, "flat on the back"},
        {Part::tags, Result::untried, nullptr},
        {Part::card, Result::look, "FAT32"},
        {Part::card, Result::off, "stay on the card"},
        {Part::storage, Result::fails, "gone after a restart"},
        {Part::battery, Result::look, "Charge it"},
        {Part::clock, Result::untried, "installer page"},
        {Part::gps, Result::fails, "from your computer"},
        {Part::gps, Result::untried, "still being looked for"},
        {Part::memory, Result::look, "report the numbers"},
        {Part::start, Result::look, "restarted by itself"},
    };
    for (const auto& a : advice) {
        Desk d;
        d.part(a.part, a.result);
        const auto words = d.muted();
        if (a.words) {
            // Wrapped lines, read as one.
            CHECK(words.find(a.words) != std::string::npos);
        } else {
            CHECK(words.empty());
        }
    }
    // A detail begins like a sentence, whatever it begins with.
    const struct {
        const char *detail, *line;
    } details[] = {{"at last", "At last."}, {"zone 4", "Zone 4."}, {"3 sent", "3 sent."},
                   {"USB", "USB."},         {"`x", "`x."},         {"{x", "{x."}};
    for (const auto& t : details) {
        Desk d;
        d.part(Part::bluetooth, Result::works, t.detail);
        CHECK(d.line(t.line) == 1);
    }
}

void every_edge() {
    // The overview: as many rows as parts and one more; the title of the first
    // tells whether the walk was just done.
    Desk d;
    for (const auto part : {Part::sound, Part::vibration, Part::clock})
        d.r.measured(part, Result::untried, "%s", "");
    d.pages.open(d.r);
    CHECK(d.pages.rows(d.peers) == 4 && d.says("Start the check"));
    CHECK(d.key(Key::character, 'x') && d.says("Start the check"));
    CHECK(d.key(Key::select) && d.pages.trying(Part::sound) && d.pages.rows(d.peers) == 3);
    CHECK(d.wishes(Wish::chime) && !d.wishes(Wish::shake) && !d.wishes(Wish::read_tag));
    d.draw();
    CHECK(d.p.anchor == 3 && Desk::plain(d.p.body[3]).find("> ") == 0);
    d.pages.cursor() = 1;
    d.draw();
    CHECK(d.p.anchor == 4);
    CHECK(d.key(Key::select) && d.wishes(Wish::shake) && !d.wishes(Wish::chime));
    CHECK(d.key(Key::select) && d.wishes(Wish::tell) && !d.wishes(Wish::tell));
    CHECK(d.says("Go through it again") && d.pages.cursor() == 0 && d.p.footer_size == 2);
    CHECK(d.key(Key::character, 'x') && d.says("Go through it again"));
    d.pages.cursor() = 2;  // the time, below the sound that failed: nothing to try there
    CHECK(d.key(Key::select) && !d.says("Try it now") && d.key(Key::select) &&
          d.says("The time is not known yet."));
    CHECK(d.key(Key::back) && d.pages.cursor() == 2 && d.says("Start the check"));

    // One part alone: its title has no count, and its page is where it ends.
    d.part(Part::vibration, Result::untried);
    CHECK(d.key(Key::select) && d.wishes(Wish::shake));
    d.draw();
    CHECK(Desk::plain(d.p.title).find(" of ") == std::string::npos);
    CHECK(d.key(Key::select) && d.says("It works.") && d.key(Key::back) && d.pages.cursor() == 1);

    // The wheel: each of the three by itself.
    const struct {
        std::vector<Key> keys;
        const char *result, *lit;
    } rolls[] = {{{}, "missing: up down press", ""},
                 {{Key::up}, "missing: down press", "up"},
                 {{Key::down}, "missing: up press", "down"},
                 {{Key::select}, "missing: up down", "press"}};
    for (const auto& roll : rolls) {
        Desk w;
        w.part(Part::roller, Result::untried);
        CHECK(w.key(Key::select) && w.pages.rolling() && w.pages.rows(w.peers) == 0);
        for (const auto k : roll.keys)
            CHECK(w.key(k));
        const auto at = w.line("press");  // the line with the three words
        const auto chips = w.line(" up ");
        REQUIRE(at != ui::Page::none && chips != ui::Page::none);
        const std::string raw = w.p.body[chips].text.data();
        for (const char* word : {"up", "down", "press"}) {
            const bool lit = std::string(roll.lit) == word;
            const std::string face = {lit ? ui::mk::ok : ui::mk::key, ' ',
                                      lit ? ui::ic::check : ui::ic::ring, ' '};
            CHECK(raw.find(face + word) != std::string::npos);
        }
        CHECK(w.key(Key::back) &&
              std::string(w.r.tried(Part::roller).detail.data()) == roll.result &&
              w.r.result(Part::roller) == Result::fails);
    }

    // The keys: nothing typed, stopped half way, wrong from the start, very wrong.
    const struct {
        const char* typed;
        Result result;
        const char* detail;
    } typings[] = {{"", Result::untried, ""},
                   {"Hi ", Result::look, "stopped before 1"},
                   {"x", Result::fails, "wanted H, got x"},
                   {"Hix", Result::fails, "wanted  , got x"}};
    for (const auto& t : typings) {
        Desk k;
        k.part(Part::keys, Result::untried);
        CHECK(k.key(Key::select) && k.pages.typing() && k.pages.rows(k.peers) == 0);
        CHECK(k.says("ALT+key"));
        for (const char* c = t.typed; *c; ++c)
            CHECK(k.key(Key::character, *c));
        CHECK(k.key(Key::select) && k.r.result(Part::keys) == t.result &&
              std::string(k.r.tried(Part::keys).detail.data()) == t.detail);
    }
    Desk many(meshable::contacts::deck_keys);
    many.part(Part::keys, Result::untried);
    CHECK(many.key(Key::select) && many.says("SYM with the key"));
    for (int i = 0; i < 300; ++i)
        CHECK(many.key(Key::character, 'z'));
    for (const char* c = CheckPages::sentence; *c; ++c)
        CHECK(many.key(Key::character, *c));
    CHECK(std::string(many.r.tried(Part::keys).detail.data()) == "all came, after 99 others");

    // Touch: how far beside still counts, and where the words stand.
    for (const auto& [x, y, right] :
         std::initializer_list<std::tuple<int, int, bool>>{{0, 0, true},
                                                           {64, 12, true},
                                                           {-64, -12, true},
                                                           {65, 0, false},
                                                           {-65, 0, false},
                                                           {0, 13, false},
                                                           {0, -13, false}}) {
        Desk t(meshable::contacts::deck_keys);
        t.part(Part::touch, Result::untried);
        t.pages.touched(0, 0, t.r);  // not yet
        CHECK(t.key(Key::select) && t.line("Tap here") == 3 && t.pages.target_column() == 8);
        t.pages.touched(x, y, t.r);
        CHECK(t.line("Tap here") == (right ? 9u : 3u) && t.says("That tap came") == !right);
        CHECK(t.pages.target_column() == (right ? 32u : 8u));
    }

    // The reader: off after exactly a minute; what it says at the wrong time is
    // passed over.
    Desk n;
    n.part(Part::tags, Result::untried);
    n.pages.tag(TagReader::Result::read, n.r);
    CHECK(n.key(Key::select) && n.wishes(Wish::read_tag) && n.pages.rows(n.peers) == 2);
    n.pages.tag(TagReader::Result::pending, n.r);
    CHECK(n.pages.trying(Part::tags) && n.r.result(Part::tags) == Result::untried);
    n.pages.service(n.now + CheckPages::tag_ms - 1);
    CHECK(!n.wishes(Wish::stop_tag));
    n.pages.service(n.now + CheckPages::tag_ms);
    CHECK(n.wishes(Wish::stop_tag));
    n.pages.service(n.now + 2 * CheckPages::tag_ms);
    CHECK(!n.wishes(Wish::stop_tag));
    CHECK(n.key(Key::back) && n.wishes(Wish::stop_tag) && !n.wishes(Wish::read_tag));

    // Who is asked, and an answer nobody waits for.
    Desk a;
    a.peers.name = {"Ann", "Ben"};
    a.peers.size = 2;
    a.part(Part::radio, Result::untried);
    CHECK(a.says("Try it now") && a.key(Key::select) && a.pages.rows(a.peers) == 3);
    a.pages.answered(true, nullptr, a.r);
    CHECK(a.pages.trying(Part::radio) && a.r.result(Part::radio) == Result::untried);
    a.pages.cursor() = 1;
    a.draw();
    CHECK(a.p.anchor == a.line("> BE Ben") && a.says("Nobody is near"));
    CHECK(a.key(Key::select) && a.pages.peer() == 1 && a.wishes(Wish::ask) &&
          a.pages.rows(a.peers) == 0 && a.says("Asking Ben over LoRa..."));
    CHECK(a.key(Key::select) && !a.wishes(Wish::ask));
    a.peers.size = 1;  // Ben was removed meanwhile
    CHECK(a.says("Asking them over LoRa..."));
    CHECK(a.key(Key::back) && !a.pages.trying(Part::radio));
    a.pages.answered(true, nullptr, a.r);
    CHECK(a.r.result(Part::radio) == Result::untried);
    a.peers.size = 2;
    a.part(Part::radio, Result::untried);
    CHECK(a.key(Key::select) && a.key(Key::select) && a.pages.peer() == 0);
    a.pages.answered(true, nullptr, a.r);
    CHECK(a.r.result(Part::radio) == Result::works &&
          std::string(a.r.tried(Part::radio).detail.data()) == "a contact answered");
    // Asked and left, the question is not put again behind the user's back.
    CHECK(a.key(Key::select) && a.key(Key::select));
    a.pages.leave();
    CHECK(!a.wishes(Wish::ask) && !a.pages.trying(Part::radio));
}

void deck_walk() {
    Deck k;
    auto& d = k.d;
    open_check(d);
    // LoRa has nobody to ask yet, so that step is left out.
    CHECK(d.choose("Start the check") && d.shows("Sound, 1 of 5"));
    CHECK(d.choose("No, nothing") && d.shows("Keyboard light, 2 of 5"));
    CHECK(d.choose("No, they stay") && d.shows("Trackball, 3 of 5") && d.shows("click"));
    readable(d, "the ball");
    d.app->set_rows(13);
    // readable() rolled it up and down; the click never comes.
    CHECK(d.app->trying(Part::roller));
    d.key(Key::back);
    CHECK(result(d, Part::roller) == Result::fails && tried(d, Part::roller) == "missing: press");
    CHECK(d.shows("Keys, 4 of 5"));
    readable(d, "the keys");
    d.app->set_rows(13);
    d.type("Hik");
    d.key(Key::erase);
    CHECK(d.shows("Hi_"));
    d.key(Key::select);
    CHECK(result(d, Part::keys) == Result::fails && tried(d, Part::keys) == "wanted  , got k");
    CHECK(d.shows("Touch screen, 5 of 5"));
    // Stopped in between: what was found stays, nothing goes on.
    d.key(Key::back);
    CHECK(d.shows("Go through it again") && d.shows("5 fail"));
    // The advice for each can be read on both devices.
    for (const char* part :
         {"LoRa radio", "Bluetooth", "Sound", "Keyboard light", "Keys", "Trackball", "Touch screen",
          "Memory card", "Saved contacts", "Time"}) {
        CHECK(d.choose(part));
        readable(d, part);
        d.app->set_rows(13);
        d.key(Key::back);
    }
}

void leaving() {
    Row r;
    r.all();
    TagReader tags;
    equip(r.a, &tags);
    r.run(30000);
    auto& a = r.a;
    const auto to = [&a](const char* part) {
        open_check(a);
        CHECK(a.choose(part) && a.choose("Try it now"));
    };
    // The reader is switched off by every way out.
    to("NFC tags");
    CHECK(tags.running);
    a.key(Key::back);
    r.run(20);
    CHECK(!tags.running && a.app->view() == View::check && !a.app->trying(Part::tags));
    to("NFC tags");
    a.app->hide();
    r.run(20);
    CHECK(!tags.running && !a.app->active());
    a.app->show();
    to("NFC tags");
    CHECK(tags.running && a.choose("I have no tag here"));
    r.run(20);
    CHECK(!tags.running && result(a, Part::tags) == Result::untried &&
          tried(a, Part::tags) == "no tag at hand");
    to("NFC tags");
    CHECK(a.choose("I hold one") && result(a, Part::tags) == Result::fails);
    // And by itself after a minute, while the question stays.
    to("NFC tags");
    r.run(meshable::contacts::CheckPages::tag_ms + 1000);
    CHECK(!tags.running && a.app->trying(Part::tags));
    const auto stopped = tags.stopped;
    r.run(5000);
    CHECK(tags.stopped == stopped);
    a.key(Key::back);
    // A tag of another kind answers and cannot be read: three times is enough.
    to("NFC tags");
    tags.say = {3, TagReader::Result::failed};
    r.run(200);
    CHECK(result(a, Part::tags) == Result::look && !tags.running);
    // No reader.
    tags.there = false;
    to("NFC tags");
    r.run(40);
    CHECK(result(a, Part::tags) == Result::fails && tried(a, Part::tags) == "no answer");
    CHECK(tags.idle_polls == 0);  // a reader without power is not asked

    // Somebody who is not there does not answer; asked and left, nothing hangs.
    home(a);
    CHECK(a.choose("My network and tags") && a.choose("People nearby") && a.choose("Ben"));
    r.b.mt_radio.in_range = false;
    to("LoRa radio");
    CHECK(a.choose("Ben"));
    r.run(120000);
    CHECK(tried(a, Part::radio) == "a contact did not answer" &&
          result(a, Part::radio) == Result::look && a.shows("Worth a look."));
    r.b.mt_radio.in_range = true;
    CHECK(a.choose("Try it now") && a.choose("Ben"));
    a.key(Key::back);
    r.run(60000);
    CHECK(tried(a, Part::radio) == "a contact did not answer" && a.app->view() == View::check);
    // The next question waits for the channel's sake and is then answered.
    CHECK(a.choose("LoRa radio") && a.choose("Try it now") && a.choose("Ben"));
    r.run(60000);
    CHECK(result(a, Part::radio) == Result::works);
    CHECK(a.choose("Try it now") && a.choose("Nobody is near"));
    CHECK(tried(a, Part::radio) == "nobody near" && result(a, Part::radio) == Result::works);
}

// Of several contacts the chosen one is asked, and nobody else.
void the_one_chosen() {
    Row r;
    r.ether.apart.clear();  // all three hear each other
    r.all();
    r.run(40000);
    auto& a = r.a;
    for (const char* who : {"Ben", "Cat"}) {
        home(a);
        CHECK(a.choose("My network and tags") && a.choose("People nearby") && a.choose(who));
    }
    open_check(a);
    CHECK(a.choose("LoRa radio") && a.choose("Try it now") && a.shows("Ben") && a.shows("Cat"));
    CHECK(a.choose("Cat") && a.shows("Asking Cat over LoRa..."));
    r.run(9000);
    CHECK(result(a, Part::radio) == Result::works && r.c.node.stats().traces_answered == 1 &&
          r.b.node.stats().traces_answered == 0);
    // The radio chip gives up while the question is out.
    r.run(31000);
    CHECK(a.choose("Try it now") && a.choose("Ben"));
    r.run(100);
    CHECK(a.app->trying(Part::radio));
    a.mt_radio.faulty = a.mt_radio.dead = true;
    r.run(1000);
    CHECK(!a.app->trying(Part::radio) && tried(a, Part::radio) == "a contact did not answer" &&
          a.app->view() == View::check);
}

void what_the_app_knows() {
    Row r;
    auto& a = r.a;
    const auto measured = [&a](Part part) {
        return std::string(a.check->report().measured(part).detail.data());
    };
    r.run(600);
    CHECK(result(a, Part::radio) == Result::off && result(a, Part::card) == Result::off &&
          result(a, Part::storage) == Result::works && result(a, Part::clock) == Result::untried &&
          result(a, Part::sound) == Result::none && result(a, Part::tags) == Result::none &&
          result(a, Part::battery) == Result::none && result(a, Part::touch) == Result::none);
    r.all();
    a.clock.restore({{-360, meshable::clocks::Summer::america}, true, false, false});
    CHECK(a.clock.set(meshable::clocks::Source::computer, 1798301040u, a.now));
    a.app->set_battery(12, false);
    r.run(2000);
    CHECK(result(a, Part::clock) == Result::works && measured(Part::clock) == "from your computer");
    CHECK(result(a, Part::battery) == Result::look && measured(Part::battery) == "12%");
    a.app->set_battery(60, true);
    a.app->set_sound(App::Sound::failed, 40);
    r.run(60000);
    CHECK(result(a, Part::battery) == Result::works &&
          measured(Part::battery) == "60%, on external power");
    CHECK(result(a, Part::sound) == Result::fails && result(a, Part::radio) == Result::works);
    a.app->pause_radio();
    a.store.fail_save = true;
    home(a);
    CHECK(a.choose("Turn Bluetooth"));
    r.run(1000);
    CHECK(result(a, Part::storage) == Result::fails);
    // The minute was over long ago: these went out one by one.
    CHECK(lines_of(a.log, "Check: Meshable") == 1 &&
          last_line(a.log, "Check: storage") == "Check: storage fails: nothing is being saved");

    // A radio that does not start, and MeshCore, where a person cannot be asked.
    Row q;
    q.a.mt_radio.dead = true;
    q.all();
    q.run(1000);
    CHECK(result(q.a, Part::radio) == Result::fails || result(q.a, Part::radio) == Result::untried);
    q.run(120000);
    CHECK(result(q.a, Part::radio) == Result::fails);
    q.b.provision(true);
    q.c.provision(true);
    q.run(60000);
    CHECK(q.b.core.running() && result(q.b, Part::radio) == Result::works);
    open_check(q.b);
    CHECK(q.b.choose("LoRa radio") && q.b.shows("It works.") && !q.b.shows("Try it now"));
}
}  // namespace

int main() {
    one_finding();
    when_it_is_told();
    usb_line();
    whole_walk_on_a_pager();
    touch();
    every_word();
    every_edge();
    deck_walk();
    leaving();
    the_one_chosen();
    what_the_app_knows();
    return meshable_test::summary("test_device_check");
}
