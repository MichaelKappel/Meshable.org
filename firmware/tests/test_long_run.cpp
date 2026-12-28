// Hours in a mesh (v0.1.251): six whole devices on a channel with airtime,
// collisions and lost frames. Their owners walk about, write, ask for the way,
// restart, switch passing on and Bluetooth, and now and then a radio stops
// answering. Two are paired, and talk over Bluetooth when they are close. Three
// have an SD card in them, which keeps their conversations over a restart. Ann,
// Ben and Cat have a channel of their own: a private MeshCore channel beside
// the public one, and in a third world a private Meshtastic network instead of
// it, whose packets the others can pass on but not read.
// Whatever happens in between:
//  - a private message is only ever shown to the person it was written to, and
//    what is said in the private channel only to its members, in that channel;
//  - nothing is shown twice, and "delivered" is only said of what arrived;
//  - every message comes to an end, and no device keeps sending one frame;
//  - what is stored can be read, and the screen stays sound;
//  - a card brings the conversations back as they were, and sends nothing;
//  - a device that has been told the time knows when each message came, also
//    after a restart, and stamps its MeshCore messages with it;
//  - a place is only ever known to those its owner chose, was really theirs at
//    the time it says, as exact as they chose, and none goes out after the end
//    of a sharing or a restart (v0.1.255);
//  - once the trouble is over, everybody reaches everybody again.
// The seed is fixed. MESHABLE_LONG_RUN_HOURS and MESHABLE_LONG_RUN_SEED make
// it longer or different.
#include "check.hpp"
#include "contacts_sim.hpp"
#include "kept_card.hpp"
#include "mesh_air.hpp"
#include "meshable/clock/clock.hpp"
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
constexpr std::uint32_t first_second = 1798300000u;  // the true time when a run begins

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
    MemoryStore own;
    CardFiles card;
    const bool has_card;
    std::optional<CardSlot> slot;
    MeshRadio &mt_radio, &mc_radio;
    meshable::mesh::Node node;
    meshable::mesh::CoreNode core;
    meshable::clocks::Clock clock;  // a Pager's chip keeps it over every restart
    std::optional<App> app;
    Model model;
    std::uint64_t now = 1000, trouble_until = 0, no_network = 0;  // when none was on, last
    std::uint64_t no_bluetooth = 0;  // was off, or not yet chosen for someone, last
    int x{}, y{};
    bool indoors{};
    // Where they have been, and until when whom they let know: place, bits.
    std::vector<std::pair<std::uint64_t, meshable::places::Point>> trail;
    struct Allowed {
        std::size_t who;  // 100: their private network
        unsigned bits;
        std::uint64_t from, until;
    };
    std::vector<Allowed> allowed;
    // Where they live, if they hide it, and every meeting point they told.
    std::optional<meshable::places::Point> lives;
    struct Point {
        std::size_t who;
        meshable::places::Meeting what;
    };
    std::vector<Point> points;
    bool had_time{};
    std::map<std::string, unsigned> seen;  // every text a chat has shown as received
    Walker(Air& air, MeshAir& mesh, std::size_t i)
        : link(air, static_cast<std::uint8_t>(0x10 + i)),
          has_card(i % 2 == 0),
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
        for (auto& a : allowed)
            a.until = std::min(a.until, now);  // a restart ends every sharing
        slot.emplace(own, has_card ? &card : nullptr);
        app.emplace(link, slot->ids, model, Version{0, 1, 252},
                    model == Model::pager ? pager_keys : deck_keys);
        app->attach_lora(&node);
        app->attach_meshcore(&core);
        app->attach_clock(&clock);
        app->attach_places(nullptr);
        app->set_first_run_setup(true);
        app->set_rows(model == Model::pager ? 13 : 11);
        app->show();
        service();
        service();
    }
    void service() {
        app->service(now);
        slot->step();
    }
    void home() {
        for (int i = 0; i < 8 && app->view() != App::View::list; ++i)
            key(Key::back);
    }
    App& the_app() { return *app; }
    const App& the_app() const { return *app; }
};

