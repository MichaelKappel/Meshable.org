#pragma once
// The pages for a tracker without a screen (v0.1.264), on the device of its
// owner: how it is, how it is set, and the routes it has kept. Where it is and
// its path are on the person's page, as for everybody (place_pages.hpp).
#include "../clock/clock.hpp"
#include "choosing.hpp"
#include "trackers.hpp"

namespace meshable::contacts {

class TrackerHost {
public:
    virtual const TrackerView* tracker(const DeviceId& who) const noexcept = 0;
    virtual void order(const DeviceId& who, const tracker::Line& what) noexcept = 0;
    // How this device's own radio is set: the tracker should be the same.
    virtual tracker::Profile own_radio(const tracker::Profile& as) const noexcept = 0;
    virtual std::uint32_t utc_now() const noexcept = 0;
    // This moment where the owner is; "" when the time zone is not known.
    virtual void moment_words(std::uint32_t utc, bool file, char* out,
                              std::size_t size) const noexcept = 0;
    virtual bool bluetooth_on() const noexcept = 0;
    // How strongly its Bluetooth is heard, in dBm; 0: not at all (v0.1.265).
    virtual int nearness(const DeviceId& who) const noexcept = 0;
    // Where this device is, for a circle around its owner.
    virtual places::Point owner_at() const noexcept = 0;
    // Its alarm (v0.1.268): on until it is found, or off.
    virtual void ring_tracker(const DeviceId& who, bool on) noexcept = 0;
    // "2:05 PM", with the day before it when that is not today.
    virtual void when_words(std::uint32_t utc, char* out, std::size_t size) const noexcept = 0;
    // It is no contact any more, here and there.
    virtual void give_up(const DeviceId& who) noexcept = 0;

protected:
    ~TrackerHost() = default;
};

enum class TrackerPage : std::uint8_t {
    setup,
    use,     // what is it on? (v0.1.265)
    alerts,  // what its owner is told (v0.1.268)
    more,    // what is rarely changed
    fence,   // the circle it should not leave
    find,    // warmer, colder
    routes,
    route,
    name,
    clear,
    leave
};

class TrackerPages : private Choosing<TrackerPage> {
public:
    using Page = TrackerPage;
    enum class After : std::uint8_t {
        stay,
        leave,  // back to where it is
        gone    // it is no contact any more
    };
    static constexpr std::array<std::uint32_t, 6> every{60,  120,  300,
                                                        600, 1800, tracker::Profile::never};
    // From here on it rests between two words: at rest its LoRa is off then. A bike
    // or a bag does so anyway.
    static constexpr std::uint32_t saves_from = 600;
    static bool saves(const tracker::Profile& p) noexcept {
        return p.every_s >= saves_from || p.use == tracker::Use::bike || p.use == tracker::Use::bag;
    }

    void open_setup(const DeviceId& who, TrackerHost& host) noexcept {
        who_ = who;
        to(Page::setup);
        ask(host, tracker::Kind::look);
    }
    void open_routes(const DeviceId& who, TrackerHost& host) noexcept {
        who_ = who;
        to(Page::routes);
        host.order(who_, tracker::line(tracker::Kind::list));
    }
    // A new one: what is it on? The rest is set by that.
    void open_use(const DeviceId& who) noexcept {
        who_ = who;
        fresh_ = true;
        to(Page::use);
    }
    void open_find(const DeviceId& who, TrackerHost& host) noexcept {
        who_ = who;
        best_ = heard_ = 0;
        beeps_ = false;
        to(Page::find);
        (void)host;
    }
    bool finding() const noexcept { return page_ == Page::find; }
    const DeviceId& who() const noexcept { return who_; }
    bool typing() const noexcept { return page_ == Page::name; }
    Page page() const noexcept { return page_; }
    void service(TrackerHost& host, std::uint64_t now) noexcept {
        (void)forget_note(now);
        if (page_ != Page::find) return;
        // A second's worth of it: every single word is a little stronger or weaker.
        if (now >= heard_at_) {
            heard_at_ = now + 500;
            const int dbm = host.nearness(who_);
            was_ = heard_;
            heard_ = !dbm ? 0 : !heard_ ? dbm : (heard_ * 2 + dbm) / 3;
            if (heard_ && (!best_ || heard_ > best_)) best_ = heard_;
        }
        if (beeps_ && now >= beep_at_) {
            beep_at_ = now + 18000;
            host.order(who_, tracker::line(tracker::Kind::call));
        }
    }

