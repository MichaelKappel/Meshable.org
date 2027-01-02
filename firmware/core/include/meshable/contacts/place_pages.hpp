#pragma once
// The pages about places (v0.1.255): where this device is, where people are,
// sharing the own place, and the map.
//
// A class of its own beside App, like time_pages.hpp and check_pages.hpp. What
// it knows of people and radios it asks through PlaceHost.
#include "../clock/words.hpp"
#include "choosing.hpp"
#include "keys.hpp"
#include "map_page.hpp"
#include "place_news.hpp"
#include "shelf_pages.hpp"
#include "tracker_day.hpp"
#include "tracker_pages.hpp"
#include "way_page.hpp"

namespace meshable::contacts {

class PlaceHost : public ShelfHost, public TrackerHost {
public:
    struct Person {
        DeviceId id{};
        const char* name{};
        bool live{};   // over LoRa, sealed for them: once or for hours
        bool once{};   // as a message
        bool group{};  // everyone on a private network
        bool path{};   // their device can show the way we take (v0.1.263)
        bool met{};    // paired with
    };
    virtual std::size_t place_people() const noexcept = 0;
    virtual Person place_person(std::size_t i) const noexcept = 0;
    // Their device is asked; false: not possible now.
    virtual bool ask_place(const DeviceId& who) noexcept = 0;
    // The place in a message, for people without `live`.
    virtual bool message_place(const DeviceId& who, unsigned bits) noexcept = 0;

    // ---- meeting points (v0.1.256), which travel and stay as messages ---------
    struct Told {
        places::Meeting what{};
        DeviceId who{};       // the conversation it is in
        Name from{};          // and who wrote it there
        std::uint64_t ago{};  // ms
        bool dated{};         // it is known how long ago that was
    };
    // What others told, the newest first; how many.
    virtual std::size_t meetings(Told* out, std::size_t room) const noexcept = 0;
    // Tells one person or everyone on a private network. False: not possible.
    virtual bool tell(const DeviceId& who, const places::Meeting& what) noexcept = 0;
    // How many know an own point, and telling them that it is off.
    virtual std::size_t know(const char* name) const noexcept = 0;
    virtual void take_back(const char* name) noexcept = 0;
    // Deletes the message somebody else's point came with.
    virtual void forget(const Told& what) noexcept = 0;
    // What the owner keeps has changed; and a number nobody can guess.
    virtual void keep(const MyPlaces& mine) noexcept = 0;
    virtual std::uint32_t dice() noexcept = 0;
    // What somebody's path is called on the card.
    virtual void path_name(const TheirPath& p, char* out, std::size_t size) const noexcept = 0;
    // The page or the map with this person's path was opened (v0.1.264).
    virtual void path_opened(const DeviceId& who) noexcept = 0;
    // The owner asks for it, whatever is known.
    virtual void path_asked(const DeviceId& who) noexcept = 0;

    // What it told by itself: how much of it is new, and the page with all of it.
    virtual std::size_t news_of(const DeviceId& who) const noexcept = 0;
    virtual void open_news(const DeviceId& who) noexcept = 0;
    // The route a tracker announced is being fetched.
    virtual void route_taken(const DeviceId& who) noexcept = 0;
    // This device as somebody's tracker (v0.1.268); nobody: not any more.
    virtual bool lend(const DeviceId& who) noexcept = 0;
    virtual DeviceId lent_to() const noexcept = 0;

protected:
    ~PlaceHost() = default;
};

// What there is to show, kept by App.
struct PlaceData {
    places::Finder finder{};
    PeoplePlaces people{};
    PlaceNews news{};     // which of them are worth a word (v0.1.268)
    PeoplePaths paths{};  // and how they came there (v0.1.263)
    DeviceId followed{};  // whose path the owner is led along
    static constexpr std::uint32_t way_id(std::uint32_t path) noexcept {
        return path | 0x80000000u;
    }
    Shares shares{};
    MyPlaces mine{};
    map::Viewer* viewer{};
    map::Passing* passing{};    // null: this device passes no maps on
    places::WayKeeper* ways{};  // null: nor does it remember where one walks
    bool miles{};               // the United States: miles and feet
    bool receiver{};            // the board has a GPS receiver
    DeviceId asked_by{};        // somebody wants to know where we are
    std::uint64_t asked_at{};
    bool asked(std::uint64_t now) const noexcept {
        return asked_at && now - asked_at < 10ull * 60 * 1000;
    }
};

enum class PlacePage : std::uint8_t {
    menu,
    here,
    person,
    who,
    exact,
    time,
    sharing,
    map,
    point,    // a meeting point: `at_`
    name,     // of a new one
    shelf,    // the maps on the card: shelf_pages.hpp
    way,      // where the owner walks: way_page.hpp
    tracker,  // one without a screen: tracker_pages.hpp
    day,      // where somebody was, and how long (v0.1.268)
    lend,     // this device as a tracker
    apart     // how far somebody goes before that is news
};

class PlacePages : private Choosing<PlacePage> {
public:
    using Page = PlacePage;

    // From the list, or from one person's page (`who`).
    void open(const DeviceId* who = nullptr) noexcept {
        from_person_ = who != nullptr;
        to(who ? Page::person : Page::menu);
        if (who) who_ = *who;
        known_size_ = spots_size_ = 0;
        look_next_ = 0;
    }
    // Straight to where they are (v0.1.268), and back to where its owner came from.
    void open_there(const DeviceId& who, bool from_person, PlaceData& d, std::size_t screen_rows,
                    std::uint64_t now) noexcept {
        open(from_person ? &who : nullptr);
        who_ = chosen_ = who;
        picked_ = {};
        const auto* there = d.people.find(who);
        open_map(d, screen_rows, now, there ? std::optional(there->at) : std::nullopt);
        straight_ = true;
    }
    // A new tracker: what is it on? (v0.1.265)
    void open_use(const DeviceId& who) noexcept {
        open(&who);
        tracker_.open_use(who);
        to(Page::tracker);
    }
    // The answer to a message about maps: get theirs, or give them one (v0.1.260).
    void get_map(const PlaceHost::Invited& what, PlaceData& d, PlaceHost& host,
                 std::uint64_t now) noexcept {
        open();
        to(Page::shelf);
        shelf_.get(what, *d.passing, host, now);
    }
    void give_map(const PlaceHost::Asking& who) noexcept {
        open();
        to(Page::shelf);
        shelf_.give_to(who);
    }
    // Letters are part of a name now, not commands.
    bool typing() const noexcept {
        return page_ == Page::name || (page_ == Page::shelf && shelf_.typing()) ||
               (page_ == Page::tracker && tracker_.typing());
    }
    void leave() noexcept {
        map_.close();
        watched_ = {};
    }
    bool from_person() const noexcept { return from_person_; }
    Page page() const noexcept { return page_; }
    bool map_open() const noexcept { return page_ == Page::map; }
    MapPage& map() noexcept { return map_; }
    const MapPage& map() const noexcept { return map_; }
    bool touch(int x, int y, std::uint64_t now) noexcept {  // false: the pages are left
        if (y < 0 && note_ == back_note) return leave_map();
        if (y >= 0)
            map_.touch(x, y);
        else
            say(back_note, now);
        return true;
    }

    // Every loop while the pages are open.
    void service(PlaceData& d, PlaceHost& host, std::uint64_t now) noexcept {
        if (page_ == Page::shelf && d.passing) shelf_.service(d.viewer, *d.passing, now);
        if (page_ == Page::way && d.ways) way_.service(*d.ways, now);
        if (page_ == Page::tracker) {
            tracker_.service(host, now);
            fetch_route(d, host, now);
        }
        if (d.ways && page_ != Page::way) {
            using Kept = places::WayKeeper::Kept;
            const auto kept = d.ways->take_saved();
            if (kept != Kept::nothing)
                say(kept == Kept::yes ? "It is on your card: My route, Older routes."
                                      : "The card could not be written.",
                    now);
        }
        // Which maps there are is known before a page says that some are missing.
        if (page_ == Page::menu && d.viewer && d.passing && !d.viewer->knows() &&
            now >= card_next_) {
            d.viewer->look();
            card_next_ = now + 3000;
        }
        d.finder.need(now);
        if (page_ == Page::day) day_.look(d.paths.find(who_), host.utc_now());
        map_.service(d.finder.here(now));
        if (now >= look_next_) look_around(d, host, now);
        (void)forget_note(now);
        note_looks(d, host);
        const auto seen = page_ == Page::person ? who_ : page_ == Page::map ? on_map_ : DeviceId{};
        if (seen != watched_) {
            watched_ = seen;
            if (!is_zero(seen)) host.path_opened(seen);
        }
    }
    unsigned alert_level(const PlaceData& d, const PlaceHost& host) const noexcept {
        const auto who = person(host, who_);
        return d.news.level(who_, who && who->met);
    }
    // Whose place is on the screen: what comes now is news from there on.
    void note_looks(PlaceData& d, const PlaceHost& host) const noexcept {
        const auto on_screen = [this](const Known& k) noexcept {
            if (page_ == Page::person || page_ == Page::day) return k.who == who_;
            if (page_ != Page::map) return false;
            const auto& v = map_.view();
            const auto there = map::view_of(k.spot, v.zoom);
            return std::abs(there.x - v.x) <= 160 && std::abs(there.y - v.y) <= 90;
        };
        for (std::size_t i = 0; i < known_size_; ++i)
            if (on_screen(known_[i]))
                if (const auto* s = d.people.find(known_[i].who)) {
                    const auto* t = host.tracker(s->who);
                    d.news.looked(s->who, s->at, t && !t->state.lent);
                }
    }
    // Their path is on the screen.
    bool looks_at(const DeviceId& who) const noexcept { return watched_ == who; }

