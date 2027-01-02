// Renders real Meshable contacts-app screens to PNG on the Pager (legible
// tier) and the T-Deck Plus, with the shipped renderer and theme. Host-only
// design tool: simulated Bluetooth (tests/contacts_sim.hpp), a simulated
// LoRa air and a simulated NFC tag. Usage: meshable_ui_gallery OUT_DIR [scale]
#include "contacts_sim.hpp"
#include "app/home_page.hpp"
#include "app/shell_page.hpp"
#include "display/raster.hpp"
#include "map_card.hpp"
#include "net_sim.hpp"
#include "meshable/contacts/check_service.hpp"
#include "meshable/ui/render.hpp"
#include "meshable/version.hpp"
#include "png.hpp"
#include "street_service.hpp"
#include "walker.hpp"
#include "town_map.hpp"
#include "tracker_sim.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using namespace meshable;
using namespace meshable::contacts;

namespace {
std::string out_dir;
unsigned scale = 2;
std::vector<std::string> written;

struct LoraAir;
struct Radio final : mesh::LoRaRadio {
    LoraAir* air{};
    mesh::meshtastic::LoRaParams p{};
    bool on{};
    std::vector<Frame> inbox;
    bool configure(const mesh::meshtastic::LoRaParams& params) noexcept override {
        p = params;
        on = true;
        return true;
    }
    bool transmit(const std::uint8_t* d, std::size_t n) noexcept override;
    bool channel_busy() noexcept override { return false; }
    Event poll(Frame& out) noexcept override {
        if (pending_done) {
            pending_done = false;
            return Event::tx_done;
        }
        if (inbox.empty()) return Event::none;
        out = inbox.front();
        inbox.erase(inbox.begin());
        return Event::received;
    }
    void sleep() noexcept override { on = false; }
    std::int8_t max_power_dbm(bool) const noexcept override { return 22; }
    bool pending_done{};
};
struct LoraAir {
    std::vector<Radio*> radios;
    // Who hears whom, and how well (dB); empty: everyone, at 8 dB.
    struct Link {
        std::size_t from, to;
        int snr;
    };
    std::vector<Link> links;
    int heard(const Radio* from, const Radio* to) const {
        if (links.empty()) return 8;
        for (const auto& l : links)
            if (radios[l.from] == from && radios[l.to] == to) return l.snr;
        return -128;
    }
};
bool Radio::transmit(const std::uint8_t* d, std::size_t n) noexcept {
    if (!on) return false;
    pending_done = true;
    for (auto* r : air->radios)
        if (r != this && r->on && r->p.frequency_hz == p.frequency_hz && air->heard(this, r) > -128) {
            Frame f{};
            std::memcpy(f.data.data(), d, n);
            f.size = n;
            f.rssi_dbm = -72;
            f.snr_db = static_cast<std::int8_t>(air->heard(this, r));
            r->inbox.push_back(f);
        }
    return true;
}
struct Tag final : Nfc {
    bool start_read() noexcept override { return true; }
    bool start_write(const std::uint8_t*, std::size_t) noexcept override { return true; }
    Result poll(std::uint8_t*, std::size_t, std::size_t&) noexcept override { return Result::pending; }
    void stop() noexcept override {}
};

struct Dev {
    sim::Device d;
    Radio radio;
    mesh::Node node{radio};
    Tag tag;
    clocks::Clock clock;
    contacts::CheckService check;
    Model model;
    // A card with the map of an invented town, and what the satellites say.
    map::Viewer maps;
    sim::MapCard card;
    std::optional<clocks::Fix> sky;
    // Where its owner walks (v0.1.260).
    std::unique_ptr<places::Way> way = std::make_unique<places::Way>();
    std::unique_ptr<places::WayKeeper> ways = std::make_unique<places::WayKeeper>();
    Dev(sim::Air& air, LoraAir& lair, std::uint8_t last, Model m, KeyLabels keys)
        : d(air, last, m, keys), check(d.app, m == Model::pager ? "T-LoRa Pager" : "T-Deck Plus", ""), model(m) {
        radio.air = &lair;
        lair.radios.push_back(&radio);
        d.app.attach_lora(&node);
        if (m == Model::pager) d.app.attach_nfc(&tag);  // the T-Deck Plus has no reader
        d.app.set_first_run_setup(true);
        // v0.1.253: the clock is set, the morning of 26 December 2026 in Chicago;
        // 12 hours on the Pager, 24 on the T-Deck Plus.
        clock.set(clocks::Source::computer, 1798301040u, d.now);
        clock.restore({{-360, clocks::Summer::america}, true, false, m == Model::tdeck_plus});
        d.app.attach_clock(&clock);
        d.app.attach_places(&maps);
        d.app.offer_off(true);
        static const auto streets = town::streets(16);  // drawn by the device (v0.1.259)
        card.files["MESHABLE/MAPS/Ferrybank.pmtiles"] = streets;
        maps.light(m == Model::tdeck_plus);
        maps.card_in();
        ways->attach(way.get());
        ways->card_in();
        d.app.attach_ways(ways.get());
        // The rows each device adds to the list (v0.1.246: Sound).
        d.app.set_extra(m == Model::pager ? "Device tools" : "Notes (RAM only)");
        d.app.set_sound(App::Sound::ready, 60);
        if (m == Model::pager)
            d.app.set_vibration(App::Toggle::on);
        else
            d.app.set_key_light(App::KeyLight::on);
    }
    void key(Key k, char c = 0) { d.key(k, c); }
    void type(const char* s) { d.type(s); }
    void tick(std::uint64_t ms = 10) {
        if (sky && d.app.finder().wanted(d.now)) d.app.finder().take(*sky, d.now);
        d.tick(ms);
        while (maps.take()) {
            maps.work(card);
            maps.done();
        }
        if (ways->take(d.now)) {
            ways->work(card);
            ways->done();
        }
        check.step(
            d.now,
            [this](checks::Report& r) {
                using checks::Part;
                using checks::Result;
                r.measured(Part::memory, Result::works, "at least 88800 and 5120 bytes free");
                r.measured(Part::start, Result::works, "power on or RST button");
                if (model == Model::pager) {
                    r.measured(Part::light, Result::untried, "%s", "");
                    return;
                }
                r.measured(Part::touch, Result::untried, "the panel answers");
                r.measured(Part::gps, Result::works, "the receiver answers");
            },
            [](const char*) {});
    }
};

// v0.1.232: the same device with MeshCore on its radio.
struct CoreDev : Dev {
    mesh::CoreNode core{radio};
    CoreDev(sim::Air& air, LoraAir& lair, std::uint8_t last, Model m, KeyLabels keys) : Dev(air, lair, last, m, keys) {
        d.app.attach_meshcore(&core);
    }
};

// Paints the app screen the way each device's runtime composes it.
void shot(const Dev& dev, const char* name) {
    const bool pager = dev.model == Model::pager;
    const ui::Tier& tier = pager ? ui::pager_legible : ui::deck;
    auto& app = const_cast<App&>(dev.d.app);
    app.set_rows(pager ? ui::pager_legible.rows : 13);
    ui::Screen s{};
    app.draw(s);
    std::vector<ui::Line> rows(s.rows.begin(), s.rows.begin() + static_cast<long>(s.count));
    char time[12]{}, right[24]{};
    app.clock_text(time, sizeof time);
    if (pager) {
        ui::title_band(rows[0], rows[0].role, time, "87% ");
    } else {
        char chips[ui::line_bytes + 1]{};
        app.status_line(chips, sizeof chips);
        std::snprintf(right, sizeof right, "%s ", time);
        ui::Line l{};
        ui::spread(l, ui::Role::muted, chips, right);
        rows.push_back(l);
        rows.push_back(ui::Line{});
    }
    std::vector<ui::Pixel> fb(std::size_t{tier.width} * tier.height, ui::night.surface);
    for (std::size_t r = 0; r < rows.size() && r < tier.rows; ++r)
        ui::render_row(tier, ui::night, std::string_view(rows[r].text.data()), rows[r].role, 0, tier.cell_h,
                       fb.data() + r * tier.cell_h * tier.width, s.tone, app.picture());
    const std::string file = out_dir + "/" + (pager ? "pager-" : "deck-") + name + ".png";
    gallery::write_png(file, fb.data(), tier.width, tier.height, scale);
    written.push_back(file);
    std::cout << "== " << file << "\n";
    for (const auto& r : rows) {
        char plain[ui::line_bytes + 1];
        ui::plain(r.text.data(), plain, sizeof plain);
        std::cout << "  |" << plain << "|\n";
    }
}

// Time passes alike for all of them, in steps of `ms`: passing<200>(a, b)(seconds).
template <int ms, class... D>
auto passing(D&... devices) {
    return [&](int seconds) {
        for (int i = 0; i < seconds * 1000 / ms; ++i) (devices.tick(ms), ...);
    };
}
// To the first page, from wherever it is.
void home(Dev& x) {
    for (int i = 0; i < 12; ++i) x.key(Key::back);
    x.d.app.show();
    x.tick();
}
// Makes somebody who was heard a contact.
bool meet(Dev& x, const char* who) {
    home(x);
    const bool found = x.d.choose("My network") && x.d.choose("People nearby") && x.d.choose(who);
    home(x);
    return found;
}
clocks::Fix seen_at(double lat, double lon) {
    clocks::Fix f{};
    f.at = {static_cast<std::int32_t>(lat * 1e7), static_cast<std::int32_t>(lon * 1e7)};
    f.about_m = 8;
    f.height_m = 312;
    f.satellites = 9;
    return f;
}

void setup(Dev& x, const char* name, bool shots) {
    x.d.app.show();
    x.tick();
    if (shots) shot(x, "01-welcome");
    x.key(Key::select);
    x.type(name);
    if (shots) shot(x, "02-name");
    x.key(Key::select);
    x.key(Key::down);  // United States
    if (shots) shot(x, "03-region");
    x.key(Key::select);
    if (shots) shot(x, "04-ready");
    x.key(Key::select);
    x.tick();
}

void pair_both(Dev& a, Dev& b, bool shots) {
    a.d.app.show();
    b.d.app.show();
    a.tick();
    b.tick();
    a.key(Key::character, 'p');
    b.key(Key::character, 'p');
    for (int i = 0; i < 6; ++i) {
        a.tick();
        b.tick();
    }
    a.tick(App::settle_ms);
    b.tick();
    a.tick();
    if (shots) shot(a, "07-pair-code");
    if (a.d.app.stage() == App::Stage::code) a.key(Key::select);
    b.tick();
    if (b.d.app.stage() == App::Stage::code) b.key(Key::character, 'y');
    for (int i = 0; i < 4; ++i) {
        a.tick();
        b.tick();
    }
}

void tour(Model model, KeyLabels keys) {
    sim::Air air;
    LoraAir lair;
    Dev a(air, lair, 0x10, model, keys), b(air, lair, 0x20, model, keys);
    setup(a, "Sam", true);
    setup(b, "Alex", false);
    for (int i = 0; i < 20; ++i) {
        a.tick(1000);
        b.tick(1000);
    }
    shot(a, "05-home");
    a.key(Key::character, 'p');
    a.tick();
    shot(a, "06-pairing");
    a.key(Key::back);
    pair_both(a, b, true);
    shot(a, "08-paired");
    a.key(Key::select);
    a.tick();
    shot(a, "09-contact");
    // Conversation: Alex writes first, Sam answers.
    b.d.choose("Sam");
    for (int i = 0; i < 3 && b.d.app.view() != App::View::chat; ++i) b.key(Key::select);
    b.type("Are you at the trailhead yet?");
    b.key(Key::select);
    for (int i = 0; i < 40; ++i) {
        a.tick(100);
        b.tick(100);
    }
    a.d.app.hide();
    a.d.app.show();
    a.tick();
    shot(a, "10-home-unread");
    for (int i = 0; i < 12; ++i) a.key(Key::down);
    a.key(Key::up);  // vibration or the keyboard light comes last
    shot(a, "22-sound");
    for (int i = 0; i < 12; ++i) a.key(Key::up);
    a.d.choose("Alex");
    for (int i = 0; i < 3 && a.d.app.view() != App::View::chat; ++i) a.key(Key::select);
    a.type("Five minutes out. Parking now.");
    a.key(Key::select);
    for (int i = 0; i < 5; ++i) {
        a.tick(100);
        b.tick(100);
    }
    b.type("Great, I have the map");
    b.key(Key::select);
    for (int i = 0; i < 5; ++i) {
        a.tick(100);
        b.tick(100);
    }
    a.type("See you soon");
    shot(a, "11-chat");
    home(a);
    if (a.d.choose("My network")) {
        a.tick();
        shot(a, "12-network");
        for (int i = 0; i < 9; ++i) a.key(Key::down);
        shot(a, "12-network-end");
        for (int i = 0; i < 9; ++i) a.key(Key::up);
        if (a.d.choose("Make")) {
            a.tick();
            shot(a, "13-tag");
        }
    }
    for (int i = 0; i < 12; ++i) a.key(Key::back);
    a.d.app.show();
    if (a.d.choose("My network") && a.d.choose("Region and radio")) {
        a.tick();
        shot(a, "14-settings");
        a.d.store.looks_like_a_card = true;
        for (int i = 0; i < 5; ++i) a.key(Key::down);
        for (int i = 0; i < 40; ++i) a.tick(200);  // the notes of the change pass
        a.key(Key::up);
        a.key(Key::down);
        shot(a, "46-kept");
        a.d.store.looks_like_a_card = false;
        a.tick();
        if (a.d.choose("Delete all messages")) shot(a, "47-delete-all");
    }
    for (int i = 0; i < 12; ++i) a.key(Key::back);
    a.d.app.show();
    if (a.d.choose("Alex")) {
        for (int i = 0; i < 12; ++i) a.key(Key::down);
        shot(a, "48-contact-end");
        if (a.d.choose("Delete messages")) {
            a.key(Key::down);
            shot(a, "49-delete");
        }
    }
    for (int i = 0; i < 12; ++i) a.key(Key::back);
    a.d.app.show();
    if (a.d.choose("LongFast")) {
        a.type("Anyone near the north lot?");
        a.key(Key::select);
        for (int i = 0; i < 100; ++i) {  // until Alex's device has passed it on
            a.tick(100);
            b.tick(100);
        }
        a.tick();
        shot(a, "15-channel");
    }
}

// v0.1.247: Sam starts a private network with tamper protection and invites
// Alex, who joins from the chat.
void private_tour(Model model, KeyLabels keys) {
    sim::Air air;
    LoraAir lair;
    Dev a(air, lair, 0x50, model, keys), b(air, lair, 0x60, model, keys);
    const auto run = passing<200>(a, b);
    setup(a, "Sam", false);
    setup(b, "Alex", false);
    pair_both(a, b, false);
    home(a);
    home(b);
    if (a.d.choose("My network") && a.d.choose("Start a private")) {
        a.key(Key::down);
        shot(a, "23-private");
        a.key(Key::select);
        shot(a, "24-private-made");
    }
    home(a);
    if (a.d.choose("AL Alex") && a.d.choose("Invite")) {
        a.key(Key::up);
        shot(a, "25-invite");
        a.key(Key::select);
        run(1);
        shot(a, "26-invited");
    }
    if (b.d.choose("SA Sam") && b.d.choose("Message")) {
        shot(b, "27-invitation");
        b.key(Key::select);
        shot(b, "28-join");
        b.key(Key::select);
        run(2);
    }
    home(b);
    if (b.d.choose("Sam")) {
        b.type("I am in");
        b.key(Key::select);
        run(3);
    }
    home(a);
    if (a.d.choose("Sam")) {
        a.type("Welcome");
        a.key(Key::select);
        run(3);
        shot(a, "29-private-chat");
    }
    home(a);
    if (a.d.choose("My network") && a.d.choose("Go back")) shot(a, "30-leave");
}

// v0.1.253: what the device says about the time, and messages of several days.
void time_tour(Model model, KeyLabels keys) {
    sim::Air air;
    LoraAir lair;
    Dev a(air, lair, 0x90, model, keys), b(air, lair, 0x91, model, keys);
    const auto wait = [&](int minutes) {
        for (int i = 0; i < minutes; ++i) {
            a.tick(60000);
            b.tick(60000);
        }
    };
    const auto say = [&](Dev& from, const char* to, const char* text) {
        for (int i = 0; i < 8 && from.d.app.view() != App::View::list; ++i) from.key(Key::back);
        from.d.app.show();
        from.tick();
        if (!from.d.choose(to) || !from.d.choose("Message")) return;
        from.type(text);
        from.key(Key::select);
        for (int i = 0; i < 5; ++i) {
            a.tick(100);
            b.tick(100);
        }
    };
    setup(a, "Sam", false);
    setup(b, "Alex", false);
    pair_both(a, b, false);
    say(b, "Sam", "Trail is open again");
    wait(3);
    say(a, "Alex", "Good. Tomorrow at nine?");
    wait(22 * 60 + 40);
    say(b, "Sam", "On my way");
    say(a, "Alex", "See you there");
    shot(a, "53-days");
    for (int i = 0; i < 8; ++i) a.key(Key::back);
    a.d.app.show();
    if (a.d.choose("Time")) {
        shot(a, "50-time");
        if (a.d.choose("Time zone")) shot(a, "51-time-zone");
        a.key(Key::back);
        if (a.d.choose("Set it by hand")) {
            a.type("20261227");
            shot(a, "52-time-typed");
        }
    }
}

// v0.1.254: the device check, on a device where the keys stay dark.
void check_tour(Model model, KeyLabels keys) {
    sim::Air air;
    LoraAir lair;
    Dev a(air, lair, 0x94, model, keys), b(air, lair, 0x95, model, keys);
    const auto run = passing<50>(a, b);
    setup(a, "Sam", false);
    setup(b, "Alex", false);
    pair_both(a, b, false);
    if (model == Model::pager) a.d.app.set_battery(87, false);
    run(60);
    home(a);
    if (!a.d.choose("Check this device") || !a.d.choose("Start the check")) return;
    shot(a, "55-check-sound");
    a.key(Key::select);
    if (model == Model::pager) {
        a.key(Key::select);  // it shook
        a.d.choose("No, they stay");
    } else {
        a.key(Key::select);
    }
    a.key(Key::down);
    a.key(Key::up);
    shot(a, "56-check-wheel");
    a.key(Key::select);
    a.type("Hi 1w");
    shot(a, "57-check-keys");
    a.type("2?!");
    if (model == Model::pager) {
        a.d.choose("I have no tag");
    } else {
        shot(a, "58-check-touch");
        for (int i = 0; i < 3; ++i) a.d.app.check_touched(0, 0);
    }
    shot(a, "59-check-near");
    if (a.d.choose("Alex")) run(9);
    shot(a, "54-check");
    if (a.d.choose(model == Model::pager ? "Keyboard light" : "LoRa radio")) shot(a, "60-check-part");
}

// v0.1.267: what turns off, and what the buttons on the edge do.
void switching_off(Model model, KeyLabels keys) {
    sim::Air air;
    LoraAir lair;
    Dev a(air, lair, 0x73, model, keys);
    setup(a, "Sam", false);
    if (!a.d.choose("Screen, power, buttons")) return;
    shot(a, "139-off");
    for (int i = 0; i < 12; ++i) a.d.key(Key::down);
    shot(a, "140-off-buttons");
    a.d.key(Key::back);
    if (a.d.choose("Screen, power, buttons") && a.d.choose("Turn off")) shot(a, "141-off-sure");
    if (model == Model::pager) {
        a.d.app.set_battery(64, true);
        shot(a, "142-off-cable");
    }
    a.d.key(Key::select);
    shot(a, "143-off-saving");
}

// v0.1.249: the join link on the screen, for a phone's camera.
void join_code(Model model, KeyLabels keys) {
    sim::Air air;
    LoraAir lair;
    Dev a(air, lair, 0x72, model, keys);
    setup(a, "Sam", false);
    if (a.d.choose("My network") && a.d.choose("Show a code")) shot(a, "32-code");
}

// v0.1.249: started with saved data from a newer version.
void unreadable_data(Model model, KeyLabels keys) {
    sim::Air air;
    LoraAir lair;
    Dev a(air, lair, 0x70, model, keys), b(air, lair, 0x71, model, keys);
    setup(a, "Sam", false);
    b.d.store.bytes = sim::from_a_newer_version(a.d.store.bytes);
    b.d.app.show();
    b.tick();
    shot(b, "31-unreadable");
}

// v0.1.250: four devices in a row; which way messages from the first take to
// the last, and what is seen while the question is out and without an answer.
void way_tour(Model model, KeyLabels keys) {
    sim::Air air;
    LoraAir lair;
    Dev a(air, lair, 0x81, model, keys), b(air, lair, 0x82, model, keys), c(air, lair, 0x83, model, keys),
        d(air, lair, 0x84, model, keys);
    lair.links = {{0, 1, 6}, {1, 0, 7}, {1, 2, -9}, {2, 1, -10}, {2, 3, -15}, {3, 2, -13}};
    const auto run = passing<50>(a, b, c, d);
    setup(a, "Sam", false);
    setup(b, "Hilltop", false);
    setup(c, "Mia", false);
    setup(d, "Alex", false);
    run(60);
    a.d.app.show();
    a.tick();
    if (!a.d.choose("My network") || !a.d.choose("People nearby") || !a.d.choose("Alex")) return;
    shot(a, "33-way-contact");
    if (!a.d.choose("Show the way")) return;
    a.tick();
    shot(a, "34-way-asking");
    run(12);
    shot(a, "35-way");
    lair.links.clear();
    lair.links = {{1, 2, 1}};
    run(20);
    a.key(Key::select);
    run(70);
    shot(a, "36-way-no-answer");
}

// v0.1.255: Sam looks where he is, where Alex and Mia are, and lets Alex know.
void places_tour(Model model, KeyLabels keys) {
    sim::Air air;
    LoraAir lair;
    Dev a(air, lair, 0x91, model, keys), b(air, lair, 0x92, model, keys), c(air, lair, 0x93, model, keys);
    const auto run = passing<200>(a, b, c);
    setup(a, "Sam", false);
    setup(b, "Alex", false);
    setup(c, "Mia", false);
    a.sky = seen_at(44.4329, -89.1179);
    b.sky = seen_at(44.4255, -89.1355);
    c.sky = seen_at(44.4415, -89.1036);
    run(60);
    const auto share = [&](Dev& from, const char* how) {
        from.d.app.show();
        from.tick();
        return from.d.choose("My network") && from.d.choose("People nearby") && from.d.choose("Sam") &&
               from.d.choose("Places") && from.d.choose("Share my place with them") && from.d.choose(how) &&
               from.d.choose("For 1 hour");
    };
    a.d.app.show();
    a.tick();
    for (const char* who : {"Mia", "Alex"}) {
        if (!meet(a, who)) return;
    }
    if (!share(b, "Exactly") || !share(c, "The area")) return;
    run(20);
    if (!a.d.choose("Places and map")) return;
    run(3);
    shot(a, "63-places");
    if (a.d.choose("Where am I?")) {
        a.tick();
        shot(a, "64-where");
        a.key(Key::back);
    }
    if (!a.d.choose("Share my place") || !a.d.choose("Alex")) return;
    shot(a, "65-how-exact");
    if (!a.d.choose("Exactly")) return;
    shot(a, "66-how-long");
    if (!a.d.choose("For 1 hour")) return;
    run(8);
    shot(a, "67-sharing");
    a.key(Key::back);
    if (!a.d.choose("AL Alex")) return;
    run(2);
    shot(a, "68-person");
    if (!a.d.choose("Show it on the map")) return;
    run(2);
    a.d.app.map_pan(130, -40);
    run(2);
    shot(a, "69-map");
    a.key(Key::character, 'o');
    a.key(Key::character, 'o');
    run(2);
    shot(a, "70-map-far");
    a.key(Key::character, 'i');
    a.key(Key::character, 'i');
    a.key(Key::character, 'i');
    a.key(Key::character, 'm');
    run(2);
    shot(a, "71-map-near");

    // v0.1.256: Alex says where to meet, Sam keeps where the car is and hides his home.
    places::Meeting mill{};
    mill.call("Old mill");
    mill.at = seen_at(44.4290, -89.1290).at;
    auto& alex = b.d.app.place_host();
    for (std::size_t i = 0; i < alex.place_people(); ++i)
        if (std::string(alex.place_person(i).name) == "Sam") (void)alex.tell(alex.place_person(i).id, mill);
    run(15);
    home(a);
    if (!a.d.choose("Alex") || !a.d.choose("Message")) return;
    a.tick();
    shot(a, "72-meeting-message");
    home(a);
    if (!a.d.choose("Places and map") || !a.d.choose("Where am I?")) return;
    run(2);
    if (!a.d.choose("Keep this place")) return;
    for (const char ch : std::string("Car")) a.key(Key::character, ch);
    shot(a, "73-point-name");
    a.key(Key::select);
    run(1);
    shot(a, "74-point-kept");
    if (!a.d.choose("Tell it to someone")) return;
    shot(a, "75-point-tell");
    a.key(Key::back);
    a.key(Key::back);
    a.sky = seen_at(44.4308, -89.1212);
    run(8);
    shot(a, "76-places-points");
    if (!a.d.choose("Old mill")) return;
    run(1);
    shot(a, "77-point");
    if (!a.d.choose("Show it on the map")) return;
    a.key(Key::character, 'o');
    a.d.app.map_pan(60, -30);
    run(4);
    shot(a, "78-map-points");
    a.key(Key::back);
    a.key(Key::back);
    if (!a.d.choose("Where am I?") || !a.d.choose("Hide my place around here")) return;
    run(8);
    shot(a, "79-home");
}

// v0.1.258: the maps on the card, one given to a contact over Wi-Fi, the
// continent from the website, and a copy for another card.
struct MapDev : Dev {
    sim::SimNet net;
    map::Passing pass;
    sim::MemoryStore own;
    MapDev(sim::Air& air, LoraAir& lair, sim::Street& street, std::uint8_t last, Model m, KeyLabels keys)
        : Dev(air, lair, last, m, keys), net(street) {
        pass.mover.attach(&net, &pass.share, &pass.streets);
        pass.share.card_in();
        pass.streets.card_in();
        d.app.attach_passing(&pass, &own);
    }
    void work(int rounds, sim::Website* web = nullptr, sim::StreetService* streets = nullptr) {
        for (int i = 0; i < rounds; ++i) {
            tick(20);
            net.tick();
            if (pass.share.take(d.now)) {
                pass.share.work(card);
                pass.share.done();
            } else if (pass.streets.take(d.now)) {
                pass.streets.work(card);
                pass.streets.done();
            }
            if (web) web->step();
            if (streets) streets->step();
        }
    }
};
void maps_tour(Model model, KeyLabels keys) {
    sim::Air air;
    LoraAir lair;
    sim::Street street;
    sim::Website web;
    street.website = &web.air;
    street.routers = {{"Garden house", "tomatoes 12"}, {"Bakery", "", true}, {"BOAT-5G", "x"}};
    MapDev a(air, lair, street, 0xa1, model, keys), b(air, lair, street, 0xa2, model, keys);
    const auto town = town_map::bytes(town_map::dark);
    auto larger = town;  // the rest of it is never read
    larger.resize(4600000);
    for (const char* name : {"North America", "Europe", "Asia", "Africa", "South America", "Oceania", "Antarctica"})
        web.maps.push_back({name, larger});
    a.card.files.clear();
    a.card.files["MESHABLE/MAPS/Old town.pmtiles"] = larger;
    a.card.files["MESHABLE/MAPS/Lake and hills.pmtiles"] = town;
    b.card.files.clear();
    setup(a, "Sam", false);
    setup(b, "Alex", false);
    const auto run = passing<200>(a, b);
    run(60);
    if (!meet(a, "Alex") || !meet(b, "Sam")) return;
    if (!a.d.choose("Places") || !a.d.choose("Maps on the card")) return;
    run(1);
    shot(a, "80-maps");
    if (!a.d.choose("Old town")) return;
    shot(a, "81-map-one");
    if (!a.d.choose("Give it to someone")) return;
    shot(a, "82-map-whom");
    if (!a.d.choose("Alex")) return;
    for (int i = 0; i < 400 && a.pass.mover.stage() != map::Mover::Stage::open; ++i) {
        a.work(5);
        b.work(5);
    }
    shot(a, "83-map-giving");
    if (a.d.choose("Show it as a code")) {
        shot(a, "84-map-code");
        a.key(Key::back);
    }
    home(b);
    if (!b.d.choose("Places") || !b.d.choose("Maps on the card")) return;
    b.work(20);
    shot(b, "85-map-invited");
    if (!b.d.choose("Get Old town")) return;
    for (int i = 0; i < 900 && b.pass.mover.report().at < 1700000; ++i) {
        a.work(1);
        b.work(1);
    }
    shot(b, "86-map-coming");
    shot(a, "87-map-going");
    for (int i = 0; i < 4000 && b.pass.mover.busy(); ++i) {
        a.work(1);
        b.work(1);
    }
    shot(b, "88-map-came");
    if (!a.d.choose("Stop") || !b.d.choose("Done")) return;
    if (!b.d.choose("Get a map")) return;
    shot(b, "89-map-source");
    if (!b.d.choose("meshable.org")) return;
    b.work(20, &web);
    shot(b, "90-map-networks");
    if (!b.d.choose("Garden house")) return;
    b.type("tomatoes 12");
    shot(b, "91-map-password");
    b.key(Key::select);
    for (int i = 0; i < 3000 && b.pass.mover.report().at < 2900000; ++i) b.work(1, &web);
    shot(b, "92-map-continent");
    for (int i = 0; i < 9000 && b.pass.mover.busy(); ++i) b.work(1, &web);
    if (!b.d.choose("Done") || !b.d.choose("Get a map") || !b.d.choose("meshable.org")) return;
    for (int i = 0; i < 300 && b.pass.mover.stage() != map::Mover::Stage::choosing; ++i) b.work(1, &web);
    shot(b, "93-map-continents");
    if (!b.d.choose("Stop")) return;
    // To another card.
    if (!a.d.choose("Old town") || !a.d.choose("Copy to another card")) return;
    const auto copy = [&] {
        for (int i = 0; i < 2000 && a.pass.copy.take(); ++i) {
            a.pass.copy.work(a.card);
            a.pass.copy.done();
        }
        a.tick();
    };
    copy();
    shot(a, "94-map-copy");
    a.pass.copy.card_out();
    const auto own = a.card.files;
    a.card.files.clear();
    a.card.id = 4711;
    (void)a.pass.copy.card_in(4711);
    copy();
    shot(a, "95-map-copied");
}

// v0.1.259: what is missing around the owner, a friend and a meeting point, loaded
// with one press; then the streets, drawn by the device.
void streets_tour(Model model, KeyLabels keys) {
    sim::Air air;
    LoraAir lair;
    sim::Street street;
    sim::Website web;
    sim::StreetService service;
    street.website = &web.air;
    street.streets = &service.air;
    street.routers = {{"Garden house", "tomatoes 12"}, {"Bakery", "", true}};
    web.air.room = service.air.room = 1u << 20;
    auto large = town_map::bytes(town_map::dark);
    large.resize(4600000);
    web.maps.push_back({"North America", large});
    MapDev a(air, lair, street, 0xa5, model, keys);
    Dev b(air, lair, 0xa6, model, keys);
    a.card.files.clear();
    setup(a, "Sam", false);
    setup(b, "Alex", false);
    a.sky = seen_at(44.4329, -89.1179);
    b.sky = seen_at(44.1210, -89.1500);
    const auto run = passing<200>(a, b);
    run(60);
    a.d.app.show();
    a.tick();
    if (!a.d.choose("My network") || !a.d.choose("People nearby") || !a.d.choose("Alex")) return;
    b.d.app.show();
    b.tick();
    if (!b.d.choose("My network") || !b.d.choose("People nearby") || !b.d.choose("Sam") || !b.d.choose("Places") ||
        !b.d.choose("Share my place with them") || !b.d.choose("Exactly") || !b.d.choose("Once"))
        return;
    run(20);
    home(a);
    if (!a.d.choose("Places and map")) return;
    run(5);
    shot(a, "97-places-missing");
    if (!a.d.choose("Load missing maps")) return;
    shot(a, "98-missing");
    if (!a.d.choose("Load them now")) return;
    a.work(20, &web, &service);
    if (!a.d.choose("Garden house")) return;
    a.type("tomatoes 12");
    a.key(Key::select);
    for (int i = 0; i < 20000 && a.pass.mover.streets().at < 250; ++i) a.work(1, &web, &service);
    shot(a, "99-streets-coming");
    for (int i = 0; i < 20000 && a.pass.mover.busy(); ++i) a.work(1, &web, &service);
    shot(a, "100-streets-came");
    if (!a.d.choose("Done")) return;
    run(4);
    shot(a, "101-maps-all");
    a.key(Key::back);
    if (!a.d.choose("Map")) return;
    run(3);
    a.key(Key::character, 'i');
    run(3);
    shot(a, "102-streets");
    a.key(Key::character, 'b');
    run(3);
    shot(a, "103-streets-other-look");
    a.key(Key::character, 'i');
    run(3);
    shot(a, "104-streets-near");
    a.key(Key::character, 'b');
    for (int i = 0; i < 6; ++i) a.key(Key::character, 'o');
    a.d.app.map_pan(-900, 200);
    run(8);
    shot(a, "105-load-here");
}

// v0.1.260: somebody without a map asks for one, and gets it with a press in each chat.
void asking_tour(Model model, KeyLabels keys) {
    sim::Air air;
    LoraAir lair;
    sim::Street street;
    MapDev a(air, lair, street, 0xa8, model, keys), b(air, lair, street, 0xa9, model, keys);
    const auto town = town_map::bytes(town_map::dark);
    a.card.files.clear();
    b.card.files.clear();
    for (const char* name : {"Lake and hills", "Europe", "North America"})
        a.card.files[std::string("MESHABLE/MAPS/") + name + ".pmtiles"] = town;
    a.card.files["MESHABLE/MAPS/North America.pmtiles"].resize(18400000);
    setup(a, "Sam", false);
    setup(b, "Alex", false);
    const auto run = passing<200>(a, b);
    run(60);
    if (!meet(a, "Alex") || !meet(b, "Sam")) return;
    if (!b.d.choose("Places")) return;
    run(2);
    if (!b.d.choose("Load missing maps") || !b.d.choose("Ask a contact")) return;
    shot(b, "116-map-ask");
    if (!b.d.choose("Sam")) return;
    run(20);
    const auto chat = [&](MapDev& x, const char* who) {
        home(x);
        if (x.d.choose(who) && x.d.app.view() == App::View::contact) (void)x.d.choose("Message");
        x.tick();
    };
    chat(a, "Alex");
    shot(a, "117-map-asked");
    a.key(Key::select);
    run(3);
    shot(a, "118-map-for-them");
    a.key(Key::select);
    for (int i = 0; i < 400 && a.pass.mover.stage() != map::Mover::Stage::open; ++i) {
        a.work(5);
        b.work(5);
    }
    chat(b, "Sam");
    shot(b, "119-map-given");
}

// The big picture from the website, as it comes with this source.
// Tracking the own route through the invented town, and the way back (v0.1.260).
void route_tour(Model model, KeyLabels keys) {
    sim::Air air;
    LoraAir lair;
    Dev a(air, lair, 0xa7, model, keys);
    setup(a, "Sam", false);
    // Along its streets: a tile of step 14 is 1,747 m wide there.
    sim::Walker who;
    who.from = town::middle;
    who.noise = 1.5;
    const auto corners = [&](std::vector<std::pair<double, double>> at) {
        who.way.clear();
        for (const auto& [x, y] : at) who.way.push_back({y * -1747, x * 1747});
        who.at_m = 0;
    };
    const std::vector<std::pair<double, double>> out = {
        {0.474, 0.15}, {0.47, -0.35}, {0.316, -0.347}, {0.313, -0.656}, {-0.153, -0.645}, {-0.152, -0.49}, {-0.62, -0.478}};
    corners(out);
    const auto walk = [&](int seconds, double moving = 1) {
        for (int i = 0; i < seconds; ++i) {
            a.sky = who.step(moving);
            for (int k = 0; k < 5; ++k) a.tick(200);
        }
    };
    a.d.app.show();
    a.tick();
    if (!a.d.choose("Places and map")) return;
    walk(3, 0);
    shot(a, "106-places-route");
    if (!a.d.choose("Track my route")) return;
    walk(2, 0);
    shot(a, "107-route-begins");
    while (!who.there()) walk(1);
    shot(a, "108-route-tracked");
    if (!a.d.choose("Show it on the map")) return;
    a.key(Key::character, 'o');
    walk(3, 0);
    shot(a, "109-route-map");
    a.key(Key::character, 't');
    if (!a.d.choose("Take me back")) return;
    corners({out.rbegin(), out.rend()});
    walk(150);
    shot(a, "110-route-back");
    walk(230);
    if (!a.d.choose("Show it on the map")) return;
    a.key(Key::character, 'i');
    walk(4);
    shot(a, "111-route-back-map");
    // Past the corner instead of round it.
    corners({{-0.153, -0.62}, {-0.153, -0.645}, {-0.155, -0.72}});
    while (!who.there()) walk(1);
    shot(a, "112-route-astray-map");
    a.key(Key::character, 't');
    shot(a, "113-route-astray");
    corners({{-0.155, -0.72}, {-0.153, -0.645}, {0.313, -0.656}, {0.316, -0.347}, {0.47, -0.35}, {0.474, 0.15}});
    while (!who.there()) walk(1);
    walk(6, 0);
    shot(a, "114-route-home");
    if (!a.d.choose("Start a new route")) return;
    walk(30);
    corners({{0.474, 0.15}, {0.47, 0.05}});
    walk(60);
    if (!a.d.choose("Stop tracking") || !a.d.choose("Older routes")) return;
    walk(2, 0);
    shot(a, "115-routes-older");
}
// Two of them that are set up and hear each other.
template <class D>
struct Two {
    sim::Air air;
    LoraAir lair;
    D a, b;
    Two(std::uint8_t number, Model model, KeyLabels keys, const char* first, const char* second)
        : a(air, lair, number, model, keys),
          b(air, lair, static_cast<std::uint8_t>(number + 1), model, keys) {
        setup(a, first, false);
        setup(b, second, false);
    }
};
// Somebody on a walk through the invented town.
sim::Walker through_town() {
    sim::Walker who;
    who.from = town::middle;
    who.noise = 1.5;
    for (const auto& [x, y] : std::vector<std::pair<double, double>>{
             {-0.153, 0.42}, {-0.152, -0.49}, {-0.153, -0.645}, {0.313, -0.656}, {0.316, -0.347}, {0.47, -0.35}, {0.474, 0.15}})
        who.way.push_back({y * -1747, x * 1747});
    return who;
}
// The page of a person or a tracker, the map from there, closer, and one more row.
template <class Walk>
void around(Dev& x, const Walk& walk, const char* page, const char* on_map, const char* row,
            const char* behind) {
    shot(x, page);
    if (!x.d.choose("Show it on the map")) return;
    x.key(Key::character, 'o');
    x.d.app.map_pan(-60, -10);
    walk(3, 0);
    shot(x, on_map);
    x.key(Key::back);
    if (!x.d.choose(row)) return;
    walk(6, 0);
    shot(x, behind);
}
// The path of a friend, live on the own map (v0.1.263).
void path_tour(Model model, KeyLabels keys) {
    Two<Dev> two(0xa5, model, keys, "Alex", "Sam");
    auto &a = two.a, &b = two.b;
    auto who = through_town();
    const auto run = passing<200>(a, b);
    const auto walk = [&](int seconds, double moving = 1) {
        for (int i = 0; i < seconds; ++i) {
            a.sky = who.step(moving);
            run(1);
        }
    };
    b.sky = who.step(0);
    for (Dev* x : {&a, &b}) {
        home(*x);
        if (!x->d.choose("Pair a nearby device")) return;
    }
    run(60);
    a.key(Key::character, 'y');
    b.key(Key::character, 'y');
    run(5);
    for (Dev* x : {&a, &b}) home(*x);
    if (!a.d.choose("Places")) return;
    walk(3, 0);
    if (!a.d.choose("Share my place") || !a.d.choose("Sam")) return;
    a.key(Key::up);
    shot(a, "120-path-choose");
    if (!a.d.choose("and the way you walk")) return;
    shot(a, "121-path-how-long");
    if (!a.d.choose("For 4 hours")) return;
    while (!who.there()) walk(1);
    shot(a, "122-path-shared");
    if (!b.d.choose("Places")) return;
    walk(3, 0);
    if (!b.d.choose("Alex")) return;
    walk(2, 0);
    around(b, walk, "123-path-person", "124-path-map", "Follow their path", "125-path-followed");
}
// A T1000-E on a dog, paired and set up from here (v0.1.264).
void tracker_tour(Model model, KeyLabels keys) {
    sim::Air air;
    LoraAir lair;
    sim::Ether quiet;  // the dog is near: Bluetooth is enough
    Dev a(air, lair, 0xa9, model, keys);
    setup(a, "Sam", false);
    sim::Tag dog(air, quiet, 0x66);
    auto who = through_town();
    std::uint32_t utc = 1798301040;
    const auto walk = [&](int seconds, double moving = 1) {
        for (int i = 0; i < seconds; ++i) {
            const auto f = who.step(moving);
            if (moving > 0) dog.it->moved(dog.now);
            dog.it->fix(f, ++utc, dog.now);
            dog.it->battery(77, false, dog.now);
            for (int k = 0; k < 5; ++k) {
                a.tick(200);
                dog.tick(200);
            }
        }
    };
    a.sky = who.step(0);
    walk(2, 0);
    home(a);
    if (!a.d.choose("Pair a nearby device")) return;
    walk(60, 0);
    shot(a, "126-tracker-found");
    a.key(Key::select);
    shot(a, "134-tracker-use");
    if (!a.d.choose("A dog or cat")) return;
    walk(4, 0);
    const auto open = [&] {
        home(a);
        return a.d.choose("T1000-E") || a.d.choose("Rex");
    };
    if (!open() || !a.d.choose("Its settings")) return;
    walk(6, 0);
    if (!a.d.choose("Give it a name")) return;
    for (int i = 0; i < 20; ++i) a.key(Key::erase);
    for (const char c : {'R', 'e', 'x'}) a.key(Key::character, c);
    a.key(Key::select);
    walk(8, 0);
    shot(a, "127-tracker-setup");
    if (!a.d.choose("Tells me when...")) return;
    shot(a, "148-tracker-when");
    a.key(Key::back);
    dog.it->warm(24, dog.now);
    if (!a.d.choose("Its circle") || !a.d.choose("Around where it is now")) return;
    walk(6, 0);
    if (!a.d.choose("How far")) return;
    walk(6, 0);
    shot(a, "135-tracker-circle");
    // It runs off: that is news about its place, and opens the map there.
    if (!open() || !a.d.choose("Place alert after")) return;
    shot(a, "147-tracker-news");
    if (!a.d.choose("1,000 feet")) return;
    walk(2, 0);
    home(a);
    walk(300);
    walk(400, 0);
    while (!who.there()) walk(1);
    dog.it->battery(12, false, dog.now);
    walk(20, 0);
    shot(a, "144-home-news");
    if (!open()) return;
    walk(60, 0);
    around(a, walk, "128-tracker", "129-tracker-map", "Routes on it", "130-tracker-routes");
    if (!open() || !a.d.choose("Where it was")) return;
    walk(2, 0);
    shot(a, "146-tracker-day");
    if (!open() || !a.d.choose("Its messages")) return;
    shot(a, "136-tracker-told");
    if (!open() || !a.d.choose("Ring its alarm")) return;
    walk(6, 0);
    shot(a, "145-tracker-alarm");
    dog.it->pressed(dog.now);
    walk(6, 0);
    if (!open() || !a.d.choose("Find it close by")) return;
    a.d.link.dbm = -71;
    walk(4, 0);
    a.d.link.dbm = -62;
    walk(1, 0);
    shot(a, "137-tracker-find");
    if (!open() || !a.d.choose("Its settings")) return;
    for (int i = 0; i < 3; ++i) {
        if (!a.d.choose("Sends its place every")) return;
        walk(6, 0);
    }
    shot(a, "150-tracker-never");
    home(a);
    dog.it->help(dog.now);
    walk(5, 0);
    shot(a, "138-tracker-help");
    home(a);
    if (!a.d.choose("Places") || !a.d.choose("This device as a tracker")) return;
    shot(a, "149-tracker-this-one");
}
void continent_tour(Model model, KeyLabels keys) {
    std::ifstream file(MESHABLE_CONTINENT, std::ios::binary);
    const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(file), {}};
    if (bytes.empty()) return;
    sim::Air air;
    LoraAir lair;
    Dev a(air, lair, 0xb1, model, keys);
    setup(a, "Sam", false);
    a.card.files.clear();
    a.card.files["MESHABLE/MAPS/North America.pmtiles"] = bytes;
    a.maps.changed();
    clocks::Fix f{};
    f.at = {418781000, -876298000};
    f.about_m = 8;
    f.satellites = 9;
    a.sky = f;
    a.d.app.set_rows(model == Model::pager ? ui::pager_legible.rows : 13);
    a.d.app.show();
    a.tick();
    if (!a.d.choose("Places")) return;
    const auto run = [&a](int seconds) {
        for (int i = 0; i < seconds * 5; ++i) a.tick(200);
    };
    run(5);
    if (!a.d.choose("Map")) return;
    run(3);
    for (int i = 0; i < 20 && a.d.app.map_open(); ++i) a.key(Key::character, 'o');
    for (int i = 0; i < 5; ++i) a.key(Key::character, 'i');
    run(3);
    shot(a, "96-continent");
}