// "c12" is a message to everyone, "g12" one to the group, "p12" one to a person;
// what comes before the
// colon is the name Meshtastic channels show.
std::string mark_of(const Entry& e) {
    std::string t(e.text.view());
    const auto colon = t.rfind(": ");
    return colon == std::string::npos ? t : t.substr(colon + 2);
}

// Ann, Ben and Cat.
constexpr bool member(std::size_t i) {
    return i < 3;
}

struct World {
    Air air;
    MeshAir mesh;
    Rng rng;
    bool meshcore, group{};
    unsigned in_group{};
    std::vector<std::unique_ptr<Walker>> all;
    std::map<std::string, std::pair<std::size_t, std::size_t>> written;  // private: from, to
    std::map<std::string, bool> wrongly;
    unsigned texts{}, privates{}, publics{}, ways{}, restarts{}, faults{}, delivered{}, given_up{};
    unsigned by_bluetooth{};
    unsigned twice{}, strangers{}, unproven{}, endless{}, unreadable{}, unclean{}, repeats{},
        lost{}, mistimed{}, told{}, dated{};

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
    // Its own dice, so that the rest of a run stays what it was.
    Rng dice{0x3c6ef372fe94f82bull};
    unsigned shared{}, seen_places{}, betrayed{}, misplaced{};
    unsigned seen_points{}, near_home{};

    // Two of the six hide where they live, one with a card and one without.
    void hide(std::size_t i) {
        auto& w = *all[i];
        place(w, 130, 60);
        w.indoors = false;
        CHECK(w.choose("Places and map"));
        run(3000);
        CHECK(w.choose("Where am I?") && w.choose("Hide my place around here") &&
              w.shows("Home zone: others get the region."));
        w.lives = w.trail.back().second;
        w.home();
        place(w, 0, 0);
        reach();
    }
    // A meeting point for somebody, moved now and then, or taken back.
    void meet() {
        const std::size_t i = dice.below(people), to = (i + 1 + dice.below(people - 1)) % people;
        auto& w = *all[i];
        auto& host = w.app->place_host();
        const bool everyone = group && !meshcore && member(i) && dice.below(3) == 0;
        meshable::places::Meeting m{};
        m.call(std::array<const char*, 3>{"Mill", "Car", "Camp 2"}[dice.below(3)]);
        if (dice.below(5)) m.at = on_earth(static_cast<int>(dice.below(260)), 7);
        for (std::size_t k = 0; k < host.place_people(); ++k) {
            const auto p = host.place_person(k);
            if (p.group ? !everyone : everyone || std::string(p.name) != names[to]) continue;
            if (host.tell(p.id, m)) w.points.push_back({everyone ? 100 : to, m});
        }
        w.service();  // the main loop puts it on the card
    }
    void look_at_points() {
        for (std::size_t k = 0; k < people; ++k) {
            PlaceHost::Told known[8];
            const auto n = all[k]->app->place_host().meetings(known, 8);
            for (std::size_t j = 0; j < n; ++j) {
                ++seen_points;
                bool said = false;
                for (std::size_t i = 0; i < people; ++i)
                    for (const auto& p : all[i]->points)
                        said |= known[j].from.view() == names[i] &&
                                (p.who == k || (p.who == 100 && member(k))) &&
                                std::strcmp(p.what.name, known[j].what.name) == 0 &&
                                meshable::places::distance(p.what.at, known[j].what.at) < 2;
                betrayed += !said;
            }
        }
    }