    After input(Key key, char c, TrackerHost& host, std::uint64_t now) noexcept {
        if (page_ == Page::name) return name_input(key, c, host, now);
        const auto* t = host.tracker(who_);
        Rows rows;
        list(rows, t, host);
        if (move(key, rows.size())) return After::stay;
        if (key == Key::back) {
            const bool top = page_ == Page::setup || page_ == Page::routes || page_ == Page::find ||
                             (page_ == Page::use && fresh_);
            fresh_ = false;
            if (top) return After::leave;
            to(page_ == Page::route                           ? Page::routes
               : page_ == Page::clear || page_ == Page::leave ? Page::more
                                                              : Page::setup);
            return After::stay;
        }
        if (key != Key::select || rows.empty()) return After::stay;
        const auto row = rows[cursor_];
        auto p = t ? t->state.profile : tracker::Profile{};
        switch (row.what) {
            case Do::often: {
                std::size_t i = 0;
                while (i < every.size() && every[i] <= p.every_s)
                    ++i;
                p.every_s = every[i % every.size()];
                p.saver = saves(p);
                return set(p, host);
            }
            case Do::ask_alerts:
                to(Page::alerts);
                break;
            case Do::ask_more:
                to(Page::more);
                break;
            case Do::away:
                p.away = !p.away;
                return set(p, host);
            case Do::track:
                p.track = !p.track;
                return set(p, host);
            case Do::sounds:
                p.sounds = !p.sounds;
                return set(p, host);
            case Do::guard:
                p.guard = !p.guard;
                return set(p, host);
            case Do::hot: {
                std::size_t i = 0;
                while (i < warmths.size() && warmths[i] <= p.hot)
                    ++i;
                p.hot = i < warmths.size() ? warmths[i] : 0;
                return set(p, host);
            }
            case Do::ask_use:
                to(Page::use);
                break;
            case Do::use: {
                p = for_use(static_cast<tracker::Use>(row.index), t ? p : host.own_radio(p));
                (void)set(p, host);
                const bool first = fresh_;
                fresh_ = false;
                to(Page::setup);
                if (first) say("Now take it outside: it needs the sky.", now);
                break;
            }
            case Do::ask_fence:
                to(Page::fence);
                break;
            case Do::here:
            case Do::around_me: {
                const auto at = row.what == Do::here ? places::Point{} : host.owner_at();
                if (row.what == Do::around_me && !at.valid()) {
                    say("Your own place is not known yet.", now);
                    break;
                }
                const auto r = t && t->state.fence.radius ? t->state.fence.radius : circles[1];
                order_fence({r, at}, host);
                break;
            }
            case Do::wider: {
                std::size_t i = 0;
                while (i < circles.size() && circles[i] <= t->state.fence.radius)
                    ++i;
                order_fence({circles[i % circles.size()], t->state.fence.at}, host);
                break;
            }
            case Do::no_fence:
                order_fence({}, host);
                break;
            case Do::beep:
                beeps_ = !beeps_;
                beep_at_ = 0;
                break;
            case Do::relay:
                p.relay = !p.relay;
                return set(p, host);
            case Do::radio:
                return set(host.own_radio(p), host);
            case Do::name:
                *name_ = 0;
                to(Page::name);
                break;
            case Do::ask_clear:
                to(Page::clear);
                break;
            case Do::ask_leave:
                to(Page::leave);
                break;
            case Do::clear:
                host.order(who_, tracker::line(tracker::Kind::clear));
                to(Page::more);
                break;
            case Do::leave:
                host.give_up(who_);
                return After::gone;
            case Do::no:
                to(Page::more);
                break;
            case Do::route:
                route_ = t->routes.at[row.index];
                to(Page::route);
                break;
            case Do::more: {
                auto l = tracker::line(tracker::Kind::list);
                (void)l.add(static_cast<std::uint32_t>(row.index));
                host.order(who_, l);
                break;
            }
            case Do::fetch: {
                if (!host.bluetooth_on()) {
                    say("Turn Bluetooth on first: routes come over it.", now);
                    break;
                }
                auto l = tracker::line(tracker::Kind::give);
                (void)l.add(route_.id);
                char name[32];
                route_name(host, name, sizeof name);
                tracker::put(l, name);
                host.order(who_, l);
                break;
            }
            case Do::again:
                ask(host, page_ == Page::routes ? tracker::Kind::list : tracker::Kind::look);
                break;
        }
        return After::stay;
    }
    // What suits what it is on. The owner can change each of it afterwards.
    static tracker::Profile for_use(tracker::Use use, tracker::Profile p) noexcept {
        using tracker::Use;
        p.use = use;
        p.track = true;
        const bool thing = use == Use::bike || use == Use::bag;
        p.every_s = tracker::Profile{}.every_s;
        p.guard = thing;
        p.saver = saves(p);
        p.away = use == Use::pet;
        p.sounds = !thing;
        p.hot = use == Use::pet ? 40 : 0;
        return p;
    }
    // What the route is called on the card: when it began, where its owner is.
    void route_name(const TrackerHost& host, char* out, std::size_t size) const noexcept {
        host.moment_words(route_.id, true, out, size);
        if (!*out) fit(out, size, "Route %lu", static_cast<unsigned long>(route_.id));
    }

