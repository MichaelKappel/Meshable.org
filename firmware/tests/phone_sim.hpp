#pragma once
// A whole simulated device for contacts host tests: Bluetooth from
// contacts_sim.hpp plus a Meshtastic and a MeshCore node on shared LoRa air.
#include "contacts_sim.hpp"
#include "meshable/contacts/check_service.hpp"
#include "meshable/mesh/meshcore_node.hpp"
#include "meshable/mesh/node.hpp"
#include <cstring>
#include <deque>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace sim {

// LoRa air: a frame reaches every other radio on the same frequency and sync
// word that is switched on and in range.
struct Ether;
struct AirRadio final : meshable::mesh::LoRaRadio {
    Ether* ether{};
    meshable::mesh::meshtastic::LoRaParams p{};
    bool on{}, in_range{true};
    std::deque<Frame> inbox;
    int done{};
    unsigned starts{};  // how often the node (re)configured this radio
    // A chip in trouble: does not start, stops answering, cannot send.
    bool dead{}, faulty{}, mute{}, taken{};
    bool configure(const meshable::mesh::meshtastic::LoRaParams& lp) noexcept override {
        ++starts;
        if (dead) return false;
        p = lp;
        on = true;
        return true;
    }
    bool transmit(const std::uint8_t* d, std::size_t n) noexcept override;
    bool channel_busy() noexcept override { return taken; }
    Event poll(Frame& out) noexcept override {
        if (faulty) return Event::fault;
        if (done && mute) {
            --done;
            return Event::tx_failed;
        }
        if (done) {
            --done;
            return Event::tx_done;
        }
        if (inbox.empty()) return Event::none;
        out = inbox.front();
        inbox.pop_front();
        return Event::received;
    }
    void sleep() noexcept override { on = false; }
    std::int8_t max_power_dbm(bool wide) const noexcept override { return wide ? 13 : 22; }
};
struct Ether {
    std::vector<AirRadio*> radios;
    // Pairs out of each other's range, both directions.
    std::vector<std::pair<const AirRadio*, const AirRadio*>> apart;
    unsigned lost_percent{};  // packets that arrive nowhere, as at the edge of the range
    std::uint32_t luck{1};
    bool loses() {
        luck = luck * 1103515245u + 12345u;
        return (luck >> 16) % 100 < lost_percent;
    }
    bool hears(const AirRadio* a, const AirRadio* b) const {
        for (const auto& [x, y] : apart)
            if ((x == a && y == b) || (x == b && y == a)) return false;
        return true;
    }
};
inline bool AirRadio::transmit(const std::uint8_t* d, std::size_t n) noexcept {
    if (!on) return false;
    ++done;
    if (mute) return true;
    if (ether->lost_percent && ether->loses()) return true;
    for (auto* r : ether->radios)
        if (r != this && r->on && in_range && r->in_range && r->p.frequency_hz == p.frequency_hz &&
            r->p.sync_word == p.sync_word && ether->hears(this, r) && r->inbox.size() < 32) {
            Frame f{};
            std::memcpy(f.data.data(), d, n);
            f.size = n;
            f.rssi_dbm = -80;
            f.snr_db = 6;
            r->inbox.push_back(f);
        }
    return true;
}

struct Phone : Hands<Phone> {
    FakeLink link;
    MemoryStore store;
    AirRadio mt_radio, mc_radio;
    meshable::mesh::Node node{mt_radio};
    meshable::mesh::CoreNode core{mc_radio};
    meshable::clocks::Clock clock;  // not set; goes on over boot(), like a clock chip
    meshable::map::Viewer maps;     // so does this
    std::optional<App> app;
    // The device check (v0.1.254), and what it wrote to the boot log.
    std::optional<meshable::contacts::CheckService> check;
    std::vector<std::string> log;
    Model model;
    std::uint64_t now = 1000;
    bool diverged{};  // a save was refused since the last boot: memory may be ahead of the store
    Phone(Air& air, Ether& ether, std::uint8_t last, Model m) : link(air, last), model(m) {
        air.links.push_back(&link);
        mt_radio.ether = mc_radio.ether = &ether;
        ether.radios.push_back(&mt_radio);
        ether.radios.push_back(&mc_radio);
        boot();
    }
    std::function<void(App&)> at_start;  // what the device does before the first loop
    void boot() {
        check.reset();
        app.reset();
        maps.close();
        store.fail_save = diverged = false;  // storage works again after a restart
        node.stop();
        core.stop();
        app.emplace(link, store, model, Version{0, 1, 241},
                    model == Model::pager ? pager_keys : deck_keys);
        app->attach_lora(&node);
        app->attach_meshcore(&core);
        app->attach_clock(&clock);
        app->attach_places(&maps);
        check.emplace(*app, model == Model::pager ? "T-LoRa Pager" : "T-Deck Plus", "0.1.241");
        app->set_first_run_setup(true);
        app->set_rows(model == Model::pager ? 13 : 11);
        app->show();
        if (at_start) at_start(*app);
        app->service(now);
    }
    // Restarts from its own record with LoRa on the US network everyone uses.
    void provision(bool on_meshcore) {
        Saved s{};
        if (decode(store.bytes.data(), store.bytes.size(), s) != Load::ok) s = Saved{};
        s.setup_done = s.lora = true;
        s.meshcore = on_meshcore;
        s.channel = Channel{};
        s.settings.meshtastic = {1, meshtastic::long_fast, 0};
        s.settings.meshcore = meshcore::presets[0].settings;
        store.bytes.assign(saved_max, 0);
        store.bytes.resize(encode(s, store.bytes.data(), store.bytes.size()));
        link.in_range = mt_radio.in_range = mc_radio.in_range = true;
        boot();
    }
    void tick(std::uint64_t ms) {
        now += ms;
        app->service(now);
        check->step(
            now, [](meshable::checks::Report&) {},
            [this](const char* line) {
                if (log.size() < 400) log.emplace_back(line);
            });
    }
    App& the_app() { return *app; }
    const App& the_app() const { return *app; }
};