    // One pace is ten metres.
    static meshable::places::Point on_earth(int x, int y) {
        return {418781000 + y * 900, -876298000 + x * 1200};
    }
    std::size_t number_of(const Contact& c) const {
        for (std::size_t i = 0; i < people; ++i)
            if (c.card.name.view() == names[i]) return i;
        return people;
    }
    // One owner lets one other know where they are, or everyone in their
    // private network, through the pages.
    void share() {
        const std::size_t i = dice.below(people), to = (i + 1 + dice.below(people - 1)) % people;
        auto& w = *all[i];
        w.indoors = dice.below(4) == 0;
        const bool everyone = group && !meshcore && member(i) && dice.below(3) == 0;
        bool ok = false;
        if (everyone) {
            w.home();
            ok = w.choose("Places and map") && w.choose("Share my place") &&
                 w.choose("everyone on it");
        } else if (open(w, to)) {
            ok = (w.choose("Where they are") || w.choose("Places")) &&
                 w.choose("Share my place with them");
        }
        const unsigned bits = std::array<unsigned, 3>{32, 15, 13}[dice.below(3)];
        const bool live = !meshcore && w.node.running();
        if (ok && live) {
            ok = w.choose(bits == 32   ? "Exactly"
                          : bits == 15 ? "The area"
                                       : "The region") &&
                 w.choose(dice.below(2) ? "For 1 hour" : "Once, now");
            // The radio stopped in that moment: it goes as a message.
            if (w.shows("Sent as a message"))
                w.allowed.push_back({to, bits, mesh.now, mesh.now + Chat::give_up_ms});
            const auto* s = ok && !w.shows("Four sharings") ? &w.app->place_data().shares : nullptr;
            if (s && s->size()) {
                std::uint64_t until = 0;
                for (std::size_t k = 0; s->at(k); ++k)
                    until = std::max(until, s->at(k)->until);
                w.allowed.push_back({everyone ? 100 : to, bits, mesh.now, until});
                ++shared;
            }
        } else if (ok) {
            // As a message: it needs a place to put into it.
            for (int k = 0; k < 3; ++k)
                run(1000);
            w.allowed.push_back({to, bits, mesh.now, mesh.now + Chat::give_up_ms});
            shared += w.choose(bits == 32 ? "Exactly" : bits == 15 ? "The area" : "The region");
        }
        if (dice.below(3)) w.home();
    }
    // Everything anybody knows of another's place, against the truth.
    void look_at_places() {
        for (std::size_t k = 0; k < people; ++k) {
            const auto& app = *all[k]->app;
            const auto& book = app.state().book;
            for (std::size_t n = 0; n < book.size(); ++n) {
                const auto i = number_of(*book.at(n));
                const auto* seen = app.place_data().people.find(book.at(n)->card.id);
                if (!seen || i == people) continue;
                ++seen_places;
                bool may = false, right = false;
                const auto& owner = *all[i];
                // Nothing ever says exactly where they are around where they live.
                constexpr unsigned region = 13;
                if (owner.lives && !seen->about_m &&
                    meshable::places::distance(*owner.lives, seen->at) < 395)
                    ++betrayed;
                // It can be a few minutes on its way: frames get lost; and a
                // message waits for its receiver, so the page says "told".
                const std::uint64_t way = seen->told ? Chat::give_up_ms : 5 * minute;
                for (const auto& a : owner.allowed) {
                    if (a.who != k && (a.who != 100 || !member(k))) continue;
                    if (seen->when + 2000 < a.from || seen->when > a.until + way) continue;
                    may = true;
                    for (std::size_t t = 0; t < owner.trail.size(); ++t) {
                        const auto left =
                            t + 1 < owner.trail.size() ? owner.trail[t + 1].first : mesh.now;
                        // What is sent may itself be a minute old.
                        if (left + meshable::contacts::Shares::fresh_ms + way < seen->when ||
                            owner.trail[t].first > seen->when + 2000)
                            continue;
                        // At home it is the region; near the edge of that zone, which
                        // only their device knows, it is either.
                        const auto& spot = owner.trail[t].second;
                        const double off =
                            owner.lives ? meshable::places::distance(*owner.lives, spot) : 1e9;
                        near_home += off < 395;
                        for (const unsigned bits : {a.bits, std::min(a.bits, region)}) {
                            if (bits == a.bits ? off < 395 && a.bits > region : off > 805) continue;
                            const auto was = meshable::places::coarse(spot, bits);
                            right |= meshable::places::distance(was, seen->at) < 2 &&
                                     seen->about_m == meshable::places::about_m(bits);
                        }
                    }
                }
                betrayed += !may;
                misplaced += may && !right;
            }
        }
    }

