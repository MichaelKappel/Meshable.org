// Hours in a mesh (v0.1.251): six whole devices on a channel with airtime,
// collisions and lost frames. Their owners walk about, write, ask for the way,
// restart, switch passing on and Bluetooth, and now and then a radio stops
// answering. Two are paired, and talk over Bluetooth when they are close.
// Whatever happens in between:
//  - a private message is only ever shown to the person it was written to;
//  - nothing is shown twice, and "delivered" is only said of what arrived;
//  - every message comes to an end, and no device keeps sending one frame;
//  - what is stored can be read, and the screen stays sound;
//  - once the trouble is over, everybody reaches everybody again.
// The seed is fixed. MESHABLE_LONG_RUN_HOURS and MESHABLE_LONG_RUN_SEED make
// it longer or different.
#include "check.hpp"
#include "contacts_sim.hpp"
#include "mesh_air.hpp"
#include "meshable/mesh/meshcore_node.hpp"
#include <cstdlib>
#include <map>
#include <memory>
#include <optional>
#include <string>

using namespace sim;

namespace {
constexpr std::uint64_t step_ms = 20, minute = 60 * 1000;
const char* const names[] = {"Ann", "Ben", "Cat", "Dan", "Eve", "Fay"};
constexpr std::size_t people = sizeof names / sizeof *names;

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

struct Walker : Hands<Walker> {
    FakeLink link;
    MemoryStore store;
    MeshRadio &mt_radio, &mc_radio;
    meshable::mesh::Node node;
    meshable::mesh::CoreNode core;
    std::optional<App> app;
    Model model;
    std::uint64_t now = 1000, trouble_until = 0, no_network = 0;  // when none was on, last
    std::uint64_t no_bluetooth = 0;  // was off, or not yet chosen for someone, last
    int x{}, y{};
    std::map<std::string, unsigned> seen;  // every text a chat has shown as received
    Walker(Air& air, MeshAir& mesh, std::size_t i)
        : link(air, static_cast<std::uint8_t>(0x10 + i)),
          mt_radio(mesh.add()),
          mc_radio(mesh.add()),
          node(mt_radio),
          core(mc_radio),
          model(i % 2 ? Model::tdeck_plus : Model::pager) {
        air.links.push_back(&link);
    }
    void boot() {
        app.reset();
        node.stop();
        core.stop();
        app.emplace(link, store, model, Version{0, 1, 251},
                    model == Model::pager ? pager_keys : deck_keys);
        app->attach_lora(&node);
        app->attach_meshcore(&core);
        app->set_first_run_setup(true);
        app->set_rows(model == Model::pager ? 13 : 11);
        app->show();
        app->service(now);
    }
    void home() {
        for (int i = 0; i < 8 && app->view() != App::View::list; ++i)
            key(Key::back);
    }
    App& the_app() { return *app; }
    const App& the_app() const { return *app; }
};

// "c12" is a message to everyone, "p12" one to a person; what comes before the
// colon is the name Meshtastic channels show.
std::string mark_of(const Entry& e) {
    std::string t(e.text.view());
    const auto colon = t.rfind(": ");
    return colon == std::string::npos ? t : t.substr(colon + 2);
}

struct World {
    Air air;
    MeshAir mesh;
    Rng rng;
    bool meshcore;
    std::vector<std::unique_ptr<Walker>> all;
    std::map<std::string, std::pair<std::size_t, std::size_t>> written;  // private: from, to
    std::map<std::string, bool> wrongly;
    unsigned texts{}, privates{}, publics{}, ways{}, restarts{}, faults{}, delivered{}, given_up{};
    unsigned by_bluetooth{};
    unsigned twice{}, strangers{}, unproven{}, endless{}, unreadable{}, unclean{}, repeats{};