inline void home(Phone& p) {
    for (int i = 0; i < 6 && p.app->view() != App::View::list; ++i)
        p.key(Key::back);
}
inline void run(Phone& a, Phone& b, std::uint64_t ms) {
    for (std::uint64_t t = 0; t < ms; t += 20) {
        a.tick(20);
        b.tick(20);
    }
}
// Turns Bluetooth on where it is off and pairs the two. True once both have
// each other as contacts; both end on the list.
inline bool pair(Phone& a, Phone& b) {
    for (auto* p : {&a, &b}) {
        home(*p);
        if (p->app->power() == App::Power::off && !p->choose("Turn Bluetooth on")) return false;
    }
    run(a, b, 100);
    if (!a.choose("Pair a nearby device") || !b.choose("Pair a nearby device")) return false;
    run(a, b, App::settle_ms + 200);
    if (a.app->stage() != App::Stage::code || b.app->stage() != App::Stage::code) return false;
    a.key(Key::character, 'y');
    b.key(Key::character, 'y');
    run(a, b, 200);
    home(a);
    home(b);
    return a.app->state().book.size() == 1 && b.app->state().book.size() == 1;
}

// Three devices as they come out of setup, in a row: the first and the last
// only meet through the one between them.
struct Row {
    Air air;
    Ether ether;
    Phone a{air, ether, 0x10, Model::pager}, b{air, ether, 0x20, Model::tdeck_plus},
        c{air, ether, 0x30, Model::pager};
    Row() {
        ether.apart = {{&a.mt_radio, &c.mt_radio}, {&a.mc_radio, &c.mc_radio}};
        // Bluetooth stays off: LoRa has to do it.
        for (auto* p : {&a, &b, &c})
            p->link.in_range = false;
    }
    void run(std::uint64_t ms) {
        for (std::uint64_t t = 0; t < ms; t += 20)
            for (auto* p : {&a, &b, &c})
                p->tick(20);
    }
    void start(Phone& p, const char* name) {
        p.tick(10);
        p.key(Key::select);
        p.type(name);
        p.key(Key::select);
        CHECK(p.choose("US"));
        p.key(Key::select);
        CHECK(p.app->view() == App::View::list);
    }
    void all() {
        start(a, "Ann");
        start(b, "Ben");
        start(c, "Cat");
    }
};
inline const Entry* last(const Phone& p) {
    const auto& chat = p.app->chat();
    return chat.size() ? chat.at(chat.size() - 1) : nullptr;
}
inline bool reads(const Phone& p, const char* text) {
    const auto* e = last(p);
    return e && e->text.view() == text;
}
inline void everyone(Phone& p, const char* text) {
    home(p);
    CHECK(p.choose("LongFast"));
    p.type(text);
    p.key(Key::select);
}

inline void use_meshcore(Phone& p, const char* preset) {
    home(p);
    CHECK(p.choose("My network and tags") && p.choose("Region and radio settings") &&
          p.choose("MeshCore:") && p.choose(preset));
    home(p);
}

// Everything on the current page can be brought into view on eight rows, by
// going on past the last choice.
inline void readable(Phone& p, const char* where) {
    const auto shown = [&](std::size_t rows) {
        p.app->set_rows(rows);
        meshable::ui::Screen s{};
        p.app->draw(s);
        std::set<std::string> out;
        for (std::size_t i = 1; i + 1 < s.count; ++i) {
            char t[meshable::ui::line_bytes + 1];
            meshable::ui::plain(s.rows[i].text.data(), t, sizeof t);
            std::string line = t;
            while (!line.empty() &&
                   (line.back() == ' ' || line.back() == 'v' || line.back() == '^'))
                line.pop_back();
            if (line.size() > 2) out.insert(line.substr(1));  // without the cursor
        }
        return out;
    };
    auto whole = shown(15);
    std::set<std::string> seen;
    const auto look = [&] {
        for (const auto& l : shown(8))
            seen.insert(l);
    };
    for (int i = 0; i < 40; ++i)
        p.key(Key::up);
    look();
    for (int i = 0; i < 40; ++i) {
        p.key(Key::down);
        look();
    }
    // A row says a little more at its end while it is the chosen one.
    const auto read = [&](const std::string& line) {
        const auto at = seen.lower_bound(line);
        return at != seen.end() && at->compare(0, line.size(), line) == 0;
    };
    for (const auto& l : whole)
        if (!meshable_test::record(read(l), "readable", __FILE__, __LINE__))
            std::fprintf(stderr, "%s: cannot read \"%s\"\n", where, l.c_str());
    for (int i = 0; i < 40; ++i)
        p.key(Key::up);
}

}  // namespace sim
