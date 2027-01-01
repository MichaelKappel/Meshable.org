// Turning the device off (v0.1.267; owner: "Pager can not be turned off. I
// tied and it just turns back on."): the page, what is saved before, and what
// the chip is told. The charger's order is in test_stock_pager_power.cpp, the
// BOOT button on the real loop in test_idf_pager_runtime.cpp.
#include "../native-idf/main/idf_off.hpp"
#include "../native-idf/main/idf_portable.hpp"
#include "check.hpp"
#include "kept_card.hpp"
#include "meshable/hold_button.hpp"
#include "phone_sim.hpp"

using namespace sim;
using meshable::HoldButton;
namespace native_off = meshable::native_off;
using meshable::contacts::Off;
using View = App::View;
void stub_log(const char*, const char*, const char*) {}
extern "C" std::int64_t esp_timer_get_time() {
    return 0;
}

namespace {
void the_button() {
    using E = HoldButton::Event;
    HoldButton b;
    std::uint64_t now = 0;
    const auto run = [&](bool down, unsigned ms) {
        E said{};
        for (unsigned i = 0; i < ms; ++i)
            if (const auto e = b.feed(down, ++now); e != E::none) {
                CHECK(said == E::none);  // once
                said = e;
            }
        return said;
    };
    CHECK(run(true, 5000) == E::none && run(false, 100) == E::none);  // down from the start
    CHECK(run(true, 10) == E::none && run(false, 100) == E::none);    // a bounce
    CHECK(run(true, 300) == E::none && run(false, 100) == E::press);
    CHECK(run(true, 1999) == E::none && run(true, 5000) == E::hold && run(false, 100) == E::none);
    CHECK(run(true, 300) == E::none && run(false, 100) == E::press);
}

struct Two {
    Air air;
    Ether ether;
    Phone pager{air, ether, 0x10, Model::pager}, deck{air, ether, 0x20, Model::tdeck_plus};
    Two() {
        for (auto* p : {&pager, &deck}) {
            p->at_start = [](App& a) { a.offer_off(true); };
            p->provision(false);
        }
    }
};

void the_page() {
    Two t;
    for (auto* p : {&t.pager, &t.deck}) {
        auto& app = *p->app;
        const bool pager = p == &t.pager;
        REQUIRE(p->choose("Screen, power, buttons"));
        CHECK(app.view() == View::off && p->shows("> ") && p->shows("Screen off"));
        for (const char* words : {"RST", "1 s"})
            CHECK(p->shows(words));
        CHECK(p->shows("BOOT") == pager && p->shows("POWER") == pager &&
              p->shows("Switch on the side") != pager);
        readable(*p, "the page");
        app.set_rows(13);
        // The screen alone.
        CHECK(!app.take_dark() && p->choose("Screen off") && app.view() == View::list);
        CHECK(app.take_dark() && !app.take_dark() && app.leaving() == Off::nothing);
        // Not without a second answer, and back at every step.
        CHECK(p->choose("Screen, power, buttons") && p->choose("Turn off"));
        CHECK(p->shows("Turn off?") && p->shows("No messages arrive") &&
              p->shows(pager ? "POWER" : "trackball") && app.leaving() == Off::nothing);
        readable(*p, "the question");
        CHECK(p->choose("Leave it on") && p->shows("Start again"));
        CHECK(p->choose("Turn off"));
        p->key(Key::back);
        CHECK(app.view() == View::off && p->shows("Start again"));
        p->key(Key::back);
        CHECK(app.view() == View::list && app.leaving() == Off::nothing);
    }
    // On its cable it cannot be off; POWER would do nothing then.
    t.pager.app->set_battery(50, true);
    CHECK(t.pager.choose("Screen, power, buttons") && t.pager.choose("Turn off") &&
          t.pager.shows("cable is in") && t.pager.shows("BOOT") && !t.pager.shows("POWER"));
    home(t.pager);
    // From any page (the Pager's BOOT), and back to that page; also while it asks.
    CHECK(t.pager.choose("My network and tags") && t.pager.app->view() == View::network);
    t.pager.app->open_off();
    CHECK(t.pager.app->view() == View::off);
    t.pager.app->open_off();
    t.pager.key(Key::back);
    CHECK(t.pager.app->view() == View::network);
    // A host that cannot switch off does not say that it can.
    home(t.pager);
    t.pager.app->offer_off(false);
    CHECK(!t.pager.choose("Screen, power, buttons"));
    t.pager.app->open_off();
    CHECK(t.pager.app->view() == View::list);
}

void its_end() {
    for (const bool off : {true, false}) {
        Two t;
        auto& p = t.pager;
        run(p, t.deck, 20000);
        CHECK(p.node.running() && !p.app->left());
        CHECK(p.choose("Turn Bluetooth on"));
        run(p, t.deck, 200);
        p.app->open_off();
        if (off) CHECK(p.choose("Turn off") && p.choose("Turn off"));
        if (!off) CHECK(p.choose("Start again"));
        CHECK(p.app->leaving() == (off ? Off::off : Off::restart));
        CHECK(p.shows(off ? "Turning off" : "Starting again") && p.shows("Saving"));
        run(p, t.deck, 1000);
        CHECK(p.app->left() && !p.node.running() && p.app->power() == App::Power::off);
        // It stays so, whatever is pressed meanwhile.
        for (const auto k : {Key::back, Key::select, Key::up, Key::down})
            p.key(k);
        run(p, t.deck, 20000);
        CHECK(p.app->view() == View::off && !p.node.running() && p.app->left());
    }
}

// The host waits for the card, but not for ever.
void patience() {
    struct Slow {
        bool done{};
        unsigned hurried{};
        void hurry() { ++hurried; }
        bool settled() const { return done; }
    };
    Two t;
    auto& p = t.pager;
    Slow card;
    native_off::Leaving leaving;
    CHECK(leaving.step(*p.app, card, p.now) == Off::nothing && !card.hurried);
    p.app->open_off();
    CHECK(p.choose("Start again"));
    run(p, t.deck, 1000);
    const auto from = p.now;
    CHECK(leaving.step(*p.app, card, from) == Off::nothing && card.hurried == 1);
    CHECK(leaving.step(*p.app, card, from + 7999) == Off::nothing && card.hurried == 1);
    CHECK(leaving.step(*p.app, card, from + 8000) == Off::restart);
    card.done = true;
    native_off::Leaving quick;
    CHECK(quick.step(*p.app, card, from) == Off::restart);
}

// What was said and learned a moment ago is on the card when the device goes.
void onto_the_card() {
    Air air;
    FakeLink link{air, 0x10};
    MemoryStore own;
    CardFiles card;
    CardSlot slot{own};
    slot.insert(card);
    App app{link, slot.ids, Model::pager, Version{0, 1, 267}, pager_keys};
    app.offer_off(true);
    app.show();
    std::uint64_t now = 1000;
    for (int i = 0; i < 3; ++i) {
        slot.step();
        app.service(now += 20);
    }
    slot.step();
    app.open_off();
    app.input(Key::down, 0, now);
    app.input(Key::select, 0, now);
    app.input(Key::select, 0, now);
    REQUIRE(app.leaving() == Off::off);
    CHECK(slot.ids.save(app.state()) && slot.ids.writing());
    app.service(now += 20);
    CHECK(!app.left());
    slot.step();
    CHECK(app.left() && !slot.ids.writing());
}

void the_chip() {
    using namespace sdk_gpio_stub;
    levels.fill(1);
    sdk_sleep_stub::reset();
    sdk_system_stub::restarts = 0;
    // An ordinary start passes at once.
    for (const auto r : {ESP_RST_POWERON, ESP_RST_SW, ESP_RST_PANIC}) {
        sdk_system_stub::reason = r;
        CHECK(native_off::turned_on({42, 46}));
    }
    // The press that chose it has to end first, or it would wake the chip.
    static unsigned looks;
    looks = 0;
    levels[0] = 0;
    on_read = [](int) { levels[0] = ++looks > 20; };
    native_off::end(Off::off, {42, 46}, true);
    on_read = nullptr;
    CHECK(looks == 21 && sdk_sleep_stub::sleeps == 1 && sdk_system_stub::restarts == 0);
    CHECK(sdk_sleep_stub::wake_pin == 0 && sdk_sleep_stub::wake_level == 0 &&
          sdk_sleep_stub::timer_us == 30000000);
    CHECK(!levels[42] && !levels[46] && held[42] && held[46] && held_in_sleep);
    // The half-minute look, and a press in a pocket: it stays off and dark.
    sdk_system_stub::reason = ESP_RST_DEEPSLEEP;
    sdk_sleep_stub::cause = ESP_SLEEP_WAKEUP_TIMER;
    levels[0] = 0;
    CHECK(!native_off::turned_on({42, 46}) && held[42]);
    sdk_sleep_stub::cause = ESP_SLEEP_WAKEUP_EXT0;
    looks = 0;
    on_read = [](int) { levels[0] = ++looks > 10; };
    CHECK(!native_off::turned_on({42, 46}) && held[42] && held_in_sleep);
    on_read = nullptr;
    levels[0] = 0;  // held
    CHECK(native_off::turned_on({42, 46}) && !held[42] && !held[46] && !held_in_sleep);
    // A device without that charger has nothing to look after.
    levels[0] = 1;
    sdk_sleep_stub::reset();
    native_off::rest({42, 10}, false);
    CHECK(sdk_sleep_stub::sleeps == 1 && !sdk_sleep_stub::timer_us && !levels[10] && held[10]);
    native_off::end(Off::restart, {42}, false);
    CHECK(sdk_system_stub::restarts == 1);
}
}  // namespace

int main() {
    the_button();
    the_page();
    its_end();
    patience();
    onto_the_card();
    the_chip();
    return meshable_test::summary("turning_off");
}