    // False: the pages are left.
    bool input(Key key, char c, PlaceData& d, PlaceHost& host, std::size_t screen_rows,
               std::uint64_t now) noexcept {
        look_around(d, host, now);
        if (page_ == Page::map) return map_input(key, c, d, host, now);
        if (page_ == Page::name) return name_input(key, c, d, host, now);
        if (page_ == Page::shelf) {
            if (!d.passing || !shelf_.input(key, c, d.viewer, *d.passing, host, now)) {
                to(shelf_.of_route() && d.ways ? Page::way : Page::menu);
                if (page_ == Page::way) way_.open();
            }
            return true;
        }
        if (page_ == Page::tracker) {
            const auto after = tracker_.input(key, c, host, now);
            if (after == TrackerPages::After::leave) to(Page::person);
            return after != TrackerPages::After::gone;
        }
        if (page_ == Page::way) {
            const auto after =
                d.ways ? way_.input(key, *d.ways, host.dice(), now) : WayPage::After::leave;
            if (after == WayPage::After::leave) to(Page::menu);
            if (after == WayPage::After::map) show_way(d, screen_rows, now);
            if (after == WayPage::After::share) {
                asked_from_person_ = telling_ = false;
                path_only_ = true;
                to(Page::who);
            }
            if (after == WayPage::After::give) {
                shelf_.give_route(d.ways->file());
                to(Page::shelf);
            }
            return true;
        }
        Rows rows;
        list(rows, d, host);
        if (move(key, rows.size())) return true;
        if (key == Key::back) return back();
        if (key == Key::select && !rows.empty()) choose(rows[cursor_], d, host, screen_rows, now);
        return true;
    }

    void draw(ui::Page& p, const PlaceData& d, const PlaceHost& host, std::uint64_t now,
              const KeyLabels& keys) const noexcept {
        p.tone = ui::green;
        if (page_ == Page::map) return draw_map(p, d, host, now, keys);
        if (page_ == Page::name) return draw_name(p, keys);
        if (page_ == Page::shelf && d.passing)
            return shelf_.draw(p, d.viewer, *d.passing, host, keys);
        if (page_ == Page::tracker) {
            const auto who = person(host, who_);
            return tracker_.draw(p, who ? who->name : "Tracker", host, d.miles, now, keys);
        }
        if (page_ == Page::way && d.ways)
            return way_.draw(p, *d.ways, d.finder, d.miles, now, keys);
        Rows rows;
        list(rows, d, host);
        head(p, d, host, now);
        draw_rows(p, rows, [&](bool chosen, const Row& row) noexcept {
            return draw_row(p, chosen, row, d, host, now);
        });
        foot(p, d, host);
        draw_end(p, keys);
    }

private:
    enum class Do : std::uint8_t {
        map,
        way,  // tracking the own route, or the page about it
        shelf,
        missing,  // maps that are not on the card yet
        here,
        share,     // choose with whom
        sharing,   // one that runs: index
        person,    // index into the people
        find,      // this person on the map
        share_to,  // with this person
        ask,
        with,       // a choice of the "who" page: index
        exact,      // value: bits
        path,       // exactly, with the way one walks
        follow,     // be led along their path
        keep_path,  // on the card
        look,       // a tracker: ask it where it is now
        seek,       // warmer, colder
        news,       // what it told by itself
        routes,     // the ones it has kept
        setup,      // how it is set
        alarm,      // it rings until it is found
        day,        // where it was, and how long
        part,       // index into that
        lend,       // the page about this device as a tracker
        lend_to,    // index into the people
        lend_off,
        apart,     // how far before it is news
        apart_to,  // value: PlaceNews::metres
        time,      // value: minutes, 0 for once
        stop,
        point,    // index into the meeting points
        name_it,  // the place where we are
        tell,     // this point to somebody
        forget,   // this point
        home,     // around this point, or around us
        home_off
    };
    using Row = Choice<Do>;
    using Rows = Choices<Do, 44>;
    // People whose place is known, the nearest first. Worked out once a second:
    // this arithmetic is slow on the device, and pages are drawn all the time.
    struct Known {
        DeviceId who{};
        const char* name{};
        double metres{};  // or how long ago, while our own place is not known
        unsigned turn{};  // from here to there
        map::Spot spot{};
    };
    // Meeting points: our own and those others told, the nearest first.
    struct Spot {
        PlaceHost::Told told{};
        bool mine{};
        double metres{};
        unsigned turn{};
        map::Spot spot{};
        bool is(const Spot& o) const noexcept {
            return mine == o.mine && told.who == o.told.who && told.from == o.told.from &&
                   std::strcmp(told.what.name, o.told.what.name) == 0;
        }
    };
    static constexpr std::size_t others_max = 8;
    static constexpr const char* back_note = "Tap here again to go back.";

    bool back() noexcept {
        switch (page_) {
            case Page::menu:
                return false;
            case Page::person:
                if (from_person_) return false;
                break;
            case Page::exact:
                to(from_person_ || asked_from_person_ ? Page::person : Page::who);
                return true;
            case Page::time:
                to(path_only_ ? Page::who : Page::exact);
                return true;
            case Page::day:
            case Page::apart:
                to(Page::person);
                return true;
            case Page::who:
                if (!telling_ && !path_only_) break;
                to(telling_ ? Page::point : Page::way);
                return true;
            default:
                break;
        }
        to(from_person_ ? Page::person : Page::menu);
        return true;
    }