    std::uint32_t truth(std::uint64_t at) const {
        return first_second + static_cast<std::uint32_t>(at / 1000);
    }
    // A device that knows the time is right about all of this, to the second
    // or two that come from counting in whole ones.
    void look_at_clocks() {
        const auto off = [](std::uint32_t a, std::uint32_t b) { return a > b ? a - b : b - a; };
        for (auto& w : all) {
            const bool knows = w->clock.known();
            if (knows && off(w->clock.at(mesh.now), truth(mesh.now)) > 1) ++mistimed;
            // No stamp is used twice, so several in a row run a little ahead.
            const auto stamp = w->core.clock_now(), now = truth(mesh.now);
            if (knows && w->core.running() && (stamp + 2 < now || stamp > now + 30)) ++mistimed;
            const auto& chat = w->app->chat();
            for (std::size_t k = 0; k < chat.size(); ++k) {
                const auto& e = *chat.at(k);
                if (e.when && e.when > truth(mesh.now) + 1) ++mistimed;
                if (e.earlier) continue;
                if (knows ? off(e.when, truth(e.created)) > 2 : e.when != 0 && !w->had_time)
                    ++mistimed;
                dated += e.when != 0;
            }
        }
    }
    // Someone connects a device to a computer, or a stranger with GPS passes
    // by; one that lies is not believed by those who know better.
    void tell_the_time() {
        auto& w = *all[rng.below(people)];
        const auto how = rng.below(3);
        if (how == 0) {
            CHECK(w.clock.set(meshable::clocks::Source::computer, truth(mesh.now), mesh.now));
        } else if (how == 1) {
            (void)w.clock.heard(0x1111, truth(mesh.now), mesh.now);
        } else if (w.clock.known()) {
            CHECK(!w.clock.heard(0x6666, truth(mesh.now) + 7200, mesh.now));
            return;
        } else {
            return;
        }
        w.had_time = true;
        w.service();
        ++told;
    }

