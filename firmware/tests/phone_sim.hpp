#pragma once
// A whole simulated device for contacts host tests: Bluetooth from
// contacts_sim.hpp plus a Meshtastic and a MeshCore node on shared LoRa air.
#include "contacts_sim.hpp"
#include "meshable/mesh/meshcore_node.hpp"
#include "meshable/mesh/node.hpp"
#include <cstring>
#include <deque>
#include <optional>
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
    bool configure(const meshable::mesh::meshtastic::LoRaParams& lp) noexcept override {
        ++starts;
        p = lp;
        on = true;
        return true;
    }
    bool transmit(const std::uint8_t* d, std::size_t n) noexcept override;
    bool channel_busy() noexcept override { return false; }
    Event poll(Frame& out) noexcept override {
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
};
inline bool AirRadio::transmit(const std::uint8_t* d, std::size_t n) noexcept {
    if (!on) return false;
    ++done;
    for (auto* r : ether->radios)
        if (r != this && r->on && in_range && r->in_range && r->p.frequency_hz == p.frequency_hz &&
            r->p.sync_word == p.sync_word && r->inbox.size() < 32) {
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
    std::optional<App> app;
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
    void boot() {
        app.reset();
        store.fail_save = diverged = false;  // storage works again after a restart
        node.stop();
        core.stop();
        app.emplace(link, store, model, Version{0, 1, 241},
                    model == Model::pager ? pager_keys : deck_keys);
        app->attach_lora(&node);
        app->attach_meshcore(&core);
        app->set_first_run_setup(true);
        app->set_rows(model == Model::pager ? 13 : 11);
        app->show();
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

}  // namespace sim