    // ---- what can be chosen ---------------------------------------------------------
    static std::optional<PlaceHost::Person> person(const PlaceHost& host,
                                                   const DeviceId& id) noexcept {
        for (std::size_t i = 0; i < host.place_people(); ++i) {
            const auto who = host.place_person(i);
            if (who.id == id) return who;
        }
        return {};
    }
    void look_around(const PlaceData& d, const PlaceHost& host, std::uint64_t now) noexcept {
        look_next_ = now + 1000;
        const auto* here = d.finder.here(now);
        here_ = here != nullptr;
        at_home_ = d.mine.unsure() || (here && d.mine.at_home(here->at));
        known_size_ = 0;
        for (std::size_t i = 0; i < host.place_people() && known_size_ < known_.size(); ++i) {
            const auto who = host.place_person(i);
            const auto* there = d.people.find(who.id);
            if (!there) continue;
            Known k{who.id, who.name, static_cast<double>(now - there->when), 0,
                    map::spot_of(there->at)};
            if (here) {
                k.metres = places::distance(here->at, there->at);
                k.turn = places::bearing(here->at, there->at);
            }
            auto at = known_size_++;
            for (; at && known_[at - 1].metres > k.metres; --at)
                known_[at] = known_[at - 1];
            known_[at] = k;
        }
        look_for_points(d, host, here ? &here->at : nullptr);
        look_for_streets(d);
    }
    // Around which places no map on the card shows streets: the owner's own, the
    // contacts', the points. The nearest first; what one map will show is asked
    // for once.
    void look_for_streets(const PlaceData& d) noexcept {
        constexpr double around = 1500;
        std::array<StreetWish, ShelfPages::wishes_max> wishes{};
        std::size_t n = 0;
        const auto add = [&](const char* whose, places::Point at) noexcept {
            if (n == wishes.size() || !at.valid() || d.viewer->streets_at(at, around)) return;
            for (std::size_t i = 0; i < n; ++i)
                if (map::StreetArea{wishes[i].at}.covers(at, around)) return;
            fit(wishes[n].whose.data(), wishes[n].whose.size(), "%s", whose);
            wishes[n++].at = at;
        };
        if (d.viewer && d.viewer->knows() && d.passing) {
            if (map_middle_.valid()) add("the middle of the map", map_middle_);
            add("you", d.finder.area());
            add("your home", d.mine.home());
            for (std::size_t i = 0; i < known_size_; ++i)
                if (const auto* there = d.people.find(known_[i].who);
                    there && there->about_m <= 5000)
                    add(known_[i].name, there->at);
            for (std::size_t i = 0; i < spots_size_; ++i)
                add(*spots_[i].told.what.name ? spots_[i].told.what.name : "a meeting point",
                    spots_[i].told.what.at);
        }
        shelf_.wishes(wishes.data(), n);
    }
    void look_for_points(const PlaceData& d, const PlaceHost& host,
                         const places::Point* here) noexcept {
        spots_size_ = 0;
        const auto add = [&](const PlaceHost::Told& told, bool mine) noexcept {
            auto at = spots_size_++;
            Spot s{told, mine, 0, 0, map::spot_of(told.what.at)};
            if (here) {
                s.metres = places::distance(*here, told.what.at);
                s.turn = places::bearing(*here, told.what.at);
            }
            for (; at && spots_[at - 1].metres > s.metres; --at)
                spots_[at] = spots_[at - 1];
            spots_[at] = s;
        };
        for (std::size_t i = 0; i < d.mine.size(); ++i) {
            PlaceHost::Told own{};
            own.what = d.mine.at(i);
            add(own, true);
        }
        std::array<PlaceHost::Told, others_max> told{};
        const auto n = host.meetings(told.data(), told.size());
        for (std::size_t i = 0; i < n; ++i)
            add(told[i], false);
        // The one a page is about, as it is now; gone if it was taken back.
        const auto find = [this](Spot& s) noexcept {
            for (std::size_t i = 0; i < spots_size_; ++i)
                if (spots_[i].is(s)) {
                    s = spots_[i];
                    return;
                }
            s.told.what.at = {};
        };
        if (at_.told.what.at.valid()) find(at_);
        if (picked_.told.what.at.valid()) find(picked_);
    }
    const Known* known(const DeviceId& id) const noexcept {
        for (std::size_t i = 0; i < known_size_; ++i)
            if (known_[i].who == id) return &known_[i];
        return nullptr;
    }
    void list(Rows& rows, const PlaceData& d, const PlaceHost& host) const noexcept {
        switch (page_) {
            case Page::menu: {
                rows.add(Do::map);
                if (d.ways) rows.add(Do::way);
                rows.add(Do::share);
                rows.add(Do::here);
                if (shelf_.missing(d.viewer, d.passing, host)) rows.add(Do::missing);
                if (d.passing) rows.add(Do::shelf);
                rows.add(Do::lend);
                for (std::size_t i = 0; i < d.shares.size(); ++i)
                    if (!d.shares.at(i)->lent) rows.add(Do::sharing, i);
                for (std::size_t i = 0; i < known_size_; ++i)
                    rows.add(Do::person, i);
                for (std::size_t i = 0; i < spots_size_; ++i)
                    rows.add(Do::point, i);
                break;
            }
            case Page::here:
                if (here_) rows.add(Do::find);
                rows.add(Do::share);
                if (here_) rows.add(Do::name_it);
                if (d.mine.has_home() || d.mine.unsure())
                    rows.add(Do::home_off);
                else if (here_)
                    rows.add(Do::home);
                break;
            case Page::point:
                if (!at_.told.what.at.valid()) {
                    rows.add(Do::map);
                    break;
                }
                rows.add(Do::find);
                rows.add(Do::tell);
                rows.add(Do::forget);
                if (at_.mine && !d.mine.has_home() && !d.mine.unsure()) rows.add(Do::home);
                break;
            case Page::name:
            case Page::shelf:
            case Page::way:
            case Page::tracker:
                break;
            case Page::person: {
                const auto who = person(host, who_);
                if (d.people.find(who_)) rows.add(Do::find);
                if (const auto* t = host.tracker(who_)) {
                    const auto* p = d.paths.find(who_);
                    const bool path = p && p->size >= 2;
                    rows.add(Do::alarm);
                    rows.add(Do::apart);
                    if (!t->state.lent) rows.add(Do::seek);
                    rows.add(Do::look);
                    if (path) rows.add(Do::day);
                    if (path && d.ways) rows.add(Do::follow);
                    rows.add(Do::news);
                    if (t->state.lent) break;
                    rows.add(Do::routes);
                    rows.add(Do::setup);
                    break;
                }
                if (const auto* s = d.shares.of(who_); s && s->lent)
                    rows.add(Do::lend);
                else if (s)
                    rows.add(Do::sharing, shares_index(d));
                else if (who && (who->live || who->once))
                    rows.add(Do::share_to);
                if (const auto* p = d.paths.find(who_); p && p->size >= 2 && d.ways) {
                    rows.add(Do::follow);
                    if (d.ways->card() != places::WayKeeper::Card::none) rows.add(Do::keep_path);
                }
                if (who && who->live) rows.add(Do::ask);
                if (d.people.find(who_)) rows.add(Do::apart);
                if (rows.empty()) rows.add(Do::map);
                break;
            }
            case Page::day:
                for (std::size_t i = 0; i < day_.size(); ++i)
                    rows.add(Do::part, i);
                break;
            case Page::apart:
                for (std::size_t i = 0; i < PlaceNews::levels; ++i)
                    rows.add(Do::apart_to, i);
                break;
            case Page::lend:
                if (!is_zero(host.lent_to())) {
                    rows.add(Do::lend_off);
                    break;
                }
                for (std::size_t i = 0; i < host.place_people(); ++i)
                    if (host.place_person(i).path) rows.add(Do::lend_to, i);
                break;
            case Page::who:
                for (std::size_t i = 0; i < host.place_people(); ++i) {
                    const auto who = host.place_person(i);
                    if (path_only_ ? who.path : who.live || who.once) rows.add(Do::with, i);
                }
                break;
            case Page::exact:
                if (const auto who = person(host, who_); who && who->path) rows.add(Do::path);
                for (const std::size_t bits : {32u, 15u, 13u})
                    rows.add(Do::exact, bits);
                break;
            case Page::time:
                for (const std::size_t minutes : {0u, 60u, 240u, 480u})
                    if (minutes || !with_path_ || (d.ways && d.ways->way()->size() >= 2))
                        rows.add(Do::time, minutes);
                break;
            case Page::sharing:
                rows.add(Do::stop);
                rows.add(Do::map);
                break;
            case Page::map:
                break;
        }
    }
    std::size_t shares_index(const PlaceData& d) const noexcept {
        std::size_t i = 0;
        while (d.shares.at(i) && d.shares.at(i)->who != who_)
            ++i;
        return i;
    }
    void choose(const Row& row, PlaceData& d, PlaceHost& host, std::size_t screen_rows,
                std::uint64_t now) noexcept {
        switch (row.what) {
            case Do::map:
                return open_map(d, screen_rows, now, {});
            case Do::way:
                return open_way(d, host, now);
            case Do::here:
                return to(Page::here);
            case Do::shelf:
                map_middle_ = {};
                look_for_streets(d);
                shelf_.open();
                return to(Page::shelf);
            case Do::missing:
                map_middle_ = {};
                look_for_streets(d);
                shelf_.open_missing();
                return to(Page::shelf);
            case Do::share:
                asked_from_person_ = telling_ = path_only_ = false;
                return to(Page::who);
            case Do::point:
                at_ = spots_[row.index];
                return to(Page::point);
            case Do::name_it:
                if (const auto* here = d.finder.here(now)) name_place(here->at);
                return;
            case Do::tell:
                telling_ = true;
                path_only_ = false;
                return to(Page::who);
            case Do::forget:
                return forget_point(d, host, now);
            case Do::home:
                hide_home(d, host, now);
                return;
            case Do::home_off:
                d.mine.clear_home();
                host.keep(d.mine);
                return say("Your home is not hidden any more.", now);
            case Do::sharing:
                if (const auto* s = d.shares.at(row.index)) {
                    who_ = s->who;
                    to(Page::sharing);
                }
                return;
            case Do::person:
                who_ = known_[row.index].who;
                return to(Page::person);
            case Do::find: {
                const auto* there = page_ == Page::person ? d.people.find(who_) : nullptr;
                const auto* here = d.finder.here(now);
                if (page_ == Page::point) {
                    chosen_ = {};
                    picked_ = at_;
                    open_map(d, screen_rows, now, at_.told.what.at);
                } else if (there) {
                    picked_ = {};
                    chosen_ = who_;
                    open_map(d, screen_rows, now, there->at);
                } else if (here) {
                    open_map(d, screen_rows, now, here->at);
                    map_.follow(true);
                }
                return;
            }
            case Do::share_to:
                asked_from_person_ = true;
                path_only_ = false;
                return to(Page::exact);
            case Do::with:
                if (telling_) {
                    const bool ok = at_.told.what.at.valid() &&
                                    host.tell(host.place_person(row.index).id, at_.told.what);
                    to(Page::point);
                    return say(ok ? "Sent as a message." : "It could not be sent now.", now);
                }
                who_ = host.place_person(row.index).id;
                asked_from_person_ = false;
                bits_ = 32;
                with_path_ = path_only_;
                return to(path_only_ ? Page::time : Page::exact);
            case Do::ask:
                return say(host.ask_place(who_) ? "Asked. Their device answers if they allow it."
                                                : "LoRa is not on, or busy. Try again soon.",
                           now);
            case Do::path:
                bits_ = 32;
                with_path_ = true;
                return to(Page::time);
            case Do::follow:
                return follow_path(d, host, now);
            case Do::look: {
                auto l = tracker::line(tracker::Kind::look);
                (void)l.add(host.utc_now());
                host.order(who_, l);
                return say("Asked. It looks at the sky and tells you.", now);
            }
            case Do::alarm: {
                const auto* t = host.tracker(who_);
                using A = TrackerView::Alarm;
                const bool on = t && (t->alarm == A::wanted || t->alarm == A::rings);
                host.ring_tracker(who_, !on);
                return;
            }
            case Do::day:
                day_.look(d.paths.find(who_), host.utc_now());
                return to(Page::day);
            case Do::part:
                if (row.index >= day_.size()) return;
                chosen_ = who_;
                picked_ = {};
                return open_map(d, screen_rows, now, day_[row.index].at);
            case Do::apart:
                to(Page::apart);
                cursor_ = alert_level(d, host);
                return;
            case Do::apart_to:
                d.news.choose(who_, static_cast<unsigned>(row.index));
                to(Page::person);
                return say("Kept. Only this device knows it.", now);
            case Do::lend:
                return to(Page::lend);
            case Do::lend_to:
                return say(host.lend(host.place_person(row.index).id)
                               ? "On. It tells them where it is."
                               : "Four sharings run already. Stop one first.",
                           now);
            case Do::lend_off:
                (void)host.lend({});
                return say("Off. What they already got stays with them.", now);
            case Do::seek:
                tracker_.open_find(who_, host);
                return to(Page::tracker);
            case Do::news:
                return host.open_news(who_);
            case Do::routes:
                tracker_.open_routes(who_, host);
                return to(Page::tracker);
            case Do::setup:
                tracker_.open_setup(who_, host);
                return to(Page::tracker);
            case Do::keep_path:
                return keep_path(d, host, now);
            case Do::exact:
                bits_ = static_cast<std::uint8_t>(row.index);
                with_path_ = false;
                if (const auto who = person(host, who_); who && who->live) {
                    to(Page::time);
                } else if (!d.finder.here(now, Shares::fresh_ms)) {
                    say("Your place is not known yet. Wait for the satellites, then try again.",
                        now);
                } else {
                    const bool ok = host.message_place(who_, bits_);
                    to(from_person_ ? Page::person : Page::menu);
                    say(ok ? "Sent as a message." : "It could not be sent now.", now);
                }
                return;
            case Do::time: {
                const auto who = person(host, who_);
                if (!who || !d.shares.start(who_, who->group, bits_, row.index * 60000ull, now)) {
                    to(Page::menu);
                    return say("Four sharings run already. Stop one first.", now);
                }
                if (with_path_) {
                    d.shares.with_path(who_, host.dice() | 1u);
                    // The way they are told of is tracked from now on, unless it is.
                    auto& way = *d.ways->way();
                    if (row.index && !way.running()) way.start(host.dice(), now);
                }
                if (d.asked_by == who_) d.asked_at = 0;
                return to(Page::sharing);
            }
            case Do::stop:
                d.shares.stop(who_);
                to(from_person_ ? Page::person : Page::menu);
                return say("Stopped. What they already got stays with them.", now);
        }
    }
    // The tracker has one of its routes ready: it comes as a route from anybody.
    void fetch_route(PlaceData& d, PlaceHost& host, std::uint64_t now) noexcept {
        const auto* t = host.tracker(who_);
        if (!t || !t->giving || !d.passing) return;
        ShelfHost::Invited what{};
        char name[32];
        tracker_.route_name(host, name, sizeof name);
        host.route_taken(who_);
        what.what.name = map::route_title(name);
        what.what.bluetooth = true;
        what.who = who_;
        to(Page::shelf);
        shelf_.get(what, *d.passing, host, now);
    }
    // Somebody's path becomes the way the owner is led along, on to its end: that
    // is where they are.
    void follow_path(PlaceData& d, PlaceHost& host, std::uint64_t now) noexcept {
        auto& way = *d.ways->way();
        const auto* p = d.paths.find(who_);
        if (!p || p->size < 2) return;
        if (way.running() && !way.copy())
            return say("Your own route is being tracked. Stop it first.", now);
        char name[places::Way::name_max + 1];
        host.path_name(*p, name, sizeof name);
        way.load_begin(PlaceData::way_id(p->id), true);
        way.call(name);
        for (std::size_t i = 0; i < p->size; ++i)
            way.load(p->steps[i].at, p->steps[i].when, p->steps[i].gap);
        way.load_end(places::Way::State::following, true, now);
        d.followed = who_;
        way_.open();
        to(Page::way);
    }
    void keep_path(PlaceData& d, PlaceHost& host, std::uint64_t now) noexcept {
        const auto* p = d.paths.find(who_);
        if (!p) return;
        char name[places::Way::name_max + 1];
        host.path_name(*p, name, sizeof name);
        const bool ok = d.ways->save(name, PlaceData::way_id(p->id), p->size, [&](std::size_t i) {
            return places::WayKeeper::Foreign{p->steps[i].at, p->steps[i].when, p->steps[i].gap};
        });
        say(ok ? "Writing it onto your card..." : "One is being written. Try again.", now);
    }
    // One press begins; from then on it is a page.
    void open_way(PlaceData& d, PlaceHost& host, std::uint64_t now) noexcept {
        auto& way = *d.ways->way();
        // An older one may still be on its way from the card.
        if (way.state() == places::Way::State::none && !way.size() &&
            d.ways->card() != places::WayKeeper::Card::reading)
            way.start(host.dice(), now);
        way_.open();
        to(Page::way);
    }
    // The map with the owner in the middle, else with where the way ended.
    void show_way(PlaceData& d, std::size_t screen_rows, std::uint64_t now) noexcept {
        const auto& way = *d.ways->way();
        const auto* here = d.finder.here(now);
        chosen_ = {};
        picked_ = {};
        if (here)
            open_map(d, screen_rows, now, here->at);
        else if (way.size())
            open_map(d, screen_rows, now, way.at(way.length()));
        else
            open_map(d, screen_rows, now, {});
    }
    void open_map(PlaceData& d, std::size_t screen_rows, std::uint64_t now,
                  std::optional<places::Point> at) noexcept {
        const bool pager = screen_rows <= 8;
        const auto height =
            static_cast<std::uint16_t>(ui::picture_rows(screen_rows) * ui::row_height(screen_rows));
        const auto* here = d.finder.here(now);
        if (!at && here && !map_seen_) at = here->at;
        map_seen_ = map_seen_ || at;
        if (page_ != Page::map) map_from_ = page_;
        page_ = Page::map;
        note_ = nullptr;
        map_.open(d.viewer, pager ? 480 : 320, height, at);
        if (at && here && *at == here->at) map_.follow(true);
    }