    void place(Walker& w, int x, int y) {
        w.x = x;
        w.y = y;
        w.trail.emplace_back(mesh.now, on_earth(x, y));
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
                if (mesh.now % 1000 < step_ms && !w->indoors && w->app->finder().wanted(mesh.now)) {
                    meshable::clocks::Fix fix{};
                    fix.at = w->trail.back().second;
                    fix.about_m = 8;
                    fix.satellites = 9;
                    w->app->finder().take(fix, mesh.now);
                }
                w->service();
            }
            if (mesh.now / step_ms % 50 == 0) look();
        }
    }
    // What everybody's chats hold now, against what was written.
    void look() {
        look_at_clocks();
        look_at_places();
        look_at_points();
        for (std::size_t i = 0; i < people; ++i) {
            auto& w = *all[i];
            const auto& chat = w.app->chat();
            std::map<std::string, unsigned> now;
            for (std::size_t k = 0; k < chat.size(); ++k) {
                const auto& e = *chat.at(k);
                if (e.direction != Direction::incoming) continue;
                const auto mark = mark_of(e);
                ++w.seen[mark];
                // The same place may come again.
                if (mark[0] != '4' && mark != "taken back" && ++now[mark] == 2) ++twice;
                const auto p = written.find(mark);
                if (p != written.end() && p->second.second != i) ++strangers;
                if (mark[0] == 'g' && (!member(i) || !groups(e.peer))) ++strangers;
                if (mark[0] == 'c' && meshcore && e.peer != App::everyone_id()) ++strangers;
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
    bool groups(const DeviceId& chat) const {
        return App::is_channel(chat) && App::private_slot(App::channel_slot(chat)) == meshcore;
    }
    void announce(Walker& w) {
        w.home();
        if (w.choose("My network and tags") && w.choose("People nearby"))
            CHECK(w.choose("Announce me now"));
        w.home();
    }
    // Everybody has everybody in their list. Who moves to a private network is
    // reached by those who heard them before, and by nobody else.
    void get_to_know() {
        bool all_known = false;
        for (int round = 0; round < 8 && !all_known; ++round) {
            all_known = true;
            for (std::size_t i = 0; i < people; ++i)
                for (std::size_t k = 0; k < people; ++k)
                    if (i != k && !open(*all[i], k)) all_known = false;
            for (auto& w : all) {
                w->home();
                if (all_known) continue;
                announce(*w);
                run(10000);
            }
        }
        CHECK(all_known);
    }
    // Everyone is still together, so the invitations arrive.
    void make_the_group() {
        get_to_know();
        auto& ann = *all[0];
        ann.home();
        CHECK(ann.choose("My network and tags"));
        if (meshcore) {
            CHECK(ann.choose("MeshCore channels"));
            ann.key(Key::down);
            ann.type("Team");
            ann.key(Key::select);
            CHECK(ann.app->view() == App::View::channel);
        } else {
            CHECK(ann.choose("Start a private network") && ann.choose("Yes, for all Meshtastic"));
        }
        for (std::size_t i = 1; i < people; ++i) {
            if (!member(i)) continue;
            CHECK(open(ann, i));
            CHECK(ann.choose(meshcore ? "Invite to my channel" : "Invite to my network") &&
                  ann.choose(meshcore ? "Team" : "Yes, send the invitation"));
            auto& guest = *all[i];
            for (int k = 0; k < 20 && !guest.shows("Join their"); ++k) {
                run(minute / 4);
                CHECK(open(guest, 0));
            }
            CHECK(guest.choose(meshcore ? "Join their channel Team" : "Join their network"));
            if (!meshcore) CHECK(guest.choose("Join") && guest.shows("Joined the network."));
            guest.home();
            CHECK(guest.choose(channel_name(true)));
            guest.home();
        }
        ann.home();
        group = true;
    }
    const char* channel_name(bool own) const {
        return own ? (meshcore ? "Team" : "Ann") : (meshcore ? "Public" : "LongFast");
    }
    // A log as it comes back: what was still on its way is not sent.
    static std::vector<std::string> when(const Walker& w) {
        std::vector<std::string> v;
        for (std::size_t k = 0; k < w.app->chat().size(); ++k)
            v.push_back(std::to_string(w.app->chat().at(k)->when));
        return v;
    }
    static std::vector<std::string> log(const Walker& w) {
        std::vector<std::string> v;
        const auto& chat = w.app->chat();
        for (std::size_t k = 0; k < chat.size(); ++k) {
            const auto& e = *chat.at(k);
            const auto state =
                Chat::finished(e) || e.direction == Direction::incoming ? e.status : Status::failed;
            v.push_back(std::to_string(static_cast<int>(state)) + (e.unread ? "new " : " ") +
                        (e.proven ? "proven " : "") + std::string(e.text.view()));
        }
        return v;
    }
    // Opens someone's page: from the list, or from the people LoRa has heard.
    bool open(Walker& w, std::size_t who) {
        w.home();
        const std::string row = std::string(1, static_cast<char>(names[who][0])) +
                                static_cast<char>(names[who][1] - 32) + " " + names[who];
        if (!w.choose(row.c_str())) {
            w.home();
            if (!w.choose("My network and tags") || !w.choose("People nearby") ||
                !w.choose(row.c_str()))
                return false;
        }
        if (w.app->view() == App::View::chat) w.key(Key::back);
        return w.app->view() == App::View::contact;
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
    // To the group, by a member, if there is one; on Meshtastic its members have
    // no other channel.
    std::string to_everyone(std::size_t from) {
        auto& w = *all[from];
        const bool own = group && member(from) && (!meshcore || rng.below(2));
        const auto mark = (own ? "g" : "c") + std::to_string(++texts);
        w.home();
        if (w.choose(channel_name(own))) {
            w.type(mark.c_str());
            w.key(Key::select);
            ++(own ? in_group : publics);
        }
        w.home();
        return mark;
    }
    void something() {
        if (dice.below(8) == 0) share();
        if (dice.below(12) == 0) meet();
        if (rng.below(25) == 0) tell_the_time();
        const std::size_t i = rng.below(people);
        auto& w = *all[i];
        const auto what = rng.below(100);
        if (what < 30) {
            to_everyone(i);
        } else if (what < 65) {
            const std::size_t to = (i + 1 + rng.below(people - 1)) % people;
            write(i, to);
        } else if (what < 75) {
            const std::size_t to = (i + 1 + rng.below(people - 1)) % people;
            if (open(w, to) && w.choose("Show the way")) ++ways;
            w.home();
        } else if (what < 88) {
            place(w, static_cast<int>(rng.below(260)), static_cast<int>(rng.below(120)));
            if (w.lives && dice.below(3) == 0) place(w, 130 + static_cast<int>(dice.below(9)), 60);
            reach();
        } else if (what < 92) {
            w.home();
            const auto book = w.app->state().book.size();
            const auto number = w.app->node_number();
            look();  // without a card the chats go with a restart
            const auto before = log(w), times = when(w);
            w.slot->step();
            // A T-Deck Plus that had no power has to be told the time again.
            if (w.model == Model::tdeck_plus && rng.below(2)) {
                w.clock = {};
                w.had_time = false;
            }
            w.boot();
            ++restarts;
            if (log(w) != (w.has_card ? before : std::vector<std::string>{})) ++lost;
            if (w.has_card && when(w) != times) ++mistimed;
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
    void sound(Walker& w) {
        for (const auto& row : w.screen())
            for (const char c : row) {
                if (!c) break;
                if (c < 32 || c > 126) ++unclean;
            }
        Saved s{};
        if (w.slot->ids.load(s) != StoreRead::ok || s.name != w.app->state().name ||
            s.book.size() != w.app->state().book.size())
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
            announce(*w);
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
        for (std::size_t i = 0; group && i < people; ++i) {
            if (!member(i)) continue;
            auto mark = to_everyone(i);
            while (mark[0] != 'g')
                mark = to_everyone(i);
            run(25000);
            for (std::size_t k = 0; k < people; ++k)
                if (k != i) CHECK((all[k]->seen.count(mark) != 0) == member(k));
        }
    }
};

void hours(bool meshcore, bool group, unsigned n, std::uint64_t seed) {
    World w(meshcore, seed);
    w.run(3 * minute);  // first announcements
    for (const std::size_t i : {0u, 3u})
        w.hide(i);
    if (group) w.make_the_group();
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
    CHECK(w.lost == 0);
    CHECK(w.mistimed == 0 && w.told > 0 && w.dated > 0);
    CHECK(w.betrayed == 0 && w.misplaced == 0);
    CHECK(w.shared > 2 * n && w.seen_places > 0 && w.seen_points > 0 && w.near_home > 0);
    // It was a busy time.
    CHECK((w.in_group > n) == group);
    CHECK(w.publics > 5 * n && w.privates > 5 * n && w.ways > 0 && w.restarts > 0 && w.faults > 0 &&
          w.mesh.collisions > 0 && w.by_bluetooth > 0);
    std::printf(
        "%s, %u h: %u to everyone, %u to the group, %u private, %u ways, %u restarts, %u radio "
        "faults, "
        "%u collisions, %u Bluetooth sends, %u places shared; at the end %u delivered, %u given "
        "up\n",
        meshcore ? "MeshCore" : "Meshtastic", n, w.publics, w.in_group, w.privates, w.ways,
        w.restarts, w.faults, w.mesh.collisions, w.by_bluetooth, w.shared, w.delivered, w.given_up);
    if (meshable_test::failures)
        std::printf(
            "  seed %llu: twice %u, strangers %u, unproven %u, endless %u, unreadable %u, "
            "unclean %u, repeats %u, lost %u, mistimed %u, betrayed %u, misplaced %u\n",
            static_cast<unsigned long long>(seed), w.twice, w.strangers, w.unproven, w.endless,
            w.unreadable, w.unclean, w.repeats, w.lost, w.mistimed, w.betrayed, w.misplaced);
}
}  // namespace

int main() {
    unsigned n = 2;
    std::uint64_t seed = 0x6a09e667f3bcc909ull;
    if (const char* e = std::getenv("MESHABLE_LONG_RUN_HOURS"))
        n = static_cast<unsigned>(std::max(1, std::atoi(e)));
    if (const char* e = std::getenv("MESHABLE_LONG_RUN_SEED"))
        seed ^= std::strtoull(e, nullptr, 0) * 0x9e3779b97f4a7c15ull;
    hours(false, false, n, seed);
    hours(false, true, n, seed);
    hours(true, true, n, seed);
    return meshable_test::summary("long run");
}
