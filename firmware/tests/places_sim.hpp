#pragma once
// Two devices whose receivers say where they are, and the pages about places
// alone with invented people, for the tests of places and meeting points.
#include "check.hpp"
#include "phone_sim.hpp"
#include <string>
#include <vector>

namespace sim {
namespace contacts = meshable::contacts;
namespace places = meshable::places;
namespace clocks = meshable::clocks;
namespace ui = meshable::ui;

inline constexpr places::Point chicago{418781000, -876298000};

inline clocks::Fix fix_at(places::Point at, std::uint16_t speed = 0, std::uint16_t course = 0) {
    clocks::Fix f{};
    f.at = at;
    f.about_m = 8;
    f.height_m = 180;
    f.satellites = 9;
    f.speed_cm = speed;
    f.course = course;
    return f;
}
struct Two {
    Air air;
    Ether ether;
    Phone a{air, ether, 0x10, Model::pager}, b{air, ether, 0x20, Model::tdeck_plus};
    std::optional<places::Point> at_a, at_b;  // what their receivers say
    void go(std::uint64_t ms) {
        for (std::uint64_t t = 0; t < ms; t += 20) {
            for (auto* p : {&a, &b}) {
                const auto& at = p == &a ? at_a : at_b;
                if (at && p->app->finder().wanted(p->now) && p->now % 1000 < 20)
                    p->app->finder().take(fix_at(*at), p->now);
            }
            a.tick(20);
            b.tick(20);
        }
    }
    const DeviceId& who(Phone& p) { return p.app->state().book.at(0)->card.id; }
    const Seen* seen(Phone& p) { return p.app->place_data().people.find(who(p)); }
    const Share* share(Phone& p) { return p.app->place_data().shares.of(who(p)); }
};

struct Crowd final : contacts::PlaceHost {
    // Maps are another test's business (test_mover.cpp).
    contacts::HomeWifi wifi{};
    std::size_t readers() const noexcept override { return 0; }
    Reader reader(std::size_t) const noexcept override { return {}; }
    bool offer(const DeviceId&, const meshable::map::Item&, bool) noexcept override {
        return false;
    }
    bool offer_openly(const meshable::map::Shelf&, bool) noexcept override { return false; }
    std::size_t invites(Invited*, std::size_t) const noexcept override { return 0; }
    bool accept(const Invited&) noexcept override { return false; }
    bool ask(const DeviceId&, const meshable::map::Request&) noexcept override { return false; }
    std::size_t askings(Asking*, std::size_t) const noexcept override { return 0; }
    bool their_place(const DeviceId&, places::Point&) const noexcept override { return false; }
    const contacts::HomeWifi& home() const noexcept override { return wifi; }
    void keep_home(const contacts::HomeWifi& w) noexcept override { wifi = w; }
    const char* continent() const noexcept override { return ""; }
    bool battery_low() const noexcept override { return false; }

