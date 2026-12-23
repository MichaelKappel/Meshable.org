// Random-input ("monkey") test of the whole contacts app (v0.1.241). Three
// devices share simulated Bluetooth and LoRa air, each with a Meshtastic and
// a MeshCore node attached. A fixed-seed generator presses keys, types
// characters, lets time pass, moves devices out of range, refuses saves and
// reboots devices from their stored record. After every step the screen and
// the stored record must stay sound:
//  - every row is printable text, NUL-terminated, at most one row has focus;
//  - the screen never has more rows than the device shows;
//  - whatever the store holds decodes (persist never writes a bad record);
//  - a reboot comes back with the identity and contacts it had in memory;
//  - Back always leads home, to the contact list or first-run setup.
// The seed is fixed, so a failure replays exactly; MESHABLE_MONKEY_STEPS
// raises the step count and MESHABLE_MONKEY_SEED picks another walk for a
// longer local run.
#include "check.hpp"
#include "contacts_sim.hpp"
#include "meshable/mesh/meshcore_node.hpp"
#include "meshable/mesh/node.hpp"
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <optional>

using namespace sim;
namespace mesh = meshable::mesh;

namespace {
struct Rng {
    std::uint64_t s;
    std::uint64_t next() noexcept {
        s ^= s << 13;
        s ^= s >> 7;
        s ^= s << 17;
        return s;
    }
    unsigned below(unsigned n) noexcept { return static_cast<unsigned>(next() % n); }
};

// LoRa air: a frame reaches every other radio on the same frequency and sync
// word that is switched on and in range.
struct Ether;
struct AirRadio final : mesh::LoRaRadio {
    Ether* ether{};
    mesh::meshtastic::LoRaParams p{};
    bool on{}, in_range{true};
    std::deque<Frame> inbox;
    int done{};
    bool configure(const mesh::meshtastic::LoRaParams& lp) noexcept override {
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
bool AirRadio::transmit(const std::uint8_t* d, std::size_t n) noexcept {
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

struct Phone {
    FakeLink link;
    MemoryStore store;
    AirRadio mt_radio, mc_radio;
    mesh::Node node{mt_radio};
    mesh::CoreNode core{mc_radio};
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
    void tick(std::uint64_t ms) {
        now += ms;
        app->service(now);
    }
    void key(Key k, char c = 0) {
        app->input(k, c, now);
        app->service(now);
    }
};

const char typed[] = "yYnN0123456789 abcdefghijklmnopqrstuvwxyz#.-_!?ABCXYZ";

void random_step(Rng& r, Phone& d) {
    const unsigned pick = r.below(100);
    if (pick < 22) {
        d.key(Key::down);
    } else if (pick < 34) {
        d.key(Key::up);
    } else if (pick < 58) {
        d.key(Key::select);
    } else if (pick < 68) {
        d.key(Key::back);
    } else if (pick < 72) {
        d.key(Key::erase);
    } else if (pick < 84) {
        d.key(Key::character, typed[r.below(sizeof typed - 1)]);
    } else if (pick < 96) {
        d.tick(10 + r.below(3000));
    } else if (pick < 98) {
        d.link.in_range = !d.link.in_range;
        d.mt_radio.in_range = d.mc_radio.in_range = d.link.in_range;
    } else if (r.below(10) == 0) {  // rare: storage refuses (or accepts again)
        d.store.fail_save = !d.store.fail_save;
        if (d.store.fail_save) d.diverged = true;
    }
}

bool focused(const App::Rows& rows, int& count) {
    count = 0;
    for (const auto& row : rows)
        if (row[0] == '>') ++count;
    return count <= 1;
}
bool clean(const App::Rows& rows) {
    for (const auto& row : rows) {
        bool end = false;
        for (const char c : row) {
            if (!c)
                end = true;
            else if (end || c < 32 || c > 126)
                return false;
        }
        if (!end) return false;
    }
    return true;
}

struct Snapshot {
    bool identity{};
    DeviceId id{};
    Name name{};
    std::size_t contacts{};
};
Snapshot of(const Saved& saved) {
    return {saved.has_identity, saved.id, saved.name, saved.book.size()};
}

// Sound screen and store after a step; counts (not repeats) each kind of failure.
struct Invariants {
    unsigned dirty{}, focus{}, rows{}, store{}, book{};
    void check(const Phone& d) {
        App::Rows rows_text{};
        d.app->draw(rows_text);
        int n = 0;
        if (!clean(rows_text)) ++dirty;
        if (!focused(rows_text, n)) ++focus;
        meshable::ui::Screen screen{};
        d.app->draw(screen);
        if (screen.count > d.app->rows()) ++rows;
        if (!d.store.bytes.empty()) {
            Saved s{};
            if (decode(d.store.bytes.data(), d.store.bytes.size(), s) != Load::ok) ++store;
        }
        if (d.app->state().book.size() > ContactBook::capacity) ++book;
    }
    bool ok() const { return !dirty && !focus && !rows && !store && !book; }
};
}  // namespace

int main() {
    unsigned steps = 30000;
    if (const char* env = std::getenv("MESHABLE_MONKEY_STEPS"))
        steps = static_cast<unsigned>(std::atoi(env));
    Air air;
    Ether ether;
    std::vector<std::unique_ptr<Phone>> phones;
    phones.push_back(std::make_unique<Phone>(air, ether, 0x10, Model::pager));
    phones.push_back(std::make_unique<Phone>(air, ether, 0x20, Model::tdeck_plus));
    phones.push_back(std::make_unique<Phone>(air, ether, 0x30, Model::pager));
    Rng r{0x6a09e667f3bcc909ull};
    if (const char* env = std::getenv("MESHABLE_MONKEY_SEED"))
        r.s ^= std::strtoull(env, nullptr, 0) * 0x9e3779b97f4a7c15ull;
    Invariants inv;
    unsigned views_seen = 0, reboots_checked = 0, reboots_same = 0;
    for (unsigned step = 0; step < steps; ++step) {
        auto& d = *phones[r.below(static_cast<unsigned>(phones.size()))];
        if (r.below(400) == 0) {
            // Reboot from the stored record: the identity and contacts the
            // device had in memory come back (unless a save was refused).
            const auto before = of(d.app->state());
            const bool comparable = !d.diverged;
            d.boot();
            d.tick(10);
            if (comparable && before.identity) {
                ++reboots_checked;
                const auto& s = d.app->state();
                if (s.has_identity && s.id == before.id && s.name == before.name &&
                    s.book.size() == before.contacts)
                    ++reboots_same;
            }
        } else {
            random_step(r, d);
        }
        // Everyone else's clock moves too, so radio and Bluetooth traffic flows.
        for (auto& o : phones)
            if (o.get() != &d) o->tick(5);
        inv.check(d);
        views_seen |= 1u << static_cast<unsigned>(d.app->view());
    }
    CHECK(inv.dirty == 0);
    CHECK(inv.focus == 0);
    CHECK(inv.rows == 0);
    CHECK(inv.store == 0);
    CHECK(inv.book == 0);
    // The walk got somewhere: several screens visited, at least one reboot checked.
    unsigned distinct = 0;
    for (unsigned v = views_seen; v; v &= v - 1)
        ++distinct;
    CHECK(distinct >= 5);
    CHECK(reboots_checked > 0 && reboots_same == reboots_checked);
    // Back always leads home.
    for (auto& p : phones) {
        p->store.fail_save = false;
        for (int i = 0; i < 30; ++i) {
            p->key(Key::back);
            p->tick(50);
        }
        const auto v = p->app->view();
        CHECK(v == App::View::list || v == App::View::setup);
    }
    std::size_t contacts = 0;
    unsigned lora_rx = 0, core_rx = 0, bt_sends = 0;
    for (auto& p : phones) {
        contacts += p->app->state().book.size();
        lora_rx += p->node.stats().received;
        core_rx += p->core.stats().received;
        bt_sends += p->link.sends;
    }
    std::printf(
        "monkey: %u steps, %u screens, %u reboots checked, %zu contacts, BT sends %u, "
        "Meshtastic rx %u, MeshCore rx %u\n",
        steps, distinct, reboots_checked, contacts, bt_sends, lora_rx, core_rx);
    return meshable_test::summary("app_monkey");
}