// v0.1.232: two devices switch LoRa to MeshCore and find each other.
void meshcore_tour(Model model, KeyLabels keys) {
    Two<CoreDev> two(0x30, model, keys, "Sam", "Alex");
    auto &a = two.a, &b = two.b;
    for (CoreDev* x : {&a, &b}) {
        x->d.app.show();
        x->tick();
        if (x->d.choose("My network") && x->d.choose("Region and radio") && x->d.choose("MeshCore")) {
            x->key(Key::down);  // USA/Canada (Recommended)
            x->key(Key::select);
        }
        x->tick();
    }
    a.key(Key::down);  // LoRa uses
    shot(a, "16-meshcore-settings");
    for (int i = 0; i < 40; ++i) {
        a.tick(1000);
        b.tick(1000);
    }
    for (int i = 0; i < 12; ++i) a.key(Key::back);
    a.d.app.hide();
    a.d.app.show();
    a.tick();
    shot(a, "17-meshcore-home");
    if (a.d.choose("Alex")) {
        a.tick();
        shot(a, "18-meshcore-contact");
    }
    for (int i = 0; i < 12; ++i) a.key(Key::back);
    a.d.app.show();
    if (a.d.choose("My network") && a.d.choose("People nearby")) {
        a.tick();
        a.key(Key::down);  // onto Alex
        shot(a, "19-meshcore-nearby");
    }
    // v0.1.234: join #meetup, then the list shows it under Public.
    for (int i = 0; i < 12; ++i) a.key(Key::back);
    a.d.app.show();
    if (a.d.choose("My network") && a.d.choose("MeshCore channels")) {
        a.type("meetup");
        a.key(Key::select);
        a.type("hike");
        a.tick();
        shot(a, "20-meshcore-channels");
    }
    home(a);
    shot(a, "21-meshcore-home-channels");
    // v0.1.250: a private channel, made, shown as a code, and shared with Alex.
    const auto home = [](CoreDev& x) {
        for (int i = 0; i < 12; ++i) x.key(Key::back);
        x.d.app.show();
        x.tick();
    };
    if (a.d.choose("My network") && a.d.choose("MeshCore channels")) {
        a.key(Key::down);
        for (int i = 0; i < 6; ++i) a.key(Key::erase);
        a.type("Family");
        shot(a, "37-private-channel-name");
        a.key(Key::select);
        shot(a, "38-private-channel");
        a.key(Key::select);
        shot(a, "39-private-channel-code");
    }
    home(a);
    if (a.d.choose("Alex") && a.d.choose("Invite to my channel")) {
        shot(a, "40-channel-invite");
        if (a.d.choose("Family"))
            for (int i = 0; i < 20; ++i) {
                a.tick(500);
                b.tick(500);
            }
    }
    home(b);
    if (b.d.choose("Sam") && b.d.choose("Message")) {
        shot(b, "41-channel-invitation");
        b.key(Key::back);
        // The way MeshCore messages take: Sam answered, so it is known.
        if (b.d.choose("Show the way")) {
            for (int i = 0; i < 10; ++i) {
                a.tick(500);
                b.tick(500);
            }
            shot(b, "42-meshcore-way");
        }
    }
}
}  // namespace