    void draw(ui::Page& p, const char* name, const TrackerHost& host, bool miles, std::uint64_t now,
              const KeyLabels& keys) const noexcept {
        const auto* t = host.tracker(who_);
        if (page_ == Page::name) return draw_name(p, name, keys);
        title(p, ui::ic::gear, name);
        switch (page_) {
            case Page::setup:
                if (t && t->heard) draw_state(p, t->state, now - t->heard, miles);
                break;
            case Page::use:
                ui::para(p, Role::text, "What is it on? This sets how it behaves.", 38);
                break;
            case Page::alerts:
                ui::para(p, Role::text, "It always calls for help and tells of a low battery.", 38);
                break;
            case Page::more:
                break;
            case Page::fence:
                draw_fence(p, t, miles);
                break;
            case Page::find:
                draw_find(p);
                break;
            case Page::routes:
                if (t && t->listed && !t->routes.all)
                    ui::para(p, Role::text, "It has kept no route yet.", 38);
                break;
            case Page::route:
                draw_route(p, host, miles);
                break;
            case Page::clear:
                ui::para(p, Role::warn, "All its routes are deleted, for every owner of it.", 38);
                break;
            case Page::leave:
                ui::para(p, Role::warn,
                         "It is taken off your contacts and tells you nothing any more.", 38);
                break;
            case Page::name:
                break;
        }
        if (page_ != Page::find) draw_wait(p, t);
        p.gap();
        Rows rows;
        list(rows, t, host);
        draw_rows(p, rows, [&](bool chosen, const Row& row) noexcept {
            return draw_row(p, chosen, row, t, host, miles);
        });
        draw_end(p, keys);
    }

private:
    // The steps for how far its circle goes and what counts as hot.
    static constexpr std::array<std::uint32_t, 6> circles{50, 100, 250, 500, 1000, 5000};
    static constexpr std::array<std::uint32_t, 4> warmths{30, 35, 40, 50};

    enum class Do : std::uint8_t {
        often,
        ask_alerts,
        ask_more,
        away,
        guard,
        hot,
        ask_use,
        use,  // index: tracker::Use
        ask_fence,
        here,  // a circle around where it is
        around_me,
        wider,
        no_fence,
        beep,
        track,
        sounds,
        relay,
        radio,
        name,
        ask_clear,
        ask_leave,
        clear,
        leave,
        no,
        route,  // index
        more,   // index: from this one on
        fetch,
        again
    };
    using Row = Choice<Do>;
    using Rows = Choices<Do, 16>;