    // ---- points the owner keeps ------------------------------------------------------
    void name_place(places::Point at) noexcept {
        name_from_ = page_;
        to(Page::name);
        new_ = {};
        new_.at = at;
    }
    bool name_input(Key key, char c, PlaceData& d, PlaceHost& host, std::uint64_t now) noexcept {
        const auto n = std::strlen(new_.name);
        if (key == Key::back) {
            to(name_from_);
        } else if (key == Key::erase) {
            if (n) new_.name[n - 1] = 0;
        } else if (key == Key::character) {
            if (c > ' ' || (c == ' ' && n))
                if (n < places::Meeting::name_max && c < 127 && c != ':') new_.name[n] = c;
        } else if (key == Key::select) {
            keep_new(d, host, now);
        }
        return true;
    }
    void keep_new(PlaceData& d, PlaceHost& host, std::uint64_t now) noexcept {
        auto m = new_;
        m.call(new_.name);
        for (unsigned i = 1; !*m.name; ++i) {
            char name[sizeof m.name];
            fit(name, sizeof name, "Place %u", i);
            bool taken = false;
            for (std::size_t k = 0; k < d.mine.size(); ++k)
                taken = taken || std::strcmp(d.mine.at(k).name, name) == 0;
            if (!taken) m.call(name);
        }
        if (!d.mine.keep(m)) return say("Eight places are kept already. Remove one first.", now);
        host.keep(d.mine);
        at_ = {};
        at_.mine = true;
        at_.told.what = m;
        look_around(d, host, now);
        to(Page::point);
        say("Kept with your contacts.", now);
    }
    void forget_point(PlaceData& d, PlaceHost& host, std::uint64_t now) noexcept {
        const char* done = "Removed, and its message, too.";
        if (at_.mine) {
            done = host.know(at_.told.what.name) ? "Removed. They are told that it is off."
                                                 : "Removed.";
            host.take_back(at_.told.what.name);
            for (std::size_t i = d.mine.size(); i-- > 0;)
                if (std::strcmp(d.mine.at(i).name, at_.told.what.name) == 0) d.mine.remove(i);
            host.keep(d.mine);
        } else {
            host.forget(at_.told);
        }
        at_ = {};
        look_around(d, host, now);
        to(Page::menu);
        say(done, now);
    }
    void hide_home(PlaceData& d, PlaceHost& host, std::uint64_t now) noexcept {
        const auto* here = d.finder.here(now);
        if (page_ != Page::point && !here) return;
        d.mine.set_home(page_ == Page::point ? at_.told.what.at : here->at, host.dice());
        host.keep(d.mine);
        say(d.miles ? "Hidden. Within about 500 yards others get only the region."
                    : "Hidden. Within about 500 m others get only the region.",
            now);
    }
    void draw_name(ui::Page& p, const KeyLabels& keys) const noexcept {
        title(p, ui::ic::flag, "Keep this place");
        char text[64];
        places::point_words(new_.at, text, sizeof text);
        p.add(Role::muted, text);
        p.add(Role::text, "What do you call it?");
        p.gap();
        fit(text, sizeof text, "  %s_", new_.name);
        p.anchor = p.add(Role::focus, text);
        p.gap();
        if (note_)
            notice_lines(p, note_);
        else
            ui::para(p, Role::muted, "Such as Car, Camp or Old mill. Nobody is told yet.", 38);
        fit(text, sizeof text, "%s: keep  %s: back", keys.send, keys.back);
        hint(p, text);
    }