// A legible page as the Pager runtime shows it, with a sample battery tail.
void legible_png(const ui::Page& page, const char* name) {
    ui::Screen s{};
    ui::layout(page, ui::pager_legible.rows, s);
    ui::title_band(s.rows[0], s.rows[0].role, "10:04 AM", "87% ");
    std::vector<ui::Pixel> fb(480 * 222, ui::night.surface);
    for (std::size_t r = 0; r < s.count; ++r)
        ui::render_row(ui::pager_legible, ui::night, std::string_view(s.rows[r].text.data()), s.rows[r].role, 0, 27,
                       fb.data() + r * 27 * 480, s.tone);
    const std::string file = out_dir + "/" + name + ".png";
    gallery::write_png(file, fb.data(), 480, 222, scale);
    written.push_back(file);
}

// Device tools Home on the legible tier, from a real shell and controller.
struct NoRadio final : dualmesh::IProtocol {
    explicit NoRadio(dualmesh::Network n) : n_(n) {}
    dualmesh::Network n_;
    std::uint32_t tx_epoch() const noexcept override { return 1; }
    dualmesh::Error admit_tx(const dualmesh::Message&) noexcept override { return dualmesh::Error::none; }
    dualmesh::Network network() const noexcept override { return n_; }
    bool start() noexcept override { return true; }
    bool stop() noexcept override { return true; }
    dualmesh::Error submit(const dualmesh::Message&) noexcept override { return dualmesh::Error::offline; }
    dualmesh::ServiceState service(dualmesh::DecodedMessage&) noexcept override { return dualmesh::ServiceState::idle; }
};
struct NoPower final : pager_power::RegisterIo, pager_gauge::WordReader {
    bool read(std::uint8_t, std::uint8_t&) noexcept override { return false; }
    bool write(std::uint8_t, std::uint8_t) noexcept override { return false; }
    bool read(std::uint8_t, std::uint8_t&, std::uint8_t&) noexcept override { return false; }
};
void device_tools_home() {
    NoRadio mt(dualmesh::Network::meshtastic), mc(dualmesh::Network::meshcore);
    dualmesh::MessagingService messages(mt, mc);
    dualmesh::Inbox inbox;
    NoPower power;
    pager_monitor::Monitor monitor(power, power);
    pager_app::Shell shell(messages, inbox, monitor);
    pager_app::Controller controls(shell);
    char chips[ui::line_bytes + 1];
    std::snprintf(chips, sizeof chips, "%c %c BT ON %c %c %c LORA ON %c", ui::mk::ok, ui::ic::bt, ui::mk::end, ui::mk::ok,
                  ui::ic::lora, ui::mk::end);
    ui::Page page{};
    if (!pager_app::legible_home(shell, controls, true, true, chips, page)) return;
    legible_png(page, "pager-00-device-tools-home");
}