    World(bool on_meshcore, std::uint64_t seed) : rng{seed}, meshcore(on_meshcore) {
        mesh.lose = [this](std::size_t, std::size_t, const std::vector<std::uint8_t>&) {
            return rng.below(100) < loss;
        };
        for (std::size_t i = 0; i < people; ++i) {
            all.push_back(std::make_unique<Walker>(air, mesh, i));
            auto& w = *all.back();
            w.link.in_range = false;
            w.boot();
            w.key(Key::select);
            w.type(names[i]);
            w.key(Key::select);
            CHECK(w.choose("US"));
            w.key(Key::select);
            w.home();
            if (on_meshcore) {
                CHECK(w.choose("My network and tags") && w.choose("Region and radio settings") &&
                      w.choose("MeshCore:") && w.choose("USA"));
                w.home();
            }
            place(w, 0, 0);
        }
        reach();
        // Ann and Ben, by the keys they press.
        for (std::size_t i : {0u, 1u})
            CHECK(all[i]->choose("Turn Bluetooth on"));
        run(200);
        for (std::size_t i : {0u, 1u})
            CHECK(all[i]->choose("Pair a nearby device"));
        run(App::settle_ms + 500);
        for (std::size_t i : {0u, 1u}) {
            CHECK(all[i]->app->stage() == App::Stage::code);
            all[i]->key(Key::character, 'y');
        }
        run(500);
        for (std::size_t i : {0u, 1u}) {
            all[i]->home();
            CHECK(all[i]->app->state().book.size() == 1);
        }
    }
    unsigned loss = 8;