    // ---- the map -------------------------------------------------------------------
    // Letters move and zoom, so that both devices work the same; the wheel zooms
    // on the Pager, the trackball moves on the T-Deck Plus (App::map_keys).
    bool leave_map() noexcept {  // false: back to where it was opened straight from
        map_.close();
        page_ = map_from_;
        note_ = nullptr;
        return !std::exchange(straight_, false);
    }
    bool map_input(Key key, char c, PlaceData& d, PlaceHost& host, std::uint64_t now) noexcept {
        if (key == Key::back || key == Key::erase || (key == Key::character && c == 'q')) {
            return leave_map();
        }
        if (key == Key::up || key == Key::down || key == Key::select) {
            map_.zoom(key != Key::down);
            return true;
        }
        if (key != Key::character) return true;
        constexpr int step = 64;
        switch (c) {
            case 'w':
                map_.pan(0, -step);
                break;
            case 's':
                map_.pan(0, step);
                break;
            case 'a':
                map_.pan(-step, 0);
                break;
            case 'd':
                map_.pan(step, 0);
                break;
            case 'i':
            case 'o':
                map_.zoom(c == 'i');
                break;
            case 'm':
                if (const auto* here = d.finder.here(now)) {
                    map_.go(here->at);
                    map_.follow(true);
                } else {
                    say("Your place is not known yet.", now);
                }
                break;
            case 'p':
                next(d, now);
                break;
            case 'l':
                load_here(d, now);
                break;
            case 't':  // tracking begins, and the map stays; else the page about it
                if (!d.ways) break;
                if (const bool begins = d.ways->way()->state() == places::Way::State::none;
                    begins) {
                    open_way(d, host, now);
                    if (d.ways->way()->state() != places::Way::State::none) {
                        page_ = Page::map;
                        say("Your route is tracked from here.", now);
                        break;
                    }
                    map_.close();
                } else {
                    (void)leave_map();
                    way_.open();
                    to(Page::way);
                }
                break;
            case 'b':
                if (d.viewer) d.viewer->light(!d.viewer->light());
                break;
            case 'n': {  // a point of our own in the middle
                const auto at = map::point_of(map_.view());
                (void)leave_map();
                name_place(at);
                break;
            }
            default:
                break;
        }
        return true;
    }
    // Whether there are no streets on the card for the middle of the map, though
    // somebody looks closely enough to want some.
    bool lacks_streets(const PlaceData& d) const noexcept {
        return d.viewer && d.viewer->knows() && d.passing && d.passing->mover.has_streets() &&
               map_.view().zoom >= 9 && !d.viewer->streets_at(map::point_of(map_.view()), 0);
    }
    void load_here(PlaceData& d, std::uint64_t now) noexcept {
        if (!d.passing || !d.passing->mover.has_streets()) return;
        const auto at = map::point_of(map_.view());
        if (d.viewer && d.viewer->streets_at(at, 0)) return say("The streets are here.", now);
        (void)leave_map();
        map_middle_ = at;
        look_for_streets(d);
        shelf_.open_missing();
        to(Page::shelf);
    }
    // Which of the people and points, in this order, has its name written out.
    std::size_t marked() const noexcept {
        for (std::size_t i = 0; i < known_size_; ++i)
            if (known_[i].who == chosen_) return i;
        for (std::size_t i = 0; i < spots_size_; ++i)
            if (picked_.told.what.at.valid() && spots_[i].is(picked_)) return known_size_ + i;
        return known_size_ + spots_size_;
    }
    void next(const PlaceData& d, std::uint64_t now) noexcept {
        const auto all = known_size_ + spots_size_;
        if (!all) return say("Nobody has sent you their place yet.", now);
        const auto at = marked() + 1 < all ? marked() + 1 : 0;
        chosen_ = {};
        picked_ = {};
        if (at < known_size_) {
            chosen_ = known_[at].who;
            if (const auto* there = d.people.find(chosen_)) map_.go(there->at);
        } else {
            picked_ = spots_[at - known_size_];
            map_.go(picked_.told.what.at);
        }
        map_.follow(false);
    }