// Every other Device tools screen, reflowed from the shell's own frame as the
// runtime does (v0.1.220). Each starts from a fresh shell at Home.
template <class Go>
void device_tool(const char* name, Go go) {
    NoRadio mt(dualmesh::Network::meshtastic), mc(dualmesh::Network::meshcore);
    dualmesh::MessagingService messages(mt, mc);
    dualmesh::Inbox inbox;
    NoPower power;
    pager_monitor::Monitor monitor(power, power);
    pager_app::Shell shell(messages, inbox, monitor);
    pager_app::Controller controls(shell);
    go(shell, controls);
    const auto frame = pager_app::make_frame(shell, controls, 1000);
    ui::Page page{};
    if (!pager_app::legible_shell(frame, shell, controls, page)) return;
    legible_png(page, name);
}
void device_tools() {
    using pager_app::Action;
    using pager_app::Screen;
    auto press = [](pager_app::Controller& c, Action a) {
        c.key(5, true, a);
        c.key(5, false, a);
    };
    auto open_item = [&](std::size_t item) {
        return [=](pager_app::Shell&, pager_app::Controller& c) {
            for (std::size_t i = 0; i < item; ++i) c.rotate(true);
            press(c, Action::select);
        };
    };
    device_tool("pager-01-tools-networks", open_item(0));
    device_tool("pager-02-tools-compose", open_item(1));
    device_tool("pager-03-tools-inbox", open_item(3));
    device_tool("pager-04-tools-power", open_item(4));
    device_tool("pager-05-tools-diagnostics", open_item(5));
    device_tool("pager-06-tools-settings", [&](pager_app::Shell& s, pager_app::Controller& c) {
        open_item(6)(s, c);
        c.rotate(true);
        c.rotate(true);
    });
    device_tool("pager-07-tools-sd-workspace", open_item(7));
    device_tool("pager-08-tools-timer", open_item(8));
    device_tool("pager-10-tools-timer-running", [&](pager_app::Shell& s, pager_app::Controller& c) {
        open_item(8)(s, c);
        press(c, Action::select);
    });
    device_tool("pager-09-tools-control-center", [&](pager_app::Shell&, pager_app::Controller& c) {
        press(c, Action::control_center);
    });
}

