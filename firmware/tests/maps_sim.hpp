#pragma once
// Devices with cards, Wi-Fi and maps for host tests (v0.1.258): the parts alone,
// and two whole devices that are worked from their pages.
#include "check.hpp"
#include "map_card.hpp"
#include "net_sim.hpp"
#include "places_sim.hpp"
#include "street_service.hpp"
#include <memory>

namespace sim {
namespace map = meshable::map;

// What a device has for maps, and the card service that works for it.
struct Maps {
    MapCard card;
    map::Viewer viewer;
    map::Passing pass;
    SimNet net;
    meshable::places::Way way;
    meshable::places::WayKeeper ways;
    explicit Maps(Street& s) : net(s) {
        pass.mover.attach(&net, &pass.share, &pass.streets);
        ways.attach(&way);
        in();
    }
    void in() {
        viewer.card_in();
        pass.share.card_in();
        pass.streets.card_in();
        ways.card_in();
    }
    void out() {
        viewer.card_out();
        pass.share.card_out();
        pass.streets.card_out();
        pass.copy.card_out();
        ways.card_out();
    }
    void work(std::uint64_t now) {
        net.tick();
        if (viewer.take()) {
            viewer.work(card);
            viewer.done();
        } else if (pass.share.take(now)) {
            pass.share.work(card);
            pass.share.done();
        } else if (pass.streets.take(now)) {
            pass.streets.work(card);
            pass.streets.done();
        } else if (ways.take(now)) {
            ways.work(card);
            ways.done();
        }
        CHECK(card.closed());
    }
    map::Shelf shelf() {
        map::Shelf s;
        viewer.changed();
        for (int i = 0; i < 20; ++i)
            if (viewer.take()) {
                viewer.work(card);
                viewer.done();
            }
        viewer.shelf(s);
        return s;
    }
};
// Without an app around it.
struct Bare : Maps {
    std::uint64_t now{1000};
    bool free{true};
    using Maps::Maps;
    void step(std::uint64_t ms = 50) {
        now += ms;
        work(now);
        pass.mover.service(now, free);
    }
    map::Mover& m() { return pass.mover; }
};
struct MapDevice {
    Phone& phone;
    Maps maps;
    contacts::Store& own;  // the device's own memory
    MapDevice(Phone& p, Street& s, contacts::Store& store) : phone(p), maps(s), own(store) {
        attach();
    }
    void attach() {
        phone.app->attach_places(&maps.viewer);
        phone.app->attach_passing(&maps.pass, &own);
        phone.app->attach_ways(&maps.ways);
    }
    void tick(std::uint64_t ms) {
        phone.tick(ms);
        maps.work(phone.now);
    }
};
struct Pair {
    Air air;
    Ether ether;
    Street street;
    Website web;
    StreetService service;
    MemoryStore own_a, own_b;
    Phone a{air, ether, 0x10, contacts::Model::pager},
        b{air, ether, 0x20, contacts::Model::tdeck_plus};
    MapDevice da{a, street, own_a}, db{b, street, own_b};
    LaneAir streams;
    std::optional<places::Point> at_a, at_b;  // what their receivers say
    void hear(Phone& p, const std::optional<places::Point>& at) {
        if (at && p.app->finder().wanted(p.now) && p.now % 1000 < 20)
            p.app->finder().take(fix_at(*at), p.now);
    }
    void go(std::uint64_t ms) {
        for (std::uint64_t t = 0; t < ms; t += 20) {
            hear(a, at_a);
            hear(b, at_b);
            da.tick(20);
            db.tick(20);
            web.step();
            service.step();
        }
    }
    template <class F>
    bool until(F done, std::uint64_t ms = 60000) {
        for (std::uint64_t t = 0; t < ms && !done(); t += 100)
            go(100);
        return done();
    }
};

}  // namespace sim