    void ask(TrackerHost& host, tracker::Kind kind) noexcept {
        auto l = tracker::line(kind);
        if (kind == tracker::Kind::look) (void)l.add(host.utc_now());
        host.order(who_, l);
    }
    After set(const tracker::Profile& p, TrackerHost& host) noexcept {
        auto l = tracker::line(tracker::Kind::set);
        tracker::put(l, p);
        (void)l.add(host.utc_now());
        host.order(who_, l);
        return After::stay;
    }
    void order_fence(const tracker::Fence& f, TrackerHost& host) noexcept {
        auto l = tracker::line(tracker::Kind::fence);
        tracker::put(l, f);
        host.order(who_, l);
    }
    void list(Rows& rows, const TrackerView* t, const TrackerHost& host) const noexcept {
        switch (page_) {
            case Page::setup:
                if (t && t->heard) {
                    if (host.own_radio(t->state.profile) != t->state.profile) rows.add(Do::radio);
                    for (const auto what : {Do::ask_use, Do::often, Do::ask_alerts, Do::ask_fence,
                                            Do::sounds, Do::name})
                        rows.add(what);
                } else if (t && t->failed) {
                    rows.add(Do::again);
                }
                rows.add(Do::ask_more);
                break;
            case Page::alerts:
                for (const auto what : {Do::guard, Do::away, Do::hot})
                    // Nothing is missed of one that sends nothing by itself.
                    if (what != Do::away || (t && t->state.profile.sends())) rows.add(what);
                break;
            case Page::more:
                if (t && t->heard) {
                    rows.add(Do::track);
                    rows.add(Do::relay);
                    if (t->state.routes) rows.add(Do::ask_clear);
                }
                rows.add(Do::ask_leave);
                break;
            case Page::use:
                for (std::size_t i = 1; i < tracker::uses; ++i)
                    rows.add(Do::use, i);
                break;
            case Page::fence:
                if (t && t->state.fence.radius) {
                    rows.add(Do::wider);
                    rows.add(Do::no_fence);
                }
                rows.add(Do::here);
                rows.add(Do::around_me);
                break;
            case Page::find:
                rows.add(Do::beep);
                break;
            case Page::routes:
                if (!t || !t->listed) {
                    if (t && t->failed) rows.add(Do::again);
                    break;
                }
                for (std::size_t i = 0; i < t->routes.size; ++i)
                    rows.add(Do::route, i);
                if (const auto next = t->routes.from + t->routes.size;
                    next < t->routes.all && t->routes.size)
                    rows.add(Do::more, next);
                break;
            case Page::route:
                rows.add(Do::fetch);
                break;
            case Page::clear:
                rows.add(Do::no);
                rows.add(Do::clear);
                break;
            case Page::leave:
                rows.add(Do::no);
                rows.add(Do::leave);
                break;
            case Page::name:
                break;
        }
    }
    After name_input(Key key, char c, TrackerHost& host, std::uint64_t) noexcept {
        const auto n = std::strlen(name_);
        if (key == Key::back) {
            to(Page::setup);
        } else if (key == Key::erase) {
            if (n) name_[n - 1] = 0;
        } else if (key == Key::character) {
            if ((c > ' ' || (c == ' ' && n)) && c < 127 && n < name_max) {
                name_[n] = c;
                name_[n + 1] = 0;
            }
        } else if (key == Key::select && n) {
            auto l = tracker::line(tracker::Kind::name);
            tracker::put(l, name_);
            host.order(who_, l);
            to(Page::setup);
        }
        return After::stay;
    }
    void draw_name(ui::Page& p, const char* name, const KeyLabels& keys) const noexcept {
        title(p, ui::ic::gear, name);
        p.add(Role::text, "A new name for it?");
        p.gap();
        char text[64];
        fit(text, sizeof text, "  %s_", name_);
        p.anchor = p.add(Role::focus, text);
        p.gap();
        ui::para(p, Role::muted, "Such as Rex, Bike or Mia.", 38);
        fit(text, sizeof text, "%s: keep  %s: back", keys.send, keys.back);
        hint(p, text);
    }

public:
    // As people there say it: whoever counts in miles counts in Fahrenheit.
    template <class Degrees>
    static void heat_words(Degrees c, bool miles, char* out, std::size_t size) noexcept {
        const int n = static_cast<int>(c);
        fit(out, size, "%d %s", miles ? (n * 9 + (n < 0 ? -2 : 2)) / 5 + 32 : n, miles ? "F" : "C");
    }

private:
    static void draw_state(ui::Page& p, const tracker::State& s, std::uint64_t ago,
                           bool miles) noexcept {
        char t[24];
        if (s.level) {
            const auto left = static_cast<unsigned>(s.hours ? s.hours - 1 : 0);
            char more[24] = "";
            if (s.charging)
                fit(more, sizeof more, ", charging");
            else if (left >= 48)
                fit(more, sizeof more, ", about %u days", (left + 12) / 24);
            else if (left)
                fit(more, sizeof more, ", about %u hours", left);
            ui::addf(p, Role::text, "Battery %u%%%s", static_cast<unsigned>(s.level - 1), more);
        }
        if (!s.fix_age_s) {
            p.add(Role::text, "It has not found its place yet.");
        } else {
            ago_words(ago + (s.fix_age_s - 1) * 1000ull, t, sizeof t);
            ui::addf(p, Role::text, "Place found %s, %u satellites", t,
                     static_cast<unsigned>(s.satellites));
        }
        if (s.warm) {
            heat_words(static_cast<int>(s.warm) - 41, miles, t, sizeof t);
            ui::addf(p, Role::text, "%s in its case", t);
        }
        if (!s.profile.sends())
            ui::para(p, Role::muted,
                     "You get its route when you are near with Bluetooth on. By LoRa come alerts, "
                     "and at rest a sign of life every half hour.",
                     38);
        else if (s.profile.saver)
            ui::para(p, Role::muted,
                     "At rest it saves its battery: it hears you every half hour, and near you at "
                     "once.",
                     38);
        ago_words(ago, t, sizeof t);
        ui::addf(p, Role::muted, "It said so %s. v0.1.%u", t, static_cast<unsigned>(s.patch));
    }
    void draw_route(ui::Page& p, const TrackerHost& host, bool miles) const noexcept {
        char t[32], far[16];
        host.moment_words(route_.id, false, t, sizeof t);
        ui::addf(p, Role::strong, "From %s", *t ? t : "an unknown time");
        places::distance_words(route_.metres, miles, far, sizeof far);
        const auto minutes = static_cast<unsigned>(route_.seconds / 60);
        ui::addf(p, Role::text, "%s in %u h %02u min, %u places", far, minutes / 60, minutes % 60,
                 static_cast<unsigned>(route_.places));
        ui::para(p, Role::muted,
                 "It comes over Bluetooth onto your card, as an older route of My route.", 38);
    }
    static const char* use_word(tracker::Use u) noexcept {
        constexpr const char* words[] = {"not said", "A dog or cat", "A bike or vehicle",
                                         "A bag or box", "A person"};
        return words[static_cast<std::size_t>(u) % tracker::uses];
    }
    void draw_fence(ui::Page& p, const TrackerView* t, bool miles) const noexcept {
        char far[16];
        const auto f = t ? t->state.fence : tracker::Fence{};
        if (!f.radius) {
            ui::para(p, Role::text,
                     "Draw a circle. You are told when it leaves it, and when it is back.", 38);
            return;
        }
        places::distance_words(f.radius, miles, far, sizeof far);
        ui::addf(p, Role::strong, "Its circle: %s around", far);
        char at[40];
        places::point_words(f.at, at, sizeof at);
        p.add(Role::muted, at);
        if (t->state.fix_age_s)
            p.add(t->state.outside ? Role::warn : Role::text,
                  t->state.outside ? "It is outside." : "It is inside, as far as it knows.");
    }
    // Bars of its Bluetooth: ten yards to a wall away, and no direction. Walking
    // about and looking whether it grows does the rest.
    void draw_find(ui::Page& p) const noexcept {
        if (!heard_) {
            p.add(Role::strong, "Not heard yet");
            ui::para(p, Role::text,
                     "Walk slowly. Its Bluetooth reaches about 100 feet, less through walls.", 38);
            return;
        }
        const char* word = heard_ > -50   ? "Very close: an arm's length"
                           : heard_ > -65 ? "Close: this room"
                           : heard_ > -78 ? "Near"
                                          : "Far, or behind walls";
        p.add(Role::strong, word);
        const int full = std::clamp((heard_ + 100) / 6, 1, 10);
        char bar[16];
        std::size_t n = 0;
        for (; n < 10; ++n)
            bar[n] = static_cast<int>(n) < full ? '#' : '.';
        bar[n] = 0;
        ui::addf(p, Role::text, "%s  %d dBm", bar, heard_);
        p.add(Role::text, heard_ > was_ + 1 ? "Warmer" : heard_ < was_ - 1 ? "Colder" : "The same");
        if (best_ > heard_ + 6) ui::addf(p, Role::muted, "It was stronger before: %d dBm", best_);
    }
    static void draw_wait(ui::Page& p, const TrackerView* t) noexcept {
        if (!t) return;
        if (t->waiting && t->held) {
            ui::para(p, Role::muted,
                     "It saves its battery and gets this within half an hour, or when you are "
                     "near it with Bluetooth on.",
                     38);
            return;
        }
        if (t->waiting)
            p.add(Role::muted, t->tries > 1 ? "Asking it again..." : "Asking it...");
        else if (t->failed)
            ui::para(p, Role::warn, "It does not answer. Is it switched on, and near enough?", 38);
        else if (t->sorry != tracker::Kind{})
            p.add(Role::warn, t->sorry == tracker::Kind::give
                                  ? "Not now. Go near it with Bluetooth on."
                                  : "It could not do that.");
    }
    std::size_t draw_row(ui::Page& p, bool focus, const Row& r, const TrackerView* t,
                         const TrackerHost& host, bool miles) const noexcept {
        char text[40], far[16];
        const auto on = [](bool yes) noexcept { return yes ? "on" : "off"; };
        const auto away = [&](const char* words) noexcept {
            return menu(p, focus, ui::coral, ui::ic::cross, words);
        };
        const auto s = t ? t->state.profile : tracker::Profile{};
        switch (r.what) {
            case Do::often:
                if (!s.sends())
                    return menu(p, focus, ui::sky, ui::ic::clock, "Sends its place by LoRa",
                                "never");
                fit(text, sizeof text, "%u min", static_cast<unsigned>(s.every_s / 60));
                return menu(p, focus, ui::sky, ui::ic::clock, "Sends its place every", text);
            case Do::ask_alerts:
                fit(text, sizeof text, "%u on",
                    static_cast<unsigned>(s.guard) + (s.away && s.sends()) + (s.hot ? 1 : 0));
                return menu(p, focus, ui::coral, ui::ic::bell, "Tells me when...", text);
            case Do::ask_more:
                return menu(p, focus, ui::sky, ui::ic::gear, "More");
            case Do::away:
                return menu(p, focus, ui::violet, ui::ic::link, "It is out of reach", on(s.away));
            case Do::guard:
                return menu(p, focus, ui::coral, ui::ic::lock, "Somebody moves it", on(s.guard));
            case Do::hot:
                if (!s.hot) return menu(p, focus, ui::amber, ui::ic::flag, "It gets hot", "off");
                heat_words(s.hot, miles, text, sizeof text);
                return menu(p, focus, ui::amber, ui::ic::flag, "It gets hot", text);
            case Do::ask_use:
                return menu(p, focus, ui::mint, ui::ic::person, "It is on", use_word(s.use));
            case Do::use:
                return menu(p, focus, ui::mint, ui::ic::person,
                            use_word(static_cast<tracker::Use>(r.index)));
            case Do::ask_fence:
                if (s.every_s && t && t->state.fence.radius)
                    places::distance_words(t->state.fence.radius, miles, text, sizeof text);
                else
                    fit(text, sizeof text, "off");
                return menu(p, focus, ui::sky, ui::ic::pin, "Its circle", text);
            case Do::here:
                return menu(p, focus, ui::sky, ui::ic::pin, "Around where it is now");
            case Do::around_me:
                return menu(p, focus, ui::sky, ui::ic::person, "Around where I am now");
            case Do::wider:
                places::distance_words(t->state.fence.radius, miles, text, sizeof text);
                return menu(p, focus, ui::green, ui::ic::map, "How far", text);
            case Do::no_fence:
                return away("No circle");
            case Do::beep:
                return menu(p, focus, ui::amber, ui::ic::bell, "Let it beep", on(beeps_));
            case Do::track:
                return menu(p, focus, ui::violet, ui::ic::steps, "Remembers its route",
                            on(s.track));
            case Do::sounds:
                return menu(p, focus, ui::amber, ui::ic::bell, "Sounds", on(s.sounds));
            case Do::relay:
                return menu(p, focus, ui::green, ui::ic::link, "Passes messages on", on(s.relay));
            case Do::radio:
                return menu(p, focus, ui::coral, ui::ic::gear, "Set its radio like mine");
            case Do::name:
                return menu(p, focus, ui::sky, ui::ic::note, "Give it a name");
            case Do::ask_clear:
                return away("Delete its routes");
            case Do::ask_leave:
                return away("Remove this tracker");
            case Do::clear:
                return away("Yes, delete them");
            case Do::leave:
                return away("Yes, remove it");
            case Do::no:
                return menu(p, focus, ui::sky, ui::ic::check, "No, keep it");
            case Do::route: {
                const auto& one = t->routes.at[r.index];
                host.moment_words(one.id, false, text, sizeof text);
                places::distance_words(one.metres, miles, far, sizeof far);
                return menu(p, focus, ui::violet, ui::ic::steps, *text ? text : "Route", far);
            }
            case Do::more:
                return menu(p, focus, ui::sky, ui::ic::note, "Older ones");
            case Do::fetch:
                return menu(p, focus, ui::green, ui::ic::note, "Get it onto my card");
            case Do::again:
                return menu(p, focus, ui::sky, ui::ic::link, "Ask again");
        }
        return 0;
    }

    DeviceId who_{};
    tracker::Route route_{};
    int heard_{}, was_{}, best_{};
    std::uint64_t heard_at_{}, beep_at_{};
    bool beeps_{}, fresh_{};
    char name_[name_max + 1]{};
};

}  // namespace meshable::contacts