    std::vector<Person> all;
    std::vector<std::pair<std::string, unsigned>> messages;
    std::size_t place_people() const noexcept override { return all.size(); }
    Person place_person(std::size_t i) const noexcept override { return all[i]; }
    bool ask_place(const DeviceId&) noexcept override { return false; }
    bool message_place(const DeviceId& who, unsigned bits) noexcept override {
        for (const auto& p : all)
            if (p.id == who) messages.emplace_back(p.name, bits);
        return true;
    }
    // Meeting points: what others told, and what was done.
    std::vector<Told> told;
    std::vector<std::string> done;
    contacts::MyPlaces kept;
    std::size_t known{};
    std::size_t meetings(Told* out, std::size_t room) const noexcept override {
        const auto n = std::min(room, told.size());
        std::copy_n(told.begin(), n, out);
        return n;
    }
    bool tell(const DeviceId& who, const places::Meeting& what) noexcept override {
        for (const auto& p : all)
            if (p.id == who) done.push_back(std::string("tell ") + p.name + " " + what.name);
        return true;
    }
    std::size_t know(const char*) const noexcept override { return known; }
    void take_back(const char* name) noexcept override {
        done.push_back(std::string("off ") + name);
    }
    void forget(const Told& what) noexcept override {
        done.push_back(std::string("forget ") + what.what.name);
        told.clear();
    }
    void keep(const contacts::MyPlaces& mine) noexcept override { kept = mine; }
    std::uint32_t dice() noexcept override { return 0x80004000u; }
    void path_name(const contacts::TheirPath&, char* out,
                   std::size_t size) const noexcept override {
        meshable::base::fit(out, size, "Ann 2026-12-30 1005");
    }
    void path_opened(const contacts::DeviceId&) noexcept override {}
    void path_asked(const contacts::DeviceId&) noexcept override {}
    void route_taken(const contacts::DeviceId&) noexcept override {}
    int nearness(const contacts::DeviceId&) const noexcept override { return 0; }
    places::Point owner_at() const noexcept override { return {}; }
    std::size_t news_of(const contacts::DeviceId&) const noexcept override { return 0; }
    void open_news(const contacts::DeviceId&) noexcept override {}
    const contacts::TrackerView* tracker(const contacts::DeviceId&) const noexcept override {
        return nullptr;
    }
    void order(const contacts::DeviceId&, const meshable::tracker::Line&) noexcept override {}
    meshable::tracker::Profile own_radio(
        const meshable::tracker::Profile& as) const noexcept override {
        return as;
    }
    std::uint32_t utc_now() const noexcept override { return 0; }
    void moment_words(std::uint32_t, bool, char* out, std::size_t) const noexcept override {
        *out = 0;
    }
    void ring_tracker(const DeviceId&, bool) noexcept override {}
    void when_words(std::uint32_t, char* out, std::size_t) const noexcept override { *out = 0; }
    bool lend(const DeviceId&) noexcept override { return false; }
    DeviceId lent_to() const noexcept override { return {}; }
    bool bluetooth_on() const noexcept override { return true; }
    void give_up(const contacts::DeviceId&) noexcept override {}
};
struct Pages {
    contacts::PlacePages pages;
    contacts::PlaceData data;
    Crowd people;
    std::uint64_t now{1000000};
    ui::Page page{};

    void add(const char* name, bool live, bool once, bool group = false) {
        contacts::DeviceId id{};
        id[0] = static_cast<std::uint8_t>(people.all.size() + 1);
        people.all.push_back({id, name, live, once, group});
    }
    void look(std::uint64_t later = 0) {
        now += later;
        data.shares.service(now);
        pages.service(data, people, now);
        page = {};
        pages.draw(page, data, people, now, contacts::pager_keys);
    }
    std::vector<std::string> lines() {
        look();
        std::vector<std::string> all;
        ui::Screen s{};
        ui::layout(page, s.rows.size(), s);
        for (std::size_t i = 0; i < s.count; ++i) {
            std::string plain;
            for (const char* t = s.rows[i].text.data(); *t; ++t)
                if (static_cast<unsigned char>(*t) >= 32) plain += *t;
            all.push_back(plain);
        }
        return all;
    }
    bool shows(const std::string& text) {
        for (const auto& l : lines())
            if (l.find(text) != std::string::npos) return true;
        return false;
    }
    void key(Key k, char c = 0) {
        CHECK(pages.input(k, c, data, people, 13, now));
        look();
    }
    // The n-th thing that can be chosen on the page.
    void choose(unsigned n) {
        for (int i = 0; i < 40; ++i)
            key(Key::up);
        for (unsigned i = 0; i < n; ++i)
            key(Key::down);
        key(Key::select);
    }
    const contacts::Share* share(std::size_t person) {
        return data.shares.of(people.all[person].id);
    }
};

// Which of the lines has this text; their number when none has.
inline std::size_t line_with(const std::vector<std::string>& lines, const char* text) {
    std::size_t i = 0;
    while (i < lines.size() && lines[i].find(text) == std::string::npos)
        ++i;
    return i;
}
// The same private network on all of them, as after joining it and a restart.
template <class... Phones>
void own_network(Phones&... phones) {
    contacts::Channel own{};
    own.name.assign("Family");
    own.key_size = 16;
    own.key.fill(7);
    for (auto* p : {&phones...}) {
        contacts::Saved s = p->app->state();
        s.channel = own;
        p->store.bytes.assign(contacts::saved_max, 0);
        p->store.bytes.resize(contacts::encode(s, p->store.bytes.data(), p->store.bytes.size()));
        p->boot();
    }
}

}  // namespace sim
