// A LoRa chip in trouble, seen from the owner's side (v0.1.250): it does not
// start, stops answering in the middle, or cannot send. Bluetooth and the
// screen go on, LoRa comes back by itself, and nothing is tried in a rush.
#include "check.hpp"
#include "phone_sim.hpp"

using namespace sim;

namespace {
// The chip that runs, by network.
AirRadio& chip(Phone& p, bool core) {
    return core ? p.mc_radio : p.mt_radio;
}
bool on_page(Phone& p, const char* text) {
    home(p);
    CHECK(p.choose("My network and tags"));
    p.app->set_rows(15);
    const bool yes = p.shows(text);
    home(p);
    return yes;
}

void rules() {
    using Starts = RadioStarts;
    Starts s;
    CHECK(s.may(0) && !s.failed() && !s.hopeless() && !s.troubles());
    s.started(true, 1000);
    // Three stops in a row: longer pauses, and an error from the third on.
    s.stopped(5000);
    CHECK(!s.failed() && !s.may(5999) && s.may(6000));
    s.started(true, 6000);
    s.stopped(6001);
    CHECK(!s.failed() && !s.may(11000) && s.may(11001));
    s.started(true, 11001);
    s.stopped(11002);
    CHECK(s.failed() && !s.may(41001) && s.may(41002));
    s.started(true, 41002);
    CHECK(!s.failed());  // it runs, so far
    s.stopped(41003);
    CHECK(s.failed() && !s.may(161002) && s.may(161003) && s.troubles() == 4);
    // Two good minutes, and it starts from the beginning.
    s.started(true, 200000);
    s.stopped(200000 + Starts::well_ms - 1);
    CHECK(s.failed());
    s.started(true, 500000);
    s.stopped(500000 + Starts::well_ms);
    CHECK(!s.failed() && s.may(500000 + Starts::well_ms + 1000));
    // Never started: four tries, then one every ten minutes (v0.1.251).
    Starts n;
    std::uint64_t now = 0;
    for (const auto pause : {30'000u, 120'000u, 600'000u}) {
        n.started(false, now);
        CHECK(n.failed() && !n.hopeless() && !n.may(now + pause - 1) && n.may(now + pause));
        now += pause;
    }
    n.started(false, now);
    CHECK(n.hopeless() && n.failed() && !n.may(now + 599'999) && n.may(now + 600'000));
    n.forgive();
    CHECK(n.may(0) && !n.failed() && !n.hopeless() && n.troubles() == 4);
    // One that started after all has all its tries again.
    n.started(false, 0);
    n.started(false, 30'000);
    n.started(true, 150'000);
    n.started(false, 200'000);
    CHECK(!n.hopeless() && n.may(230'000));
}

// The chip stops answering while it runs, and goes on doing so. Until
// v0.1.249 it was started again 50 times a second.
void stops_answering(bool core) {
    Row r;
    r.all();
    if (core)
        for (auto* p : {&r.a, &r.b, &r.c})
            use_meshcore(*p, "USA/Canada, no repeaters");
    r.run(30000);
    auto& a = r.a;
    auto& radio = chip(a, core);
    CHECK(a.app->lora_state() == App::Lora::on && !a.app->radio_troubles());
    // A short failure: back after a second, and a message waits for it.
    const auto starts = radio.starts;
    home(a);
    CHECK(a.choose(core ? "Ben" : "My network and tags"));
    if (!core) CHECK(a.choose("People nearby") && a.choose("Ben"));
    if (a.app->view() == App::View::contact) CHECK(a.choose("Message"));
    a.type("are you there");
    radio.faulty = true;
    a.key(Key::select);
    a.tick(20);
    a.tick(20);
    radio.faulty = false;
    CHECK(a.app->lora_state() == App::Lora::starting);
    CHECK(last(a)->status != Status::delivered && last(a)->status != Status::failed);
    r.run(900);
    CHECK(radio.starts == starts);
    r.run(200);
    CHECK(radio.starts == starts + 1 && a.app->lora_state() == App::Lora::on);
    r.run(60000);
    CHECK(reads(r.b, "are you there") && last(a)->status == Status::delivered);
    CHECK(a.app->radio_troubles() == 1);
    // For good: a few tries with growing pauses, and it is said.
    r.run(RadioStarts::well_ms);
    const auto then = radio.starts;
    radio.faulty = true;
    r.run(300000);
    CHECK(radio.starts - then >= 4 && radio.starts - then <= 5);
    CHECK(a.shows("LORA ERROR") || on_page(a, "LORA ERROR"));
    CHECK(on_page(a, "LoRa did not start or has stopped. It is"));
    CHECK(a.app->radio_troubles() == 1 + radio.starts - then + 1);
    // It answers again: LoRa is back without anybody doing anything.
    radio.faulty = false;
    r.run(130000);
    CHECK(a.app->lora_state() == App::Lora::on && on_page(a, "LORA ON at"));
}

// It does not start at all: tried again after longer and longer pauses, and at
// once when the owner asks for it.
void does_not_start(bool core) {
    Row r;
    r.all();
    if (core) use_meshcore(r.a, "USA/Canada (Recommended)");
    r.run(5000);
    auto& a = r.a;
    auto& radio = chip(a, core);
    radio.dead = true;
    home(a);
    CHECK(a.choose("My network and tags") && a.choose("Turn LoRa off"));
    r.run(100);
    const auto starts = radio.starts;
    CHECK(a.choose("Turn LoRa on"));
    r.run(100);
    CHECK(radio.starts == starts + 1 && a.app->lora_state() == App::Lora::failed);
    home(a);
    CHECK(a.shows("LoRa could not start with these"));
    r.run(29000);
    CHECK(radio.starts == starts + 1);
    r.run(2000);
    CHECK(radio.starts == starts + 2);
    CHECK(!a.shows("LoRa could not start"));  // said once
    for (int i = 0; i < 40; ++i)
        r.run(60000);
    // 30 s, 2 and 10 minutes, and every 10 from then on.
    CHECK(radio.starts == starts + 6);
    CHECK(on_page(a, "LoRa does not start. Check region and") &&
          on_page(a, "preset. It is tried again every 10"));
    // The owner does, and by now it works.
    radio.dead = false;
    CHECK(a.choose("My network and tags") && a.choose("Turn LoRa off") && a.choose("Turn LoRa on"));
    r.run(100);
    CHECK(a.app->lora_state() == App::Lora::on && radio.starts == starts + 7);
    CHECK(a.app->radio_troubles() == 6);
}

// Sending fails, or the channel is never free: the message waits and arrives
// once that is over.
void cannot_send(bool core) {
    Row r;
    r.all();
    if (core)
        for (auto* p : {&r.a, &r.b, &r.c})
            use_meshcore(*p, "USA/Canada (Recommended)");
    r.run(40000);
    auto& a = r.a;
    auto& radio = chip(a, core);
    const auto write = [&](const char* text) {
        home(a);
        CHECK(a.choose(core ? "Ben" : "My network and tags"));
        if (!core) CHECK(a.choose("People nearby") && a.choose("Ben"));
        if (a.app->view() == App::View::contact) CHECK(a.choose("Message"));
        a.type(text);
        a.key(Key::select);
    };
    radio.mute = true;
    write("first");
    r.run(20000);
    CHECK(!last(r.b) && a.app->lora_state() == App::Lora::on);
    CHECK(last(a)->status == Status::waiting || last(a)->status == Status::sending);
    radio.mute = false;
    r.run(120000);
    CHECK(reads(r.b, "first") && last(a)->status == Status::delivered);
    radio.taken = true;
    write("second");
    r.run(8000);
    CHECK(!reads(r.b, "second") && last(a)->status != Status::delivered);
    radio.taken = false;
    r.run(60000);
    CHECK(reads(r.b, "second") && last(a)->status == Status::delivered);
    CHECK(!a.app->radio_troubles());
}
}  // namespace

int main() {
    rules();
    for (const bool core : {false, true}) {
        stops_answering(core);
        does_not_start(core);
        cannot_send(core);
    }
    return meshable_test::summary("radio_trouble");
}
