// Passing messages on, seen from the owner's side (v0.1.248): whole simulated
// devices as they come out of setup, in a row so that the first and the last
// only meet through the one between them. Also: that everything on a page can
// be read on the Pager's eight rows.
#include "check.hpp"
#include "phone_sim.hpp"
#include <string>

using namespace sim;
namespace ui = meshable::ui;

namespace {
// Out of the box, a device in between carries messages for the others, and
// says so. Its owner can turn that off.
void meshtastic_row() {
    Row r;
    r.all();
    r.run(40000);  // everyone's announcement
    everyone(r.a, "anybody there");
    r.run(1000);
    CHECK(last(r.a)->status == Status::sent && !last(r.a)->passed_on);
    r.run(9000);
    CHECK(reads(r.b, "Ann: anybody there") && reads(r.c, "Ann: anybody there"));
    CHECK(last(r.a)->passed_on && r.a.shows_with("anybody there", ui::ic::link));
    CHECK(r.b.node.stats().relayed > 0 && r.b.node.config().user.role == 0);
    home(r.b);
    CHECK(r.b.choose("My network and tags"));
    char line[40];
    fit(line, sizeof line, "Passed on for others: %u",
        static_cast<unsigned>(r.b.node.stats().relayed));
    CHECK(r.b.shows(line) && r.b.shows("Help relay messages") && r.b.shows("ON"));

    // A private message to someone two hops away, whose key came the same way.
    home(r.a);
    CHECK(r.a.choose("My network and tags") && r.a.choose("People nearby") && r.a.choose("Cat") &&
          r.a.choose("Message"));
    CHECK(r.a.app->view() == App::View::chat);
    r.a.type("only for you");
    r.a.key(Key::select);
    bool on_its_way = false;
    for (int i = 0; i < 1500 && last(r.a)->status != Status::delivered; ++i) {
        r.run(20);
        on_its_way = on_its_way || (r.a.shows("Another device is passing it on.") &&
                                    r.a.shows_with("only for you", ui::ic::link));
    }
    CHECK(last(r.a)->status == Status::delivered && last(r.a)->proven && on_its_way);
    CHECK(!r.a.shows("Another device is passing it on."));
    CHECK(reads(r.c, "only for you") && !reads(r.b, "only for you"));

    // Turned off, it is kept across a restart, and the two are apart.
    CHECK(r.b.choose("Help relay messages") && r.b.shows("Relaying off: only your own") &&
          r.b.shows("OFF") && !r.b.shows("Passed on for others"));
    r.b.boot();
    r.run(40000);
    CHECK(!r.b.app->state().relay && r.b.node.config().user.role == 1);
    everyone(r.a, "still there?");
    r.run(45000);
    // Ben's restarted device has not heard her name again yet.
    CHECK(last(r.b) && last(r.b)->text.view().find(": still there?") != std::string_view::npos);
    CHECK(reads(r.c, "only for you"));  // nothing since
    CHECK(last(r.a)->status == Status::sent && !last(r.a)->passed_on);
}

// With a nearly empty battery others have to wait; the owner does not.
void low_battery() {
    Row r;
    r.all();
    r.run(40000);
    auto& app = *r.b.app;
    CHECK(r.b.choose("My network and tags") && r.b.shows("Passed on for others"));
    app.set_battery(15, false);
    CHECK(!app.battery_low());
    app.set_battery(14, true);
    CHECK(!app.battery_low());
    app.set_battery(14, false);
    CHECK(app.battery_low() && r.b.shows("Battery low: relaying rests.") && r.b.shows("ON"));
    r.run(100);
    everyone(r.a, "one");
    r.run(30000);
    CHECK(reads(r.b, "Ann: one") && !reads(r.c, "Ann: one") && r.b.node.running());
    CHECK(r.b.node.config().user.role == 0);  // still a relay to others, only resting
    everyone(r.b, "mine");
    r.run(5000);
    CHECK(reads(r.c, "Ben: mine"));
    app.set_battery(19, false);
    CHECK(app.battery_low());
    app.set_battery(20, false);
    CHECK(!app.battery_low());
    r.run(100);
    everyone(r.a, "two");
    r.run(10000);
    CHECK(reads(r.c, "Ann: two"));
    app.set_battery(5, false);
    app.set_battery(5, true);  // charging
    CHECK(!app.battery_low());
}

// MeshCore: repeaters do it, except on the frequency for groups without one.
void meshcore_row() {
    Row r;
    r.all();
    for (auto* p : {&r.a, &r.b, &r.c})
        use_meshcore(*p, "USA/Canada (Recommended)");
    r.run(60000);
    CHECK(r.b.choose("My network and tags") && r.b.shows("Repeaters pass messages on here.") &&
          !r.b.shows("Help relay messages"));
    home(r.a);
    CHECK(!r.a.shows("Cat") && r.a.shows("Ben") && r.b.core.stats().relayed == 0);
    for (auto* p : {&r.a, &r.b, &r.c})
        use_meshcore(*p, "USA/Canada, no repeaters");
    r.run(60000);
    CHECK(r.a.core.params().frequency_hz == 918000000u);
    CHECK(r.b.choose("My network and tags") && r.b.shows("Passed on for others") &&
          r.b.shows("Help relay messages") && r.b.core.stats().relayed > 0);
    home(r.a);
    REQUIRE(r.a.choose("Cat"));
    CHECK(r.a.choose("Message") || r.a.choose("Chat") || r.a.app->view() == App::View::chat);
    r.a.type("over Ben");
    r.a.key(Key::select);
    r.run(15000);
    CHECK(reads(r.c, "over Ben") && last(r.a)->status == Status::delivered);
    r.a.key(Key::back);
    if (r.a.app->view() == App::View::list) CHECK(r.a.choose("Cat"));
    CHECK(r.a.app->view() == App::View::contact && r.a.shows("Route: over 1 other device"));
    // Off, and they are apart again. The route is forgotten on the last try.
    CHECK(r.b.choose("Help relay messages"));
    r.run(100);
    CHECK(!r.b.core.relaying());
    const auto before = r.b.core.stats().relayed;
    home(r.a);
    CHECK(r.a.choose("MeshCore Public") || r.a.choose("Public"));
    r.a.type("hello");
    r.a.key(Key::select);
    r.run(10000);
    CHECK(reads(r.b, "Ann: hello") && !reads(r.c, "Ann: hello"));
    CHECK(r.b.core.stats().relayed == before && !last(r.a)->passed_on);
    CHECK(r.b.choose("Help relay messages"));
    r.a.type("hello again");
    r.a.key(Key::select);
    r.run(10000);
    CHECK(reads(r.c, "Ann: hello again") && last(r.a)->passed_on);
}

// Unsent words stay with the chat they were typed in.
void drafts_stay() {
    Row r;
    r.all();
    r.run(40000);
    auto& p = r.a;
    const auto open = [&](const char* who) {
        home(p);
        CHECK(p.choose(who));
        if (p.app->view() == App::View::contact) CHECK(p.choose("Message"));
        CHECK(p.app->view() == App::View::chat);
    };
    CHECK(p.choose("My network and tags") && p.choose("People nearby") && p.choose("Ben") &&
          p.choose("Message"));
    p.type("our secret");
    CHECK(p.shows("> our secret"));
    open("LongFast");
    CHECK(p.app->draft().empty() && !p.shows("our secret"));
    p.key(Key::select);  // nothing to send
    CHECK(p.app->chat().size() == 0);
    open("Ben");
    CHECK(p.app->draft().view() == "our secret");
    open("LongFast");
    p.type("hi all");
    open("Ben");
    CHECK(p.app->draft().view() == "our secret");
    open("LongFast");
    CHECK(p.app->draft().view() == "hi all");
    p.key(Key::select);
    CHECK(p.app->chat().size() == 1 && reads(p, "hi all") && p.app->draft().empty());
    open("Ben");
    CHECK(p.app->draft().view() == "our secret");
    // Gone with the contact.
    p.key(Key::back);
    CHECK(p.choose("Remove contact"));
    p.key(Key::character, 'y');
    CHECK(p.app->draft().empty() && p.app->view() == App::View::list);
}

// Every line of a page can be brought into view on eight rows, by going on
// past the last choice, and no choice is made that is out of sight.
void pages_can_be_read() {
    Row r;
    r.all();
    r.run(40000);
    auto& p = r.a;
    p.app->set_rows(8);
    const auto check = [&](const char* where) { sim::readable(p, where); };
    check("contacts");
    CHECK(p.choose("My network and tags"));
    check("network");
    CHECK(p.choose("Region and radio settings"));
    check("settings");
    home(p);
    CHECK(p.choose("My network and tags") && p.choose("People nearby") && p.choose("Ben"));
    p.type("hi");
    p.key(Key::select);
    r.run(3000);
    home(p);
    p.app->set_rows(8);
    REQUIRE(p.choose("Ben"));
    if (p.app->view() == App::View::chat) p.key(Key::back);
    check("contact");

    // A choice out of sight is shown first and made with the next press.
    const auto on_screen = [&](const char* text) {  // as laid out for this device
        ui::Screen s{};
        p.app->draw(s);
        for (std::size_t i = 0; i < s.count; ++i) {
            char t[ui::line_bytes + 1];
            ui::plain(s.rows[i].text.data(), t, sizeof t);
            if (std::strstr(t, text)) return true;
        }
        return false;
    };
    home(p);
    CHECK(p.choose("My network and tags"));
    p.app->set_rows(6);
    for (int i = 0; i < 40; ++i)
        p.key(Key::down);
    CHECK(!on_screen("People nearby") && on_screen("Your Meshtastic ID"));
    p.key(Key::select);
    CHECK(p.app->view() == App::View::network && on_screen("> People nearby"));
    p.key(Key::select);
    CHECK(p.app->view() == App::View::nearby);
    // What just happened is said where it is seen, whichever choice it was.
    p.key(Key::back);
    p.app->set_rows(8);
    CHECK(p.choose("Help relay messages") && on_screen("> ") && on_screen("OFF") &&
          on_screen("Relaying off: only your own messages"));
}
// Someone out of reach is not called again and again, since every try goes
// through the whole mesh; when they announce themselves, what waits goes at
// once (v0.1.251).
void somebody_comes_back(bool core) {
    Row r;
    r.all();
    if (core)
        for (auto* p : {&r.a, &r.b, &r.c})
            use_meshcore(*p, "USA/Canada, no repeaters");
    r.run(60000);
    const auto sent = [&] { return core ? r.a.core.stats().sent : r.a.node.stats().sent; };
    r.b.mt_radio.in_range = r.b.mc_radio.in_range = false;
    CHECK(r.a.choose("My network and tags") && r.a.choose("People nearby") && r.a.choose("Ben") &&
          r.a.choose("Message"));
    const auto before = sent();
    r.a.type("where are you");
    r.a.key(Key::select);
    r.run(8 * 60000);
    CHECK(last(r.a)->status == Status::waiting);
    // 20 s, 1, 2 and 4 minutes: five times three packets at most, and those
    // the device sends of itself.
    CHECK(sent() - before >= 9 && sent() - before <= 18);
    r.b.mt_radio.in_range = r.b.mc_radio.in_range = true;
    r.run(5000);
    CHECK(!reads(r.b, "where are you"));
    home(r.b);
    CHECK(r.b.choose("My network and tags") && r.b.choose("People nearby") &&
          r.b.choose("Announce me now"));
    r.run(8000);
    CHECK(reads(r.b, "where are you") && last(r.a)->status == Status::delivered);
}
}  // namespace

int main() {
    somebody_comes_back(false);
    somebody_comes_back(true);
    meshtastic_row();
    low_battery();
    meshcore_row();
    drafts_stay();
    pages_can_be_read();
    return meshable_test::summary("passing_on_devices");
}