// The Pager device shell (compact tier), as the runtime frames it.
void shell() {
    pager_app::Frame f{};
    f.put(0, "Meshable | SAVER OFF | BT ON | LORA ON | Battery 87%");
    f.put(1, "Battery 87% | MT:0 MC:0 Inbox:0");
    f.put(3, "> Networks", true);
    f.put(4, "  Compose Meshtastic");
    f.put(5, "  Compose MeshCore");
    f.put(6, "  Inbox");
    f.put(7, "  Power");
    f.put(8, "  Diagnostics");
    f.put(9, "  Energy Saver: OFF (select to enable)");
    f.put(12, "B: Contacts and LoRa | P: SD notes");
    pager_display::Grid g{};
    g.from(f);
    std::vector<ui::Pixel> fb(480 * 222, ui::night.surface);
    for (std::size_t r = 0; r < pager_app::Frame::rows; ++r)
        ui::render_row(ui::pager_compact, ui::night, std::string_view(g.text[r].data()), g.roles[r], 0, 16,
                       fb.data() + r * 16 * 480, g.tone);
    const std::string file = out_dir + "/pager-00-device-tools.png";
    gallery::write_png(file, fb.data(), 480, 222, scale);
    written.push_back(file);
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "Usage: meshable_ui_gallery OUT_DIR [scale]\n";
        return 2;
    }
    out_dir = argv[1];
    std::error_code ec;
    std::filesystem::create_directories(out_dir, ec);
    if (argc > 2) scale = static_cast<unsigned>(std::max(1, std::atoi(argv[2])));
    shell();
    device_tools_home();
    device_tools();
    tour(Model::pager, pager_keys);
    tour(Model::tdeck_plus, deck_keys);
    meshcore_tour(Model::pager, pager_keys);
    private_tour(Model::pager, pager_keys);
    meshcore_tour(Model::tdeck_plus, deck_keys);
    private_tour(Model::tdeck_plus, deck_keys);
    way_tour(Model::pager, pager_keys);
    way_tour(Model::tdeck_plus, deck_keys);
    unreadable_data(Model::pager, pager_keys);
    unreadable_data(Model::tdeck_plus, deck_keys);
    switching_off(Model::pager, pager_keys);
    switching_off(Model::tdeck_plus, deck_keys);
    join_code(Model::pager, pager_keys);
    join_code(Model::tdeck_plus, deck_keys);
    time_tour(Model::pager, pager_keys);
    time_tour(Model::tdeck_plus, deck_keys);
    check_tour(Model::pager, pager_keys);
    check_tour(Model::tdeck_plus, deck_keys);
    places_tour(Model::pager, pager_keys);
    places_tour(Model::tdeck_plus, deck_keys);
    maps_tour(Model::pager, pager_keys);
    maps_tour(Model::tdeck_plus, deck_keys);
    continent_tour(Model::pager, pager_keys);
    continent_tour(Model::tdeck_plus, deck_keys);
    streets_tour(Model::pager, pager_keys);
    streets_tour(Model::tdeck_plus, deck_keys);
    asking_tour(Model::pager, pager_keys);
    asking_tour(Model::tdeck_plus, deck_keys);
    route_tour(Model::pager, pager_keys);
    route_tour(Model::tdeck_plus, deck_keys);
    path_tour(Model::pager, pager_keys);
    path_tour(Model::tdeck_plus, deck_keys);
    tracker_tour(Model::pager, pager_keys);
    tracker_tour(Model::tdeck_plus, deck_keys);
    std::cout << written.size() << " screens\n";
    // Every scripted screen must have rendered (295: the compact device tools
    // frame, legible Home, ten legible tool screens, and for each device the
    // tour, the MeshCore tour, the private network tour, the way to a person,
    // the question about unreadable data, the join code, the time, the places, the maps, the
    // streets, asking for a map, the way back, the path of a friend, a tracker and switching off).
    return written.size() == 295 ? 0 : 1;
}