    // ---- drawing --------------------------------------------------------------------
    static constexpr const char* path_words = "Exactly, and the way you walk";
    static const char* exact_words(unsigned bits, bool miles) noexcept {
        if (bits >= 32) return "Exactly where you are";
        if (miles) return bits == 15 ? "The area, about half a mile" : "The region, about 2 miles";
        return bits == 15 ? "The area, about 700 m" : "The region, about 3 km";
    }
    static void minutes_words(std::uint64_t ms, char* out, std::size_t size) noexcept {
        const auto m = static_cast<unsigned>((ms + 59999) / 60000);
        if (m < 60)
            fit(out, size, "%u min", m);
        else
            fit(out, size, "%u h %02u min", m / 60, m % 60);
    }
    // "1.2 km NE", or nothing while our own place is not known.
    void where_words(const PlaceData& d, double metres, unsigned turn, char* out,
                     std::size_t size) const noexcept {
        if (size) out[0] = 0;
        if (!here_) return;
        char far[16];
        places::distance_words(metres, d.miles, far, sizeof far);
        fit(out, size, "%s %s", far, places::short_direction(turn));
    }
    void head(ui::Page& p, const PlaceData& d, const PlaceHost& host,
              std::uint64_t now) const noexcept {
        const auto who = person(host, who_);
        const char* name = who ? who->name : "?";
        char text[64], t[24];
        switch (page_) {
            case Page::menu:
                title(p, ui::ic::pin, "Places");
                own_place(p, d, now);
                if (d.asked(now))
                    if (const auto asks = person(host, d.asked_by)) {
                        fit(text, sizeof text, "%s asks where you are.", asks->name);
                        p.add(Role::warn, text);
                    }
                break;
            case Page::here:
                title(p, ui::ic::pin, "Where am I?");
                if (const auto* here = d.finder.here(now)) {
                    places::point_words(here->at, text, sizeof text);
                    p.add(Role::strong, text);
                    places::distance_words(here->about_m, d.miles, t, sizeof t);
                    ui::addf(p, Role::text, "Good to about %s, %u satellites", t,
                             static_cast<unsigned>(here->satellites));
                    ui::addf(p, Role::text, "%d %s above the sea",
                             d.miles ? static_cast<int>(here->height_m * 3.28084) : here->height_m,
                             d.miles ? "ft" : "m");
                    if (here->speed_cm >= walking)
                        ui::addf(
                            p, Role::text, "Going %s, %u %s", places::direction(here->course),
                            static_cast<unsigned>(here->speed_cm * 36u / (d.miles ? 1609u : 1000u)),
                            d.miles ? "mph" : "km/h");
                }
                own_place(p, d, now);
                home_words(p, d, now);
                p.gap();
                break;
            case Page::point:
                draw_point(p, d, now);
                break;
            case Page::name:
            case Page::shelf:
            case Page::way:
            case Page::tracker:
                break;
            case Page::apart:
                p.tone = ui::hue_of(name);
                fit(text, sizeof text, "%s: place alert", name);
                title(p, ui::ic::pin, text);
                ui::para(p, Role::text,
                         "This far from where you looked last is news. Every place is on the "
                         "map anyway.",
                         38);
                break;
            case Page::day:
                p.tone = ui::hue_of(name);
                fit(text, sizeof text, "%s: its day", name);
                title(p, ui::ic::clock, text);
                if (!day_.size()) p.add(Role::text, "Nothing is known yet.");
                break;
            case Page::lend: {
                title(p, ui::ic::pin, "This device as a tracker");
                const auto to = person(host, host.lent_to());
                if (to) {
                    ui::addf(p, Role::strong, "%s follows this device", to->name);
                    ui::para(p, Role::text,
                             "Exactly and all the time, also what was missed while out of reach. "
                             "They can let it ring.",
                             38);
                } else {
                    ui::para(p, Role::text,
                             "One contact sees where it is, all the time, until you switch it off. "
                             "Who?",
                             38);
                    bool any = false;
                    for (std::size_t i = 0; i < host.place_people(); ++i)
                        any = any || host.place_person(i).path;
                    if (!any) p.add(Role::muted, "Pair with somebody first.");
                }
                p.gap();
                break;
            }
            case Page::person: {
                if (const auto* tag = host.tracker(who_)) {
                    draw_tracker(p, d, host, *tag, name, now);
                    break;
                }
                p.tone = ui::hue_of(name);
                title(p, ui::ic::person, name);
                const auto* there = d.people.find(who_);
                if (!there) {
                    ui::para(p, Role::text, "You do not know where they are.", 38);
                    p.gap();
                    break;
                }
                if (const auto* k = known(who_))
                    way_words(p, d, k->metres, k->turn, std::max<std::uint32_t>(there->about_m, 30),
                              now);
                if (const auto* path = d.paths.find(who_)) draw_path(p, d, *path, now);
                ago_words(now - there->when, t, sizeof t);
                const char* seen = there->told ? "Told you" : "Seen there";
                if (there->about_m > 30) {
                    char about[16];
                    places::distance_words(there->about_m, d.miles, about, sizeof about);
                    ui::addf(p, Role::text, "%s %s, only to %s", seen, t, about);
                } else {
                    ui::addf(p, Role::text, "%s %s", seen, t);
                }
                places::point_words(there->at, text, sizeof text);
                p.add(Role::muted, text);
                if (!d.finder.here(now)) own_place(p, d, now);
                break;
            }
            case Page::who:
                if (telling_)
                    fit(text, sizeof text, "Tell %s to", at_.told.what.name);
                else if (path_only_)
                    fit(text, sizeof text, "Share your path with");
                else
                    fit(text, sizeof text, "Share your place with");
                title(p, telling_ ? ui::ic::flag : ui::ic::pin, text);
                break;
            case Page::exact:
                fit(text, sizeof text, "%s gets", name);
                title(p, ui::ic::pin, text);
                break;
            case Page::time:
                fit(text, sizeof text, "%s gets it", name);
                title(p, ui::ic::pin, text);
                break;
            case Page::sharing:
                draw_sharing(p, d, name, now);
                break;
            case Page::map:
                break;
        }
    }
    // A tracker (v0.1.268): where it is and what it does, how long ago, and whether
    // something is missing. Three lines, so that the alarm is on the same screen.
    void draw_tracker(ui::Page& p, const PlaceData& d, const PlaceHost& host, const TrackerView& t,
                      const char* name, std::uint64_t now) const noexcept {
        p.tone = ui::hue_of(name);
        title(p, ui::ic::pin, name);
        char text[48], more[24] = "", ago[24];
        const auto* there = d.people.find(who_);
        const auto* path = d.paths.find(who_);
        float speed = 0;
        unsigned to = 0;
        if (path && now - path->heard < 5ull * 60 * 1000 && path->moving(speed, to))
            fit(more, sizeof more, "moving %u %s",
                static_cast<unsigned>(std::lround(speed * (d.miles ? 2.23694f : 3.6f))),
                d.miles ? "mph" : "km/h");
        else if (t.heard && !t.state.moving)
            fit(more, sizeof more, "at rest");
        const auto* k = known(who_);
        if (!there) {
            p.add(Role::text, "No place yet. It needs the open sky.");
        } else if (k && here_ && k->metres < std::max<double>(there->about_m, 30)) {
            ui::addf(p, Role::strong, "Close to you%s%s", *more ? ", " : "", more);
        } else if (k && here_) {
            places::distance_words(k->metres, d.miles, text, sizeof text);
            ui::addf(p, Role::strong, "%s %s%s%s", text, places::direction(k->turn),
                     *more ? ", " : "", more);
        } else {
            ui::addf(p, Role::strong, "%s", *more ? more : "Its place is on the map");
        }
        if (there || t.heard) {
            const auto level = path && path->level ? path->level : t.state.level;
            ago_words(now - (there ? there->when : t.heard), ago, sizeof ago);
            if (level)
                ui::addf(p, level <= 20 ? Role::warn : Role::text, "%s, battery %u%%", ago,
                         static_cast<unsigned>(level - 1));
            else
                p.add(Role::text, ago);
        }
        draw_missing(p, host, t, path, now);
        p.gap();
    }
    void draw_missing(ui::Page& p, const PlaceHost& host, const TrackerView& t,
                      const TheirPath* path, std::uint64_t now) const noexcept {
        using A = TrackerView::Alarm;
        char when[32] = "";
        if (t.alarm == A::rings) {
            const auto left = static_cast<unsigned>((t.alarm_until - now) / 1000);
            ui::addf(p, Role::warn, "It is ringing, %u:%02u more", left / 60, left % 60);
        } else if (t.alarm == A::wanted && t.alarm_tries >= Trackers::tries_max) {
            p.add(Role::warn, "It rings as soon as it hears this.");
        } else if (t.alarm == A::wanted) {
            p.add(Role::warn, "Calling it...");
        } else if (t.alarm == A::old) {
            p.add(Role::warn, "It needs its new program for that.");
        } else if (path && path->lacks()) {
            if (path->complete) host.when_words(path->complete, when, sizeof when);
            if (now - path->heard < 3ull * 60 * 1000)
                ui::addf(p, Role::muted, "Getting what was missed%s%s", *when ? " since " : "",
                         when);
            else
                ui::addf(p, Role::muted, "Places are missing%s%s", *when ? " since " : "", when);
        } else if (t.lost) {
            p.add(Role::warn, "Out of reach. It sends what you miss.");
        }
    }
    std::size_t draw_part(ui::Page& p, bool focus, const DayPart& part, const PlaceData& d,
                          const PlaceHost& host) const noexcept {
        char text[40], far[20], from[32];
        host.when_words(part.from, from, sizeof from);
        const auto minutes = static_cast<unsigned>((part.to - part.from) / 60);
        if (part.stay) {
            if (minutes < 60)
                fit(far, sizeof far, "%u min", minutes);
            else
                fit(far, sizeof far, "%u h %02u", minutes / 60, minutes % 60);
        } else {
            places::distance_words(part.metres, d.miles, far, sizeof far);
        }
        fit(text, sizeof text, "%s %s", from,
            part.open   ? "here since"
            : part.stay ? "stayed"
                        : "went");
        return menu(p, focus, part.stay ? ui::green : ui::violet,
                    part.stay ? ui::ic::pin : ui::ic::steps, text, far);
    }
    // How they move, and how long the path is that they have told.
    static void draw_path(ui::Page& p, const PlaceData& d, const TheirPath& path,
                          std::uint64_t now) noexcept {
        float speed = 0;
        unsigned to = 0;
        if (now - path.heard < 5ull * 60 * 1000 && path.moving(speed, to))
            ui::addf(p, Role::text, "On the move %s, %u %s", places::direction(to),
                     static_cast<unsigned>(std::lround(speed * (d.miles ? 2.23694f : 3.6f))),
                     d.miles ? "mph" : "km/h");
        if (path.level)
            ui::addf(p, path.level <= 20 ? Role::warn : Role::text, "Their battery %u%%",
                     static_cast<unsigned>(path.level - 1));
        if (path.size < 2) return;
        char far[16];
        places::distance_words(path.length, d.miles, far, sizeof far);
        ui::addf(p, Role::text, "Their path%s: %s%s", path.ended ? "" : " so far", far,
                 path.lacks() ? ", with a gap" : "");
    }
    // "1.2 km to the north", and what that is while one walks.
    void way_words(ui::Page& p, const PlaceData& d, double metres, unsigned turn, double close,
                   std::uint64_t now) const noexcept {
        if (!here_) return;
        char far[16];
        places::distance_words(metres, d.miles, far, sizeof far);
        if (metres < close)
            p.add(Role::strong, "Close to you");
        else
            ui::addf(p, Role::strong, "%s to the %s", far, places::direction(turn));
        const auto* here = d.finder.here(now);
        if (here && here->speed_cm >= walking && metres > 30)
            ui::addf(p, Role::text, "As you walk now: %s", places::side(turn, here->course));
    }
    void draw_point(ui::Page& p, const PlaceData& d, std::uint64_t now) const noexcept {
        const auto& told = at_.told;
        p.tone = ui::amber;
        title(p, ui::ic::flag, *told.what.name ? told.what.name : "Meeting point");
        if (!told.what.at.valid()) {
            p.add(Role::text, "It has been taken back, or is old.");
            p.gap();
            return;
        }
        way_words(p, d, at_.metres, at_.turn, 30, now);
        char text[40];
        if (at_.mine) {
            p.add(Role::text, "Yours, kept with your contacts");
        } else if (told.dated) {
            ago_words(told.ago, text, sizeof text);
            ui::addf(p, Role::text, "From %s, %s", told.from.chars.data(), text);
        } else {
            ui::addf(p, Role::text, "From %s", told.from.chars.data());
        }
        places::point_words(told.what.at, text, sizeof text);
        p.add(Role::muted, text);
        if (!d.finder.here(now)) own_place(p, d, now);
    }
    void home_words(ui::Page& p, const PlaceData& d, std::uint64_t now) const noexcept {
        if (d.mine.unsure())
            ui::para(p, Role::warn,
                     "Your home zone could not be read. Until you set it anew others get only the "
                     "region.",
                     38);
        else if (const auto* here = d.finder.here(now); here && d.mine.at_home(here->at))
            p.add(Role::muted, "Home zone: others get the region.");
        else if (d.mine.has_home())
            p.add(Role::muted, "Your home is hidden.");
    }
    static constexpr std::uint16_t walking = 80;  // cm a second: the course means something
    void own_place(ui::Page& p, const PlaceData& d, std::uint64_t now) const noexcept {
        using State = places::Finder::State;
        char t[24];
        switch (d.finder.state(now)) {
            case State::found:
                if (page_ == Page::menu) {
                    places::distance_words(d.finder.here(now)->about_m, d.miles, t, sizeof t);
                    ui::addf(p, Role::muted, "Your place is known to about %s.", t);
                }
                return;
            case State::absent:
                p.add(Role::warn, "This device has no GPS receiver.");
                return;
            case State::silent:
                p.add(Role::warn, "The GPS receiver does not answer.");
                return;
            case State::off:
            case State::looking:
                break;
        }
        if (d.finder.here(now)) {
            ago_words(d.finder.age(now), t, sizeof t);
            ui::addf(p, Role::muted, "From %s. Looking again...", t);
            return;
        }
        const auto heard = d.finder.in_view();
        if (heard)
            ui::addf(p, Role::muted, "Looking for satellites, %u heard...", heard);
        else
            p.add(Role::muted, "Looking for satellites...");
        if (page_ == Page::here || d.finder.looking_for(now) > 60000)
            ui::para(p, Role::muted,
                     "Under the open sky it takes about half a minute. Indoors they are often not "
                     "heard at all.",
                     38);
    }
    void draw_sharing(ui::Page& p, const PlaceData& d, const char* name,
                      std::uint64_t now) const noexcept {
        title(p, ui::ic::pin, "Sharing your place");
        const auto* s = d.shares.of(who_);
        if (!s) {
            p.add(Role::text, "It has ended.");
            return;
        }
        char t[24];
        if (s->once) {
            ui::addf(p, Role::strong, "With %s, once", name);
        } else {
            minutes_words(s->until - now, t, sizeof t);
            ui::addf(p, Role::strong, "With %s, %s more", name, t);
        }
        p.add(Role::text, s->path ? path_words : exact_words(s->bits, d.miles));
        if (s->path && s->telling.answering()) p.add(Role::muted, "Sending the way so far.");
        if (s->sent_at && s->told < s->bits) p.add(Role::muted, "Near your home only the region.");
        ago_words(now - s->sent_at, t, sizeof t);
        using State = Share::State;
        switch (s->state) {
            case State::waiting:
                p.add(Role::muted, d.finder.here(now, Shares::fresh_ms)
                                       ? "On its way..."
                                       : "Waiting for satellites. Go outside.");
                break;
            case State::sent:
                ui::addf(p, Role::muted, "Sent %s", t);
                break;
            case State::delivered:
                ui::addf(p, Role::muted, "Their device got it %s", t);
                break;
            case State::failed:
                ui::addf(p, Role::warn, "Sent %s, but no answer", t);
                break;
        }
        p.gap();
    }
    std::size_t draw_row(ui::Page& p, bool focus, const Row& r, const PlaceData& d,
                         const PlaceHost& host, std::uint64_t now) const noexcept {
        char text[48], right[24];
        switch (r.what) {
            case Do::map:
                return menu(p, focus, ui::sky, ui::ic::map, "Map");
            case Do::way: {
                const auto& way = *d.ways->way();
                if (way.state() == places::Way::State::none)
                    return menu(p, focus, ui::violet, ui::ic::steps, "Track my route");
                WayPage::length_words(way, d.miles, right, sizeof right);
                return menu(p, focus, ui::violet, ui::ic::steps, "My route", right);
            }
            case Do::here:
                return menu(p, focus, ui::mint, ui::ic::pin, "Where am I?");
            case Do::shelf:
                return menu(p, focus, ui::sky, ui::ic::note, "Maps on the card",
                            d.passing->mover.busy() ? "at work"
                            : shelf_.waits(host)    ? "new"
                                                    : nullptr);
            case Do::missing:
                return menu(p, focus, ui::amber, ui::ic::plus, "Load missing maps");
            case Do::share:
                return menu(p, focus, ui::amber, ui::ic::send, "Share my place");
            case Do::sharing: {
                const auto* s = d.shares.at(r.index);
                if (!s) return ui::Page::none;
                const auto who = person(host, s->who);
                fit(text, sizeof text, "Sharing with %s", who ? who->name : "?");
                if (s->once)
                    fit(right, sizeof right, "once");
                else
                    minutes_words(s->until - now, right, sizeof right);
                return menu(p, focus, ui::amber, ui::ic::pin, text, right);
            }
            case Do::person: {
                const auto& k = known_[r.index];
                char face[8], left[ui::line_bytes + 1];
                avatar(face, sizeof face, k.name);
                fit(left, sizeof left, "%s %s", face, k.name);
                where_words(d, k.metres, k.turn, right, sizeof right);
                if (const auto* there = d.people.find(k.who); there && !*right)
                    ago_words(now - there->when, right, sizeof right);
                return row(p, focus, left, right);
            }
            case Do::point: {
                const auto& s = spots_[r.index];
                where_words(d, s.metres, s.turn, right, sizeof right);
                const char* name = *s.told.what.name ? s.told.what.name : "Meeting point";
                char flag[4], left[ui::line_bytes + 1];
                tinted(flag, sizeof flag, ui::amber, ui::ic::flag);
                fit(left, sizeof left, "%s  %s", flag, name);
                return row(p, focus, left, right);
            }
            case Do::name_it:
                return menu(p, focus, ui::amber, ui::ic::flag, "Keep this place");
            case Do::tell:
                return menu(p, focus, ui::amber, ui::ic::send, "Tell it to someone");
            case Do::forget:
                fit(text, sizeof text, "%s",
                    at_.mine && host.know(at_.told.what.name) ? "Remove it and tell them"
                                                              : "Remove it");
                return menu(p, focus, ui::coral, ui::ic::cross, text);
            case Do::home:
                return menu(
                    p, focus, ui::violet, ui::ic::home,
                    page_ == Page::point ? "Hide my place around it" : "Hide my place around here");
            case Do::home_off:
                return menu(p, focus, ui::violet, ui::ic::home, "Stop hiding my home");
            case Do::find:
                return menu(p, focus, ui::sky, ui::ic::map, "Show it on the map");
            case Do::share_to:
                return menu(p, focus, ui::amber, ui::ic::send, "Share my place with them");
            case Do::ask:
                return menu(p, focus, ui::violet, ui::ic::chat, "Ask where they are");
            case Do::with: {
                const auto who = host.place_person(r.index);
                char face[8], left[ui::line_bytes + 1];
                if (who.group)
                    fit(face, sizeof face, "%c%c%c", ui::mk::avatar(ui::violet), ui::ic::lock,
                        ui::mk::end);
                else
                    avatar(face, sizeof face, who.name);
                fit(left, sizeof left, "%s %s", face, who.name);
                return row(p, focus, left, who.group ? "everyone on it" : "");
            }
            case Do::exact:
                return menu(p, focus,
                            r.index >= 32   ? ui::coral
                            : r.index == 15 ? ui::amber
                                            : ui::mint,
                            ui::ic::pin, exact_words(static_cast<unsigned>(r.index), d.miles));
            case Do::path:
                return menu(p, focus, ui::violet, ui::ic::steps, path_words);
            case Do::follow:
                return menu(p, focus, ui::violet, ui::ic::steps,
                            host.tracker(who_) ? "Lead me along its path" : "Follow their path");
            case Do::look:
                return menu(p, focus, ui::sky, ui::ic::link, "Where is it now?");
            case Do::alarm: {
                const auto* t = host.tracker(who_);
                using A = TrackerView::Alarm;
                const bool on = t && (t->alarm == A::wanted || t->alarm == A::rings);
                return menu(p, focus, ui::coral, ui::ic::bell,
                            on ? "Stop the alarm" : "Ring its alarm");
            }
            case Do::apart:
                return menu(p, focus, ui::green, ui::ic::pin, "Place alert after",
                            PlaceNews::words(alert_level(d, host), d.miles));
            case Do::apart_to:
                return menu(p, focus, ui::green,
                            r.index == alert_level(d, host) ? ui::ic::check : ui::ic::pin,
                            PlaceNews::words(static_cast<unsigned>(r.index), d.miles));
            case Do::day:
                return menu(p, focus, ui::violet, ui::ic::clock, "Where it was");
            case Do::part:
                return draw_part(p, focus, day_[r.index], d, host);
            case Do::lend:
                return menu(p, focus, ui::coral, ui::ic::pin, "This device as a tracker",
                            person(host, host.lent_to()) ? "on" : nullptr);
            case Do::lend_to:
                return menu(p, focus, ui::mint, ui::ic::person, host.place_person(r.index).name);
            case Do::lend_off:
                return menu(p, focus, ui::coral, ui::ic::cross, "Stop being a tracker");
            case Do::seek:
                return menu(p, focus, ui::amber, ui::ic::bell, "Find it close by");
            case Do::news:
                if (const auto n = host.news_of(who_))
                    fit(text, sizeof text, "%u new", static_cast<unsigned>(n));
                else
                    *text = 0;
                return menu(p, focus, ui::coral, ui::ic::chat, "Its messages", text);
            case Do::routes:
                return menu(p, focus, ui::violet, ui::ic::note, "Routes on it");
            case Do::setup:
                return menu(p, focus, ui::sky, ui::ic::gear, "Its settings");
            case Do::keep_path:
                return menu(p, focus, ui::sky, ui::ic::note, "Keep it on my card");
            case Do::time:
                if (r.index)
                    fit(text, sizeof text, "For %u hour%s", static_cast<unsigned>(r.index / 60),
                        r.index == 60 ? "" : "s");
                else
                    fit(text, sizeof text, with_path_ ? "Once, the way so far" : "Once, now");
                return menu(p, focus, ui::amber, ui::ic::clock, text);
            case Do::stop:
                return menu(p, focus, ui::coral, ui::ic::cross, "Stop sharing");
        }
        return ui::Page::none;
    }
    void foot(ui::Page& p, const PlaceData& d, const PlaceHost& host) const noexcept {
        p.gap();
        switch (page_) {
            case Page::who: {
                bool any = false;
                for (std::size_t i = 0; i < host.place_people(); ++i)
                    any = any ||
                          (path_only_ ? host.place_person(i).path
                                      : host.place_person(i).live || host.place_person(i).once);
                if (!any && path_only_)
                    ui::para(p, Role::text,
                             "Nobody to share a path with yet. It goes to people whose Meshable "
                             "device you have paired with, over LoRa or Bluetooth.",
                             38);
                else if (!any)
                    ui::para(p, Role::text,
                             "Nobody to share with yet. Add a contact first, and turn LoRa or "
                             "Bluetooth on.",
                             38);
                else if (telling_)
                    ui::para(p, Role::muted,
                             "It goes as a message, and stands on their map for a week.", 38);
                else
                    ui::para(p, Role::muted, "Only who you choose gets it, sealed for them.", 38);
                break;
            }
            case Page::exact: {
                const auto who = person(host, who_);
                if (at_home_)
                    ui::para(p, Role::muted,
                             "You are near your home: whatever you choose, they get the region.",
                             38);
                else if (who && !who->live)
                    ui::para(p, Role::muted, "It goes once, as a message they can keep.", 38);
                break;
            }
            case Page::time:
                if (with_path_) {
                    ui::para(p, Role::muted,
                             "They see it on their own map: places and times, no map is sent. Near "
                             "your home it has a gap. Your route is tracked meanwhile.",
                             38);
                    break;
                }
                ui::para(p, Role::muted,
                         "It is sent when you have moved, or every 15 minutes, and ends by itself. "
                         "A restart ends it, too.",
                         38);
                break;
            case Page::sharing:
                if (d.shares.of(who_) && !d.shares.of(who_)->once)
                    ui::para(p, Role::muted,
                             "The GPS receiver stays on until then. The pin at the top of every "
                             "page says so.",
                             38);
                break;
            case Page::menu:
                if (!known_size_) p.add(Role::muted, "Nobody has sent you their place yet.");
                break;
            default:
                break;
        }
    }
    void draw_map(ui::Page& p, const PlaceData& d, const PlaceHost& host, std::uint64_t now,
                  const KeyLabels& keys) const noexcept {
        std::array<MapPage::Person, PeoplePlaces::capacity + MyPlaces::capacity + others_max>
            shown{};
        const auto chosen = marked(), all = known_size_ + spots_size_;
        for (std::size_t i = 0; i < known_size_; ++i)
            shown[i] = {known_[i].name, known_[i].spot, false};
        for (std::size_t i = 0; i < spots_size_; ++i)
            shown[known_size_ + i] = {spots_[i].told.what.name, spots_[i].spot, true};
        char text[48];
        fit(text, sizeof text, "%s", map_.working() ? "Map, loading..." : "Map");
        if (chosen < all) {
            char far[24];
            const bool point = chosen >= known_size_;
            where_words(d, point ? spots_[chosen - known_size_].metres : known_[chosen].metres,
                        point ? spots_[chosen - known_size_].turn : known_[chosen].turn, far,
                        sizeof far);
            fit(text, sizeof text, "Map  %s %s", shown[chosen].name, far);
        }
        const auto* way = d.ways ? d.ways->way() : nullptr;
        char lead[48] = "";
        bool warn = false;
        const bool led = way && WayPage::lead_words(*way, d.miles, lead, sizeof lead, warn);
        if (led && !way->guide().arrived && chosen >= all) {
            char far[24];
            WayPage::length_words(*way, d.miles, far, sizeof far);
            fit(text, sizeof text, "Map  %s", far);
        }
        title(p, ui::ic::map, text);
        // The path of the one whose name is written out, else the last one told.
        const auto* path = chosen < known_size_ ? d.paths.find(known_[chosen].who) : nullptr;
        if (chosen >= known_size_) path = d.paths.latest();
        on_map_ = path ? path->who : DeviceId{};
        std::uint8_t hue = ui::violet;
        for (std::size_t i = 0; path && i < known_size_; ++i)
            if (known_[i].who == path->who) hue = ui::hue_of(known_[i].name);
        const auto* tag =
            chosen < known_size_ ? host.tracker(known_[chosen].who) : host.tracker(on_map_);
        p.picture = &map_.picture(d.finder.here(now), shown.data(), all, chosen, d.miles, way, lead,
                                  warn, path, hue, tag ? &tag->state.fence : nullptr);
        using Maps = map::Viewer::Maps;
        if (note_)
            p.add_footer(Role::warn, note_);
        else if (map_.maps() == Maps::unusable)
            p.add_footer(Role::muted, "The card's map has unsuited pictures.");
        else if (map_.maps() == Maps::some && lacks_streets(d))
            p.add_footer(Role::muted, "L: load the streets here");
        else if (map_.maps() == Maps::none || map_.maps() == Maps::no_card)
            p.add_footer(Role::muted, d.passing ? "No map yet: Places, Maps on the card"
                                                : "No map card. See meshable.org/maps");
        // More keys than a line of the Pager has room for: they take turns.
        const auto turn = now / 4000 % (way ? 4 : 3);
        constexpr const char* deck[] = {"I: in  O: out  M: me  Q: back",
                                        "P: next  N: keep this place  Q: back",
                                        "B: bright or dark  Q: back", "T: track my route  Q: back"};
        constexpr const char* pager[] = {
            "Wheel: zoom  WASD: move  ALT: back", "M: me  P: next  N: keep  ALT: back",
            "B: bright or dark  ALT: back", "T: track my route  ALT: back"};
        hint(p, (keys.typing ? pager : deck)[turn]);
    }

    Page map_from_{};
    DeviceId who_{}, chosen_{};
    std::uint8_t bits_{32};
    bool straight_{};  // the map was opened from outside these pages
    bool from_person_{}, asked_from_person_{}, map_seen_{}, telling_{}, at_home_{};
    DeviceId watched_{};              // whose path is on the screen
    mutable DeviceId on_map_{};       // and on the map that was drawn last
    bool path_only_{}, with_path_{};  // whom the own path is for; that it goes, too
    Page name_from_{};
    places::Meeting new_{};
    Spot at_{}, picked_{};  // the point a page is about; the one named on the map
    std::array<Spot, MyPlaces::capacity + others_max> spots_{};
    std::size_t spots_size_{};
    std::uint64_t look_next_{}, card_next_{};
    places::Point map_middle_{};  // streets are wanted there, too
    std::array<Known, PeoplePlaces::capacity> known_{};
    std::size_t known_size_{};
    bool here_{};
    MapPage map_{};
    ShelfPages shelf_{};
    WayPage way_{};
    TrackerPages tracker_{};
    TrackerDay day_{};
};

}  // namespace meshable::contacts