    void place(Walker& w, int x, int y) {
        w.x = x;
        w.y = y;
    }
    // Everyone within 100 paces hears each other.
    void reach() {
        mesh.links.clear();
        for (std::size_t i = 0; i < people; ++i)
            for (std::size_t k = 0; k < i; ++k) {
                const int dx = all[i]->x - all[k]->x, dy = all[i]->y - all[k]->y;
                if (dx * dx + dy * dy > 100 * 100) continue;
                mesh.link(all[i]->mt_radio.index, all[k]->mt_radio.index);
                mesh.link(all[i]->mc_radio.index, all[k]->mc_radio.index);
            }
        const int dx = all[0]->x - all[1]->x, dy = all[0]->y - all[1]->y;
        all[0]->link.in_range = all[1]->link.in_range = dx * dx + dy * dy <= 40 * 40;
    }
    void run(std::uint64_t ms) {
        for (std::uint64_t t = 0; t < ms; t += step_ms) {
            mesh.advance(step_ms);
            for (auto& w : all) {
                w->now = mesh.now;
                if (w->trouble_until && mesh.now >= w->trouble_until) {
                    w->trouble_until = 0;
                    for (auto* r : {&w->mt_radio, &w->mc_radio})
                        r->dead = r->faulty = false;
                }
                w->app->service(mesh.now);
            }
            if (mesh.now / step_ms % 50 == 0) look();
        }
    }
    // What everybody's chats hold now, against what was written.
    void look() {
        for (std::size_t i = 0; i < people; ++i) {
            auto& w = *all[i];
            const auto& chat = w.app->chat();
            std::map<std::string, unsigned> now;
            for (std::size_t k = 0; k < chat.size(); ++k) {
                const auto& e = *chat.at(k);
                if (e.direction != Direction::incoming) continue;
                const auto mark = mark_of(e);
                ++w.seen[mark];
                if (++now[mark] == 2) ++twice;
                const auto p = written.find(mark);
                if (p != written.end() && p->second.second != i) ++strangers;
            }
        }
        for (auto& w : all) {
            const auto& chat = w->app->chat();
            // While no network is on, messages wait for one.
            if (w->app->power() != App::Power::on && !w->node.running() && !w->core.running())
                w->no_network = mesh.now;
            if (w->app->power() != App::Power::on) w->no_bluetooth = mesh.now;
            for (std::size_t k = 0; k < chat.size(); ++k) {
                const auto& e = *chat.at(k);
                if (e.direction != Direction::outgoing) continue;
                const auto mark = mark_of(e);
                const auto p = written.find(mark);
                if (e.status == Status::delivered && p != written.end() &&
                    !all[p->second.second]->seen.count(mark))
                    ++unproven;
                auto since = std::max(e.created + Chat::give_up_ms, w->no_network);
                const auto* c = w->app->state().book.find(e.peer);
                if (c && c->paired()) since = std::max(since, w->no_bluetooth);
                if (!Chat::finished(e) && mesh.now > since + 2 * Chat::flight_ms) ++endless;
            }
        }
    }
    // Opens someone's page: from the list, or from the people LoRa has heard.
    bool open(Walker& w, std::size_t who) {
        w.home();
        const std::string row = std::string(1, static_cast<char>(names[who][0])) +
                                static_cast<char>(names[who][1] - 32) + " " + names[who];
        if (w.choose(row.c_str())) return w.app->view() == App::View::contact;
        w.home();
        return w.choose("My network and tags") && w.choose("People nearby") &&
               w.choose(names[who]) && w.app->view() == App::View::contact;
    }
    std::string write(std::size_t from, std::size_t to) {
        auto& w = *all[from];
        const auto mark = "p" + std::to_string(++texts);
        if (open(w, to) && w.choose("Message")) {
            w.type(mark.c_str());
            written[mark] = {from, to};
            w.key(Key::select);
            ++privates;
            w.home();
            return mark;
        }
        w.home();
        return {};
    }
    void to_everyone(Walker& w) {
        w.home();
        if (w.choose(meshcore ? "Public" : "LongFast")) {
            w.type(("c" + std::to_string(++texts)).c_str());
            w.key(Key::select);
            ++publics;
        }
        w.home();
    }
    void something() {
        const std::size_t i = rng.below(people);
        auto& w = *all[i];
        const auto what = rng.below(100);
        if (what < 30) {
            to_everyone(w);
        } else if (what < 65) {
            const std::size_t to = (i + 1 + rng.below(people - 1)) % people;
            write(i, to);
        } else if (what < 75) {
            const std::size_t to = (i + 1 + rng.below(people - 1)) % people;
            if (open(w, to) && w.choose("Show the way")) ++ways;
            w.home();
        } else if (what < 88) {
            place(w, static_cast<int>(rng.below(260)), static_cast<int>(rng.below(120)));
            reach();
        } else if (what < 92) {
            w.home();
            const auto book = w.app->state().book.size();
            const auto number = w.app->node_number();
            look();  // the chats go with a restart
            w.boot();
            ++restarts;
            CHECK(w.app->view() == App::View::list && w.app->state().book.size() == book &&
                  w.app->node_number() == number);
        } else if (what < 95) {
            w.home();
            if (w.choose("My network and tags")) (void)w.choose("Help relay messages");
            w.home();
        } else if (what < 97) {
            // One of the paired two: Bluetooth on or off, or by which network.
            auto& p = *all[rng.below(2)];
            p.home();
            if (rng.below(2))
                (void)p.choose("Turn Bluetooth");
            else if (open(p, &p == all[0].get() ? 1 : 0))
                (void)p.choose("Send by:");
            p.no_bluetooth = mesh.now;
            p.home();
        } else {
            const bool dead = rng.below(2);  // or it only stops answering
            for (auto* r : {&w.mt_radio, &w.mc_radio}) {
                r->dead = dead;
                r->faulty = true;
            }
            w.trouble_until = mesh.now + minute / 2 + rng.below(10 * minute);
            ++faults;
        }
        sound(w);
    }
    void sound(const Walker& w) {
        for (const auto& row : w.screen())
            for (const char c : row) {
                if (!c) break;
                if (c < 32 || c > 126) ++unclean;
            }
        Saved s{};
        if (decode(w.store.bytes.data(), w.store.bytes.size(), s) != Load::ok ||
            s.name != w.app->state().name || s.book.size() != w.app->state().book.size())
            ++unreadable;
    }
    // One device never sends the same frame over and over.
    void count_repeats() {
        for (auto& r : mesh.radios) {
            std::map<std::vector<std::uint8_t>, unsigned> n;
            for (const auto& f : r.sent)
                if (++n[f] == 6) ++repeats;
            r.sent.clear();
        }
    }
    // Every device is well again and in one place: everybody reaches everybody.
    void all_is_well() {
        loss = 0;
        for (auto& w : all) {
            w->trouble_until = mesh.now;
            place(*w, 0, 0);
            w->home();
        }
        reach();
        for (std::size_t i : {0u, 1u}) {
            CHECK(open(*all[i], 1 - i));
            for (int k = 0; k < 4 && !all[i]->shows("Send by: Auto"); ++k)
                CHECK(all[i]->choose("Send by:"));
            all[i]->no_bluetooth = mesh.now;
            all[i]->home();
        }
        // Longer than the longest pause after radio trouble, and until the
        // messages on their way have ended.
        run(20 * minute);
        for (auto& w : all) {
            CHECK(w->app->lora_state() == App::Lora::on);
            if (w->choose("My network and tags") && w->choose("People nearby"))
                CHECK(w->choose("Announce me now"));
            w->home();
            run(10000);
        }
        for (std::size_t i = 0; i < people; ++i)
            for (std::size_t k = 0; k < people; ++k) {
                if (i == k) continue;
                const auto mark = write(i, k);
                CHECK(!mark.empty());
                run(25000);
                const bool there = all[k]->seen.count(mark) != 0;
                const auto& chat = all[i]->app->chat();
                bool said = false;
                for (std::size_t m = 0; m < chat.size(); ++m)
                    said |= mark_of(*chat.at(m)) == mark && chat.at(m)->status == Status::delivered;
                CHECK(there && said);
                if (!there || !said)
                    std::printf("  %s to %s: arrived %d, said so %d\n", names[i], names[k], there,
                                said);
            }
    }
};

void hours(bool meshcore, unsigned n, std::uint64_t seed) {
    World w(meshcore, seed);
    w.run(3 * minute);  // first announcements
    const auto end = w.mesh.now + n * 60 * minute;
    while (w.mesh.now < end) {
        w.something();
        w.run(2000 + w.rng.below(30000));
        if (w.mesh.now / minute % 10 == 0) w.count_repeats();
    }
    w.all_is_well();
    w.count_repeats();
    for (auto& p : w.all) {
        const auto& chat = p->app->chat();
        for (std::size_t k = 0; k < chat.size(); ++k)
            if (chat.at(k)->direction == Direction::outgoing) {
                w.delivered += chat.at(k)->status == Status::delivered;
                w.given_up += chat.at(k)->status == Status::failed;
            }
    }
    w.by_bluetooth = w.all[0]->link.sends + w.all[1]->link.sends;
    CHECK(w.twice == 0);
    CHECK(w.strangers == 0);
    CHECK(w.unproven == 0);
    CHECK(w.endless == 0);
    CHECK(w.unreadable == 0);
    CHECK(w.unclean == 0);
    CHECK(w.repeats == 0);
    // It was a busy time.
    CHECK(w.publics > 5 * n && w.privates > 5 * n && w.ways > 0 && w.restarts > 0 && w.faults > 0 &&
          w.mesh.collisions > 0 && w.by_bluetooth > 0);
    std::printf(
        "%s, %u h: %u to everyone, %u private, %u ways, %u restarts, %u radio faults, "
        "%u collisions, %u Bluetooth sends; at the end %u delivered, %u given up\n",
        meshcore ? "MeshCore" : "Meshtastic", n, w.publics, w.privates, w.ways, w.restarts,
        w.faults, w.mesh.collisions, w.by_bluetooth, w.delivered, w.given_up);
    if (meshable_test::failures)
        std::printf(
            "  seed %llu: twice %u, strangers %u, unproven %u, endless %u, unreadable %u, "
            "unclean %u, repeats %u\n",
            static_cast<unsigned long long>(seed), w.twice, w.strangers, w.unproven, w.endless,
            w.unreadable, w.unclean, w.repeats);
}
}  // namespace

int main() {
    unsigned n = 2;
    std::uint64_t seed = 0x6a09e667f3bcc909ull;
    if (const char* e = std::getenv("MESHABLE_LONG_RUN_HOURS"))
        n = static_cast<unsigned>(std::max(1, std::atoi(e)));
    if (const char* e = std::getenv("MESHABLE_LONG_RUN_SEED"))
        seed ^= std::strtoull(e, nullptr, 0) * 0x9e3779b97f4a7c15ull;
    hours(false, n, seed);
    hours(true, n, seed);
    return meshable_test::summary("long run");
}
