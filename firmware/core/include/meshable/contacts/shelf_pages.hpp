#pragma once
// The pages about the maps on the card (v0.1.258): which there are, giving one
// to somebody, getting one from a device nearby or from the website, copying
// one to another card, and removing one. Since v0.1.259 also what is missing: the
// continent, and the streets around the owner, the contacts and their points,
// all of it loaded with one press. Since v0.1.260 a contact can be asked for it.
//
// What goes on is map::Mover's and map::Copy's (map/mover.hpp, map/copy.hpp)
// and does not end when these pages are left.
#include "../map/mover.hpp"
#include "../map/viewer.hpp"
#include "../ui/qr.hpp"
#include "../version.hpp"
#include "choosing.hpp"
#include "keys.hpp"
#include "look.hpp"

namespace meshable::contacts {

// How this app is called when it asks a map service: its terms want to know.
inline constexpr auto maps_agent_text = [] {
    std::array<char, 64> out{};
    std::size_t n = 0;
    for (const char* part : {"Meshable/", version_text, " (+https://meshable.org)"})
        for (; *part && n + 1 < out.size(); ++part)
            out[n++] = *part;
    return out;
}();
inline constexpr const char* maps_agent = maps_agent_text.data();

// The Wi-Fi network that leads to the website. Kept in the device, never on a
// card: a lost card must not tell how to get into somebody's network.
struct HomeWifi {
    char name[map::Net::name_max + 1]{}, key[map::Net::key_max + 1]{};
    bool set() const noexcept { return *name; }
};

// A place without streets on the card, and whose it is, as in "Streets around ...".
struct StreetWish {
    std::array<char, 30> whose{};
    places::Point at{};
};

class ShelfHost {
public:
    // People who can be told of a map.
    struct Reader {
        DeviceId id{};
        const char* name{};
        bool bluetooth{};  // paired, so a map can go that way, too
    };
    struct Invited {
        map::Invite what{};
        DeviceId who{};
        const char* name{};
    };
    // Somebody who asks for one (v0.1.260).
    struct Asking {
        map::Request what{};
        DeviceId who{};
        const char* name{};
    };
    virtual std::size_t readers() const noexcept = 0;
    virtual Reader reader(std::size_t i) const noexcept = 0;
    // Gives a map to a contact: tells them how to get it, then opens the way.
    virtual bool offer(const DeviceId& who, const map::Item& what, bool bluetooth) noexcept = 0;
    // To whoever has the key that is shown. `page`: a phone or a computer.
    virtual bool offer_openly(const map::Shelf& what, bool page) noexcept = 0;
    // Maps others offer now; how many.
    virtual std::size_t invites(Invited* out, std::size_t room) const noexcept = 0;
    virtual bool accept(const Invited& what) noexcept = 0;
    // Asks a contact for maps, with a message; and who asks us, the last one first.
    virtual bool ask(const DeviceId& who, const map::Request& what) noexcept = 0;
    virtual std::size_t askings(Asking* out, std::size_t room) const noexcept = 0;
    // Where they are, if they have told us anyway.
    virtual bool their_place(const DeviceId& who, places::Point& out) const noexcept = 0;
    virtual const HomeWifi& home() const noexcept = 0;
    virtual void keep_home(const HomeWifi& wifi) noexcept = 0;
    // The continent the owner is on, as the website calls it, or "".
    virtual const char* continent() const noexcept = 0;
    virtual bool battery_low() const noexcept = 0;

protected:
    ~ShelfHost() = default;
};

enum class ShelfPage : std::uint8_t {
    list,
    map,   // one of them: `at_`
    whom,  // give it to
    how,   // Wi-Fi or Bluetooth
    giving,
    code,      // for a phone's camera
    source,    // get one from
    missing,   // what is not there yet
    networks,  // near
    key,       // of one of them
    coming,
    copy,
    ask,    // whom to ask for a map
    theirs  // our maps, for somebody who asks: `who_`
};

class ShelfPages : private Choosing<ShelfPage> {
public:
    using Page = ShelfPage;

    void open() noexcept {
        to(Page::list);
        asked_ = of_route_ = false;
    }
    // What is missing, found out by the places' pages.
    static constexpr std::size_t wishes_max = map::StreetLoader::places_max;
    void wishes(const StreetWish* all, std::size_t n) noexcept {
        wishes_size_ = std::min(n, wishes_.size());
        std::copy_n(all, wishes_size_, wishes_.begin());
    }
    bool missing(const map::Viewer* viewer, const map::Passing* pass,
                 const ShelfHost& host) const noexcept {
        if (!viewer || !viewer->knows() || !pass || !pass->mover.has_streets()) return false;
        see(viewer, host);
        return wishes_size_ || lacks_continent(host);
    }
    void open_missing() noexcept {
        to(Page::missing);
        asked_ = false;
    }
    // Somebody gives us one, or asks us for one: the answer to their message.
    void get(const ShelfHost::Invited& what, map::Passing& pass, ShelfHost& host,
             std::uint64_t now) noexcept {
        to(Page::list);
        if (taken(pass, host, now)) return;
        if (!host.accept(what)) return say("It could not be started now. Try again.", now);
        to(Page::coming);
    }
    void give_to(const ShelfHost::Asking& who) noexcept {
        to(Page::theirs);
        wish_ = who.what;
        who_ = who.who;
        name_ = {};
        fit(name_.data(), name_.size(), "%s", who.name);
    }
    // A route from the card instead of a map (v0.1.263).
    void give_route(const map::Item& what) noexcept {
        to(Page::whom);
        at_ = what;
        for_them_ = false;
        of_route_ = true;
    }
    bool of_route() const noexcept { return of_route_; }
    // Something in here waits for its owner.
    bool waits(const ShelfHost& host) const noexcept {
        ShelfHost::Invited one[1];
        ShelfHost::Asking other[1];
        return host.invites(one, 1) || host.askings(other, 1);
    }
    bool typing() const noexcept { return page_ == Page::key; }
    Page page() const noexcept { return page_; }
    // Straight to the website's maps, from an empty map.
    void open_source() noexcept { to(Page::source); }

    void service(map::Viewer* viewer, map::Passing& pass, std::uint64_t now) noexcept {
        if (forget_note(now)) asked_ = false;
        if (viewer && viewer->maps() != map::Viewer::Maps::some && now >= look_next_) {
            viewer->look();
            look_next_ = now + 3000;
        }
        // The networks that were found, once the looking is over.
        if (page_ == Page::networks && !pass.mover.looking() && !near_size_) found(pass.mover);
    }

    // False: the pages are left.
    bool input(Key key, char c, map::Viewer* viewer, map::Passing& pass, ShelfHost& host,
               std::uint64_t now) noexcept {
        see(viewer, host);
        if (page_ == Page::key) return key_input(key, c, pass, host);
        if (page_ == Page::code) {
            if (key == Key::back)
                to(Page::giving);
            else if (key == Key::select)
                show_code(pass, !second_);
            return true;
        }
        Rows rows;
        list(rows, pass, host);
        if (move(key, rows.size())) {
            asked_ = false;
            return true;
        }
        if (key == Key::back) return back(pass);
        if (key == Key::select && !rows.empty()) choose(rows[cursor_], viewer, pass, host, now);
        return true;
    }

    void draw(ui::Page& p, const map::Viewer* viewer, const map::Passing& pass,
              const ShelfHost& host, const KeyLabels& keys) const noexcept {
        p.tone = ui::sky;
        see(viewer, host);
        if (page_ == Page::code) return draw_code(p, pass, keys);
        if (page_ == Page::key) return draw_key(p, keys);
        Rows rows;
        list(rows, pass, host);
        head(p, viewer, pass, host);
        draw_rows(p, rows, [&](bool chosen, const Row& row) noexcept {
            return draw_row(p, chosen, row, pass, host);
        });
        foot(p, viewer, pass, host);
        draw_end(p, keys);
    }

private:
    enum class Do : std::uint8_t {
        moving,  // what is going on: back to its page
        copying,
        invited,  // index
        asking,   // index
        map,      // index
        get,
        page,  // to and from a phone or a computer
        give,
        copy,
        remove,
        anyone,
        reader,   // index
        ask,      // one of them for a map
        fitting,  // one of our maps for them: index
        wifi,
        bluetooth,
        code,
        stop,
        near,
        site,
        missing,  // to that page
        load,     // all of it
        other,    // Wi-Fi than the one that is kept
        forget,
        network,  // index
        again,
        offer,     // index
        retry,     // what failed over the owner's own Wi-Fi
        password,  // of that Wi-Fi, once more
        done
    };
    using Row = Choice<Do>;
    using Rows = Choices<Do, 40>;
    static constexpr std::size_t invites_max = 3, askings_max = 3;
    using Stage = map::Mover::Stage;
    using Goal = map::Mover::Goal;
    using Step = map::Copy::Step;

    void to(Page page) noexcept {
        Choosing::to(page);
        asked_ = false;
    }
    // What the rows of a page are about, as it is at this moment.
    void see(const map::Viewer* viewer, const ShelfHost& host) const noexcept {
        known_ = viewer && viewer->knows();
        if (viewer)
            viewer->shelf(shelf_);
        else
            shelf_ = {};
        invites_size_ = host.invites(invites_.data(), invites_.size());
        askings_size_ = host.askings(askings_.data(), askings_.size());
        if (page_ == Page::theirs) sort_for_them(host);
    }
    // What they asked for first: their continent, then what shows where they are.
    void sort_for_them(const ShelfHost& host) const noexcept {
        places::Point at{};
        const bool known = host.their_place(who_, at);
        const auto* theirs = *wish_.continent.data() ? map::find(shelf_, wish_.continent) : nullptr;
        fits_ = 0;
        std::size_t n = 0;
        for (unsigned step = 0; step < 3; ++step) {
            for (std::size_t i = 0; i < shelf_.size; ++i) {
                const auto& item = shelf_.at[i];
                const auto& a = item.about;
                const bool there = known && a.most > 9 && at.lat >= a.low.lat &&
                                   at.lat <= a.high.lat && at.lon >= a.low.lon &&
                                   at.lon <= a.high.lon;
                if ((&item == theirs ? 0u : there ? 1u : 2u) == step)
                    order_[n++] = static_cast<std::uint8_t>(i);
            }
            if (step == 1) fits_ = n;
        }
    }
    bool lacks_continent(const ShelfHost& host) const noexcept {
        return *host.continent() && !map::find(shelf_, map::harmless(host.continent()));
    }
    bool back(map::Passing& pass) noexcept {
        switch (page_) {
            case Page::list:
                return false;
            case Page::map:
            case Page::source:
            case Page::missing:
            case Page::copy:
            case Page::theirs:
                to(Page::list);
                return true;
            case Page::ask:
                to(all_ ? Page::missing : Page::source);
                return true;
            case Page::whom:
                if (of_route_) return false;
                to(Page::map);
                return true;
            case Page::how:
                to(for_them_ ? Page::theirs : Page::whom);
                return true;
            case Page::networks:
                pass.mover.stop();
                to(all_ ? Page::missing : Page::source);
                return true;
            case Page::giving:
            case Page::coming:
                // Over: it is read. Going on: it goes on.
                if (!pass.mover.busy()) pass.mover.stop();
                to(Page::list);
                return true;
            case Page::code:
            case Page::key:
                break;
        }
        return true;
    }

    // ---- what can be chosen ---------------------------------------------------------
    void list(Rows& rows, const map::Passing& pass, const ShelfHost& host) const noexcept {
        const auto& m = pass.mover;
        switch (page_) {
            case Page::list:
                if (m.stage() != Stage::idle) rows.add(Do::moving);
                if (pass.copy.step() != Step::idle) rows.add(Do::copying);
                for (std::size_t i = 0; i < invites_size_; ++i)
                    rows.add(Do::invited, i);
                for (std::size_t i = 0; i < askings_size_; ++i)
                    rows.add(Do::asking, i);
                if (m.has_streets() && known_ && (wishes_size_ || lacks_continent(host)))
                    rows.add(Do::missing);
                for (std::size_t i = 0; i < shelf_.size; ++i)
                    rows.add(Do::map, i);
                rows.add(Do::get);
                rows.add(Do::page);
                break;
            case Page::map:
                rows.add(Do::give);
                rows.add(Do::copy);
                rows.add(Do::remove);
                break;
            case Page::whom:
                for (std::size_t i = 0; i < host.readers(); ++i)
                    rows.add(Do::reader, i);
                rows.add(Do::anyone);
                if (of_route_) rows.add(Do::copy);
                break;
            case Page::how:
                rows.add(Do::wifi);
                rows.add(Do::bluetooth);
                break;
            case Page::giving:
                if (m.stage() == Stage::open && !m.over_bluetooth()) rows.add(Do::code);
                rows.add(m.busy() ? Do::stop : Do::done);
                break;
            case Page::source:
                for (std::size_t i = 0; i < invites_size_; ++i)
                    rows.add(Do::invited, i);
                rows.add(Do::near);
                if (host.readers()) rows.add(Do::ask);
                rows.add(Do::site);
                if (host.home().set()) {
                    rows.add(Do::other);
                    rows.add(Do::forget);
                }
                break;
            case Page::missing:
                if (wishes_size_ || lacks_continent(host)) {
                    rows.add(Do::load);
                    if (host.readers()) rows.add(Do::ask);
                }
                rows.add(Do::near);
                if (host.home().set() && (wishes_size_ || lacks_continent(host)))
                    rows.add(Do::other);
                break;
            case Page::ask:
                for (std::size_t i = 0; i < host.readers(); ++i)
                    rows.add(Do::reader, i);
                break;
            case Page::theirs:
                for (std::size_t i = 0; i < shelf_.size; ++i)
                    rows.add(Do::fitting, i);
                break;
            case Page::networks:
                for (std::size_t i = 0; i < near_size_; ++i)
                    rows.add(Do::network, i);
                if (!m.looking()) rows.add(Do::again);
                break;
            case Page::coming:
                if (m.stage() == Stage::choosing)
                    for (std::size_t i = 0; i < m.offers_size(); ++i)
                        rows.add(Do::offer, i);
                if (m.stage() == Stage::failed && over_home(m) && host.home().set()) {
                    if (m.why() == map::Mover::Why::key) rows.add(Do::password);
                    rows.add(Do::retry);
                }
                rows.add(m.busy() ? Do::stop : Do::done);
                break;
            case Page::copy:
                rows.add(pass.copy.step() == Step::done || pass.copy.step() == Step::failed
                             ? Do::done
                             : Do::stop);
                break;
            case Page::code:
            case Page::key:
                break;
        }
    }
    // Over the owner's own Wi-Fi, not from a device nearby.
    static bool over_home(const map::Mover& m) noexcept {
        return m.goal() == Goal::site || m.goal() == Goal::missing;
    }
    // Something else is going on already, or the battery is too low.
    bool taken(const map::Passing& pass, const ShelfHost& host, std::uint64_t now) noexcept {
        const char* why = pass.mover.busy() || pass.copy.step() != Step::idle
                              ? "One thing after the other. Stop what is going on first."
                          : host.battery_low() ? "The battery is too low for this. Charge it first."
                                               : nullptr;
        if (why) say(why, now);
        return why != nullptr;
    }
    void choose(const Row& row, map::Viewer* viewer, map::Passing& pass, ShelfHost& host,
                std::uint64_t now) noexcept {
        auto& m = pass.mover;
        switch (row.what) {
            case Do::moving:
                return to(m.goal() == Goal::give || m.goal() == Goal::give_page ? Page::giving
                                                                                : Page::coming);
            case Do::copying:
                return to(Page::copy);
            case Do::invited:
                if (taken(pass, host, now)) return;
                if (!host.accept(invites_[row.index]))
                    return say("It could not be started now. Try again.", now);
                return to(Page::coming);
            case Do::asking:
                return give_to(askings_[row.index]);
            case Do::ask:
                all_ = page_ == Page::missing;
                return to(Page::ask);
            case Do::fitting:
                at_ = shelf_.at[order_[row.index]];
                for_them_ = true;
                for (std::size_t i = 0; i < host.readers(); ++i)
                    if (const auto r = host.reader(i); r.id == who_ && r.bluetooth && m.has_wifi())
                        return to(Page::how);
                return give(!m.has_wifi(), pass, host, now);
            case Do::map:
                at_ = shelf_.at[row.index];
                return to(Page::map);
            case Do::get:
                return to(Page::source);
            case Do::page:
                if (taken(pass, host, now)) return;
                if (!host.offer_openly(shelf_, true)) return say(no_wifi, now);
                return to(Page::giving);
            case Do::give:
                return to(Page::whom);
            case Do::copy:
                if (taken(pass, host, now)) return;
                pass.copy.begin(at_);
                return to(Page::copy);
            case Do::remove:
                if (!asked_) {
                    say("It is gone for good then. Once more to remove it.", now);
                    asked_ = true;
                    return;
                }
                if (viewer) viewer->remove(at_.path);
                to(Page::list);
                return say("Removed.", now);
            case Do::anyone: {
                if (taken(pass, host, now)) return;
                shelf_.at[0] = at_;  // it is read again before the next use
                shelf_.size = 1;
                if (!host.offer_openly(shelf_, false)) return say(no_wifi, now);
                who_ = {};
                return to(Page::giving);
            }
            case Do::reader: {
                const auto r = host.reader(row.index);
                who_ = r.id;
                name_ = {};
                fit(name_.data(), name_.size(), "%s", r.name);
                if (page_ == Page::ask) return ask(host, now);
                for_them_ = false;
                if (r.bluetooth && m.has_wifi()) return to(Page::how);
                return give(!m.has_wifi(), pass, host, now);
            }
            case Do::wifi:
            case Do::bluetooth:
                return give(row.what == Do::bluetooth, pass, host, now);
            case Do::code:
                return show_code(pass, false);
            case Do::stop:
                if (page_ == Page::copy)
                    pass.copy.stop();
                else
                    m.stop();
                return to(Page::list);
            case Do::done:
                if (page_ == Page::copy)
                    pass.copy.stop();
                else
                    m.stop();
                return to(Page::list);
            case Do::missing:
                return to(Page::missing);
            case Do::near:
            case Do::other:
            case Do::site:
            case Do::load:
                if (taken(pass, host, now)) return;
                if (!m.has_wifi()) return say(no_wifi, now);
                site_ = row.what != Do::near;
                all_ = page_ == Page::missing;
                if ((row.what == Do::site || row.what == Do::load) && host.home().set())
                    return from_site(host.home(), pass, host);
                near_size_ = 0;
                m.look();
                return to(Page::networks);
            case Do::forget:
                host.keep_home({});
                to(Page::source);
                return say("Forgotten.", now);
            case Do::again:
                near_size_ = 0;
                return m.look();
            case Do::network: {
                const auto& net = near_[row.index];
                net_ = {};
                fit(net_.name, sizeof net_.name, "%s", net.name.data());
                if (net.locked) return to(Page::key);
                return join(pass, host);
            }
            case Do::offer:
                m.choose(row.index);
                return to(Page::coming);
            case Do::retry:
                if (taken(pass, host, now)) return;
                all_ = m.goal() == Goal::missing;
                return from_site(host.home(), pass, host);
            case Do::password:
                site_ = true;
                all_ = m.goal() == Goal::missing;
                net_ = {};
                fit(net_.name, sizeof net_.name, "%s", host.home().name);
                return to(Page::key);
        }
    }
    void ask(ShelfHost& host, std::uint64_t now) noexcept {
        map::Request r{};
        if (lacks_continent(host)) r.continent = map::harmless(host.continent());
        r.streets = wishes_size_ != 0;
        if (!host.ask(who_, r)) return say(not_told, now);
        to(Page::list);
        say("They are asked. When they give you a map, you find it here and in your chat.", now);
    }
    static constexpr const char* not_told = "They cannot be told now. Turn LoRa or Bluetooth on.";
    void give(bool bluetooth, map::Passing& pass, ShelfHost& host, std::uint64_t now) noexcept {
        if (taken(pass, host, now)) return;
        if (!host.offer(who_, at_, bluetooth))
            return say(
                "They cannot be told now. Turn LoRa or Bluetooth on, or give it to anyone "
                "nearby.",
                now);
        to(Page::giving);
    }
    void join(map::Passing& pass, ShelfHost& host) noexcept {
        if (site_) {
            host.keep_home(net_);
            return from_site(net_, pass, host);
        }
        pass.mover.get(net_.name, net_.key, false, nullptr);
        to(Page::coming);
    }
    // The owner's own continent comes by itself unless it is on the card.
    void from_site(const HomeWifi& wifi, map::Passing& pass, const ShelfHost& host) noexcept {
        const auto own = map::harmless(host.continent());
        const bool wanted = lacks_continent(host);
        if (all_) {
            std::array<places::Point, wishes_max> at{};
            for (std::size_t i = 0; i < wishes_size_; ++i)
                at[i] = wishes_[i].at;
            pass.mover.get_missing(wifi.name, wifi.key, wanted ? &own : nullptr, at.data(),
                                   wishes_size_, called);
        } else {
            pass.mover.get(wifi.name, wifi.key, true, wanted ? &own : nullptr);
        }
        to(Page::coming);
    }

    // ---- the key of a network --------------------------------------------------------
    bool key_input(Key key, char c, map::Passing& pass, ShelfHost& host) noexcept {
        const auto n = std::strlen(net_.key);
        if (key == Key::back) {
            to(near_size_ ? Page::networks : all_ ? Page::missing : Page::source);
        } else if (key == Key::erase) {
            if (n) net_.key[n - 1] = 0;
        } else if (key == Key::character) {
            if (c >= ' ' && c < 127 && n + 1 < sizeof net_.key) net_.key[n] = c;
        } else if (key == Key::select && n >= map::Net::key_min) {
            join(pass, host);
        }
        return true;
    }
    // For the map service, which wants to know who asks.
    static constexpr const char* called = maps_agent;
    void draw_key(ui::Page& p, const KeyLabels& keys) const noexcept {
        char text[80];
        title(p, ui::ic::key, net_.name);
        p.add(Role::text, site_ ? "Its password:" : "The key the other device shows:");
        p.gap();
        const auto n = std::strlen(net_.key);
        fit(text, sizeof text, "  %s_", net_.key + (n > 34 ? n - 34 : 0));
        p.anchor = p.add(Role::focus, text);
        p.gap();
        if (n < map::Net::key_min)
            ui::addf(p, Role::muted, "At least 8 signs, %u so far", static_cast<unsigned>(n));
        else if (site_)
            ui::para(p, Role::muted, "It is kept in this device, never on the card.", 38);
        fit(text, sizeof text, "%s: join  %s: back", keys.send, keys.back);
        hint(p, text);
    }

    // ---- for a phone's camera ---------------------------------------------------------
    static constexpr const char* address = "http://192.168.4.1";
    void show_code(const map::Passing& pass, bool second) noexcept {
        char text[map::Net::name_max + map::Net::key_max + 24];
        if (second)
            fit(text, sizeof text, "%s", address);
        else
            fit(text, sizeof text, "WIFI:T:WPA;S:%s;P:%s;;", pass.mover.network(),
                pass.mover.key());
        second_ = second;
        code_ok_ = ui::qr::encode(text, code_);
        page_ = Page::code;
    }
    void draw_code(ui::Page& p, const map::Passing& pass, const KeyLabels& keys) const noexcept {
        char text[64];
        const bool gone = pass.mover.stage() != Stage::open;
        if (gone)
            fit(text, sizeof text, "It has ended   %s: back", keys.back);
        else
            fit(text, sizeof text, second_ ? "2: open the page   %s: back" : "1: join   %s: next",
                second_ ? keys.back : keys.select);
        title(p, ui::ic::link, text);
        if (code_ok_ && !gone) p.code = &code_;
        p.add(Role::text, second_ ? address : pass.mover.network());
    }

    // ---- drawing --------------------------------------------------------------------
    static constexpr const char* on_computer =
        "Quicker: put the card into a computer and open meshable.org/maps";
    static constexpr const char* no_wifi = "Wi-Fi is not there on this device.";
    // Why it did not work. "web": it was over the owner's own Wi-Fi, so no other
    // device is out of reach.
    static const char* why_words(map::Mover::Why why, bool web) noexcept {
        using W = map::Mover::Why;
        switch (why) {
            case W::memory:
                return "There is not enough memory now. Restart the device and try again.";
            case W::not_there:
                return web ? "Your Wi-Fi was not found. Go closer to its router."
                           : "The network was not found. Bring the devices close together.";
            case W::key:
                return web ? "The password was not accepted." : "The key was not accepted.";
            case W::address:
                return web ? "Joined, but your router gave no address. Try again, or restart the "
                             "router."
                           : "Joined, but the other device does not talk to this one. Try again.";
            case W::weak:
                return web ? "The signal of your Wi-Fi is too weak here. Go closer to the router "
                             "and try again."
                           : "The signal is too weak. Bring the devices close together.";
            case W::lost:
                return "The connection was lost.";
            case W::refused:
                return web ? "The service did not give it. Try again later."
                           : "The other device did not give it.";
            case W::nothing:
                return "There is nothing to get.";
            case W::room:
                return "The card has no room for it.";
            case W::card:
                return "The card could not be written.";
            case W::no_card:
                return "The SD card is out.";
            case W::unsuited:
                return "It is nothing this device can show.";
            case W::nobody:
                return "Nobody came, so it was switched off.";
            case W::none:
                break;
        }
        return "It did not work.";
    }
    static const char* why_words(map::Trouble t) noexcept {
        using T = map::Trouble;
        switch (t) {
            case T::no_card:
                return "A card was taken out too early.";
            case T::no_room:
                return "The other card has no room for it.";
            case T::no_memory:
                return "There is not enough memory now. Restart the device and try again.";
            case T::there_already:
                return "The other card has one of this name already.";
            case T::unsuited:
                return "It did not arrive whole. Try again.";
            default:
                return "A card could not be read or written.";
        }
    }
    static unsigned percent(std::uint32_t at, std::uint32_t of) noexcept {
        return of ? static_cast<unsigned>(std::uint64_t{at} * 100 / of) : 0;
    }
    // How far it is: a coloured stripe, and dots for the rest.
    static void bar(ui::Page& p, std::uint32_t at, std::uint32_t of) noexcept {
        constexpr unsigned wide = 36;
        const auto full = percent(at, of) * wide / 100;
        char text[wide + 3];
        unsigned n = 0;
        if (full) text[n++] = ui::mk::avatar(ui::sky);
        for (unsigned i = 0; i < full; ++i)
            text[n++] = ' ';
        if (full) text[n++] = ui::mk::end;
        for (unsigned i = full; i < wide; ++i)
            text[n++] = '.';
        text[n] = 0;
        p.add(Role::muted, text);
    }
    static void minutes(char* out, std::size_t size, std::uint64_t seconds) noexcept {
        if (seconds < 90)
            fit(out, size, "%u s", static_cast<unsigned>(seconds < 1 ? 1 : seconds));
        else
            fit(out, size, "%u min", static_cast<unsigned>((seconds + 30) / 60));
    }
    void progress(ui::Page& p, const map::Mover& m) const noexcept {
        const auto& r = m.report();
        char at[16], of[16], left[16];
        bar(p, r.at, r.of);
        map::size_words(r.at, at, sizeof at);
        map::size_words(r.of, of, sizeof of);
        if (m.speed() && m.busy()) {
            minutes(left, sizeof left, (r.of - r.at) / m.speed());
            ui::addf(p, Role::text, "%s of %s, %s more", at, of, left);
        } else {
            ui::addf(p, Role::text, "%s of %s", at, of);
        }
    }
    void head(ui::Page& p, const map::Viewer* viewer, const map::Passing& pass,
              const ShelfHost& host) const noexcept {
        char text[64], size[16];
        const auto& m = pass.mover;
        using Maps = map::Viewer::Maps;
        const auto maps = viewer ? viewer->maps() : Maps::no_card;
        switch (page_) {
            case Page::list:
                title(p, ui::ic::map, "Maps");
                if (maps == Maps::no_card)
                    ui::para(p, Role::warn, "Maps need an SD card. None is in.", 38);
                else if (maps == Maps::looking)
                    p.add(Role::muted, "Looking at the card...");
                break;
            case Page::map:
                title(p, ui::ic::map, map::title_of(at_).data());
                map::size_words(at_.bytes, size, sizeof size);
                ui::addf(p, Role::text, "%s, zoom steps %u to %u", size,
                         static_cast<unsigned>(at_.about.least),
                         static_cast<unsigned>(at_.about.most));
                p.gap();
                break;
            case Page::whom:
                title(p, ui::ic::send, of_route_ ? "Give the route to" : "Give the map to");
                break;
            case Page::how:
                fit(text, sizeof text, "To %s", name_.data());
                title(p, ui::ic::send, text);
                break;
            case Page::giving:
                draw_giving(p, m);
                break;
            case Page::source:
                title(p, ui::ic::map, "Get a map from");
                break;
            case Page::missing:
                title(p, ui::ic::map, "Missing maps");
                break;
            case Page::ask:
                title(p, ui::ic::send, "Ask for a map");
                break;
            case Page::theirs:
                fit(text, sizeof text, "A map for %s", name_.data());
                title(p, ui::ic::send, text);
                if (!wish_.any())
                    ui::addf(p, Role::text, "Missing there: %s%s%s", wish_.continent.data(),
                             *wish_.continent.data() && wish_.streets ? ", " : "",
                             wish_.streets ? "streets" : "");
                if (!shelf_.size)
                    p.add(Role::text, known_ ? "There is no map on your card." : "Looking...");
                break;
            case Page::networks:
                title(p, ui::ic::globe, site_ ? "Your Wi-Fi" : "The other device");
                if (m.looking())
                    p.add(Role::muted, "Looking for networks...");
                else if (!near_size_)
                    p.add(Role::text, site_ ? "No network was found." : "No device was found.");
                break;
            case Page::coming:
                draw_coming(p, m, host);
                break;
            case Page::copy:
                draw_copy(p, pass.copy);
                break;
            case Page::code:
            case Page::key:
                break;
        }
    }
    void draw_giving(ui::Page& p, const map::Mover& m) const noexcept {
        const auto& r = m.report();
        const bool page = m.goal() == Goal::give_page, direct = m.over_bluetooth();
        title(p, ui::ic::send,
              page                           ? "Phone or computer"
              : map::is_route(shown_name(m)) ? "Giving a route"
                                             : "Giving a map");
        switch (m.stage()) {
            case Stage::waiting:
                ui::addf(p, Role::text, "Telling %s...", *name_.data() ? name_.data() : "them");
                break;
            case Stage::starting:
                p.add(Role::text, "Switching Wi-Fi on...");
                break;
            case Stage::open:
                if (!direct) {
                    ui::addf(p, Role::strong, "Wi-Fi  %s", m.network());
                    ui::addf(p, Role::strong, "Key    %s", m.key());
                }
                if (r.phase == map::Share::Phase::going) {
                    ui::addf(p, Role::text, "%s", r.name.data());
                    progress(p, m);
                } else if (r.given || r.came) {
                    if (r.given)
                        ui::addf(p, Role::text,
                                 r.given == 1 ? "%c Given once" : "%c Given %u times",
                                 ui::ic::check, r.given);
                    if (r.came) ui::addf(p, Role::text, "%c %u came in", ui::ic::check, r.came);
                } else if (page) {
                    ui::addf(p, Role::text, "Join it, then open %s", address);
                } else {
                    p.add(Role::muted, m.guests() ? "They are here..." : "Waiting for them...");
                }
                break;
            case Stage::done:
                ui::addf(p, Role::strong, "%c Done", ui::ic::check);
                break;
            case Stage::failed:
                ui::para(p, Role::warn, why_words(m.why(), false), 38);
                break;
            default:
                break;
        }
        p.gap();
    }
    // What is given, if it is one thing.
    static const char* shown_name(const map::Mover& m) noexcept {
        return m.giving().size == 1 ? m.giving().at[0].path : "";
    }
    void draw_coming(ui::Page& p, const map::Mover& m, const ShelfHost& host) const noexcept {
        const auto& r = m.report();
        title(p, ui::ic::map, map::is_route(m.want().data()) ? "Getting a route" : "Getting a map");
        switch (m.stage()) {
            case Stage::waiting:
            case Stage::joining:
                if (m.over_bluetooth())
                    p.add(Role::text, "Connecting over Bluetooth...");
                else
                    ui::addf(p, Role::text, "Joining %s...", m.network());
                if (m.rejoins()) ui::addf(p, Role::muted, "Try %u", m.rejoins() + 1);
                break;
            case Stage::pausing:
                if (m.before() == Stage::getting) {
                    p.add(Role::strong, m.taken().name.data());
                    progress(p, m);
                } else if (m.before() == Stage::streets) {
                    draw_streets(p, m);
                }
                ui::para(p, Role::warn, why_words(m.why(), true), 38);
                ui::addf(p, Role::text, "It goes on by itself in %u s.", m.soon() ? m.soon() : 1);
                break;
            case Stage::asking:
                p.add(Role::text, "Asking what there is...");
                break;
            case Stage::choosing:
                p.add(Role::text, m.goal() == Goal::site ? "The big picture of" : "Which one?");
                break;
            case Stage::getting:
                p.add(Role::strong, m.taken().name.data());
                progress(p, m);
                break;
            case Stage::streets:
                draw_streets(p, m);
                break;
            case Stage::done:
                if (m.goal() == Goal::missing) {
                    came_words(p, m);
                    break;
                }
                ui::addf(p, Role::strong, "%c %s", ui::ic::check, r.name.data());
                p.add(Role::text, "It is on the card.");
                break;
            case Stage::failed:
                if (m.goal() == Goal::missing) came_words(p, m);
                ui::para(p, Role::warn, why_words(m.why(), over_home(m)), 38);
                if (over_home(m) && m.why() == map::Mover::Why::lost)
                    ui::para(p, Role::text, "What came is kept. Try again goes on from there.", 38);
                // For whoever helps: 403 is a refusal, 503 a service that is busy.
                if (over_home(m) && (m.why() == map::Mover::Why::refused || m.answered() >= 400))
                    ui::addf(p, Role::muted, "Its last answer: %u", m.answered());
                break;
            default:
                p.add(Role::text, "It has ended.");
                break;
        }
        (void)host;
        p.gap();
    }
    void draw_streets(ui::Page& p, const map::Mover& m) const noexcept {
        const auto& s = m.streets();
        char size[16], left[16];
        p.add(Role::strong, "Streets");
        bar(p, s.at, s.of);
        map::size_words(s.bytes, size, sizeof size);
        if (m.speed() && s.at > 9) {
            minutes(left, sizeof left, std::uint64_t{s.bytes} / s.at * (s.of - s.at) / m.speed());
            ui::addf(p, Role::text, "%u of %u pieces, %s more", s.at, s.of, left);
        } else {
            ui::addf(p, Role::text, "%u of %u pieces, %s", s.at, s.of, size);
        }
        if (s.maps) ui::addf(p, Role::text, "%c %s", ui::ic::check, s.name.data());
    }
    // What is on the card now, of all that was missing.
    void came_words(ui::Page& p, const map::Mover& m) const noexcept {
        const auto& s = m.streets();
        if (m.continent_came())
            ui::addf(p, Role::strong, "%c %s", ui::ic::check, m.taken().name.data());
        if (s.maps > 1)
            ui::addf(p, Role::strong, "%c %s and %u more", ui::ic::check, s.name.data(),
                     s.maps - 1);
        else if (s.maps)
            ui::addf(p, Role::strong, "%c %s", ui::ic::check, s.name.data());
        if (m.stage() != Stage::done) return;
        p.add(Role::text,
              s.maps + m.continent_came() > 1 ? "They are on the card." : "It is on the card.");
        // The free map service gives so much for one press of a key, and no more.
        if (s.more)
            ui::para(p, Role::text, "That was as much as comes at once. Load again for the rest.",
                     38);
    }
    void draw_copy(ui::Page& p, const map::Copy& c) const noexcept {
        const auto name = map::title_of(c.what());
        title(p, ui::ic::map, "Copy to another card");
        p.add(Role::strong, name.data());
        if (c.wrong_card()) p.add(Role::warn, "That is a third card. Take it out.");
        switch (c.step()) {
            case Step::reading:
                p.add(Role::text, "Reading it. Leave the card in.");
                break;
            case Step::to_other:
                p.add(Role::text, "1. Take this card out.");
                p.add(Role::text, "2. Put the other card in.");
                break;
            case Step::writing:
                p.add(Role::text, "Writing it. Leave the card in.");
                break;
            case Step::to_own:
                ui::addf(
                    p, Role::text, "%s",
                    c.all_written() ? "It is on the other card." : "The first part is written.");
                p.add(Role::text, "Put your own card back in.");
                break;
            case Step::done:
                ui::addf(p, Role::text, "%c It is on the other card.", ui::ic::check);
                break;
            case Step::failed:
                ui::para(p, Role::warn, why_words(c.trouble()), 38);
                if (c.guests()) p.add(Role::text, "Put your own card back in.");
                break;
            case Step::idle:
                p.add(Role::text, "It has ended.");
                break;
        }
        if (c.what().bytes && c.step() != Step::idle) bar(p, c.written(), c.what().bytes);
        const auto left = c.rounds_left();
        if (left > 1 && c.step() != Step::failed)
            ui::addf(p, Role::muted, "A large one: the cards change %u times.", left);
        p.gap();
    }
    // What it may take, from what these ways carry at best on this device.
    static void about(char* out, std::size_t size, std::uint32_t bytes, bool bluetooth) noexcept {
        char t[16];
        minutes(t, sizeof t, 5 + bytes / (bluetooth ? 40000u : 400000u));
        fit(out, size, "about %s", t);
    }
    std::size_t draw_row(ui::Page& p, bool focus, const Row& r, const map::Passing& pass,
                         const ShelfHost& host) const noexcept {
        char text[56], right[24];
        const auto& m = pass.mover;
        switch (r.what) {
            case Do::moving: {
                const bool giving = m.goal() == Goal::give || m.goal() == Goal::give_page;
                const auto& now = m.report();
                if (now.phase == map::Share::Phase::going && m.busy())
                    fit(right, sizeof right, "%u%%", percent(now.at, now.of));
                else
                    fit(right, sizeof right, "%s",
                        m.stage() == Stage::done     ? "done"
                        : m.stage() == Stage::failed ? "stopped"
                                                     : "");
                return menu(p, focus, ui::amber, ui::ic::clock, giving ? "Giving" : "Getting",
                            right);
            }
            case Do::copying:
                return menu(p, focus, ui::amber, ui::ic::clock, "Copying to another card");
            case Do::invited: {
                const auto& i = invites_[r.index];
                fit(text, sizeof text, "Get %.22s", i.what.name.data());
                fit(right, sizeof right, "from %.8s", i.name);
                return menu(p, focus, ui::amber, ui::ic::map, text, right);
            }
            case Do::asking:
                fit(text, sizeof text, "%.20s asks for a map", askings_[r.index].name);
                return menu(p, focus, ui::amber, ui::ic::people, text);
            case Do::ask:
                return menu(p, focus, ui::amber, ui::ic::send, "Ask a contact");
            case Do::fitting:
            case Do::map: {
                const bool fitting = r.what == Do::fitting;
                const auto& item = shelf_.at[fitting ? order_[r.index] : r.index];
                map::size_words(item.bytes, right, sizeof right);
                fit(text, sizeof text, "%.24s", map::title_of(item).data());
                return menu(p, focus, fitting && r.index < fits_ ? ui::amber : ui::sky, ui::ic::map,
                            text, right);
            }
            case Do::get:
                return menu(p, focus, ui::mint, ui::ic::plus, "Get a map");
            case Do::page:
                return menu(p, focus, ui::violet, ui::ic::link, "Phone or computer");
            case Do::give:
                return menu(p, focus, ui::amber, ui::ic::send, "Give it to someone");
            case Do::copy:
                return menu(p, focus, ui::sky, ui::ic::note, "Copy to another card");
            case Do::remove:
                return menu(p, focus, ui::coral, ui::ic::cross, "Remove it");
            case Do::anyone:
                return menu(p, focus, ui::violet, ui::ic::globe, "Anyone nearby");
            case Do::reader: {
                const auto who = host.reader(r.index);
                char face[8], left[ui::line_bytes + 1];
                avatar(face, sizeof face, who.name);
                fit(left, sizeof left, "%s %s", face, who.name);
                return row(p, focus, left, "");
            }
            case Do::wifi:
            case Do::bluetooth: {
                const bool b = r.what == Do::bluetooth;
                about(right, sizeof right, at_.bytes, b);
                return menu(p, focus, b ? ui::sky : ui::mint, b ? ui::ic::bt : ui::ic::globe,
                            b ? "Bluetooth" : "Wi-Fi", right);
            }
            case Do::code:
                return menu(p, focus, ui::violet, ui::ic::link, "Show it as a code");
            case Do::stop:
                return menu(p, focus, ui::coral, ui::ic::cross, "Stop");
            case Do::done:
                return menu(p, focus, ui::mint, ui::ic::check, "Done");
            case Do::near:
                return menu(p, focus, ui::mint, ui::ic::people,
                            page_ == Page::missing ? "From a device nearby" : "A device nearby");
            case Do::missing:
                fit(right, sizeof right, "%u",
                    static_cast<unsigned>(wishes_size_ + (lacks_continent(host) ? 1 : 0)));
                return menu(p, focus, ui::amber, ui::ic::plus, "Missing maps", right);
            case Do::load:
                if (host.home().set()) fit(right, sizeof right, "%.12s", host.home().name);
                return menu(p, focus, ui::amber, ui::ic::plus, "Load them now",
                            host.home().set() ? right : nullptr);
            case Do::site:
                if (host.home().set()) fit(right, sizeof right, "%.12s", host.home().name);
                return menu(p, focus, ui::sky, ui::ic::globe, "meshable.org",
                            host.home().set() ? right : nullptr);
            case Do::other:
                return menu(
                    p, focus, ui::violet, ui::ic::globe,
                    page_ == Page::missing ? "Over other Wi-Fi" : "meshable.org over other Wi-Fi");
            case Do::forget:
                fit(text, sizeof text, "Forget the Wi-Fi %.16s", host.home().name);
                return menu(p, focus, ui::coral, ui::ic::cross, text);
            case Do::network: {
                const auto& net = near_[r.index];
                fit(right, sizeof right, "%s",
                    net.strength > -60   ? "strong"
                    : net.strength > -75 ? "fair"
                                         : "weak");
                fit(text, sizeof text, "%.26s", net.name.data());
                return menu(p, focus, ui::mint, net.locked ? ui::ic::lock : ui::ic::globe, text,
                            right);
            }
            case Do::again:
                return menu(p, focus, ui::sky, ui::ic::ring, "Look again");
            case Do::offer: {
                const auto& o = m.offer(r.index);
                map::size_words(o.bytes, right, sizeof right);
                fit(text, sizeof text, "%.24s", o.name.data());
                const bool have = map::find(shelf_, o.name) != nullptr;
                return menu(p, focus, ui::sky, have ? ui::ic::check : ui::ic::map, text, right);
            }
            case Do::retry:
                return menu(p, focus, ui::amber, ui::ic::ring, "Try again");
            case Do::password:
                return menu(p, focus, ui::sky, ui::ic::key, "Type the password again");
        }
        return ui::Page::none;
    }
    void foot(ui::Page& p, const map::Viewer* viewer, const map::Passing& pass,
              const ShelfHost& host) const noexcept {
        const auto& m = pass.mover;
        p.gap();
        switch (page_) {
            case Page::list:
                if (viewer && viewer->maps() == map::Viewer::Maps::none)
                    ui::para(p, Role::muted,
                             "There is no map on the card yet. Another device can give you one, or "
                             "meshable.org.",
                             38);
                break;
            case Page::whom:
                if (of_route_)
                    ui::para(p, Role::muted,
                             "They get all of it, also the part near your home, with the times.",
                             38);
                else if (host.readers())
                    ui::para(p, Role::muted,
                             "A contact's device gets the key with a message. Anyone else types it "
                             "in.",
                             38);
                break;
            case Page::giving:
                if (m.busy() && !m.over_bluetooth())
                    ui::para(p, Role::muted,
                             "Nothing else on the card is given. Bluetooth is off "
                             "meanwhile, and Wi-Fi goes off by itself.",
                             38);
                break;
            case Page::source:
                ui::para(p, Role::muted,
                         "A device nearby is quicker and needs no internet: there, choose the map "
                         "and \"Give it to someone\".",
                         38);
                break;
            case Page::missing:
                draw_missing(p, host);
                break;
            case Page::ask:
                ui::para(p, Role::muted,
                         "They get a message that says what you are missing, not where you are. "
                         "Then stay near them: a map comes over Wi-Fi or Bluetooth.",
                         38);
                break;
            case Page::networks:
                if (!m.looking() && !near_size_ && !site_)
                    ui::para(p, Role::muted,
                             "On the other device, choose a map, \"Give it to someone\" and "
                             "\"Anyone nearby\".",
                             38);
                break;
            case Page::coming:
                if (m.stage() == Stage::choosing && m.goal() == Goal::site)
                    ui::para(p, Role::muted,
                             "Countries, towns, rivers and main roads. Made with Natural Earth.",
                             38);
                else if (m.stage() == Stage::getting || m.stage() == Stage::streets)
                    ui::para(p, Role::muted,
                             m.faint()
                                 ? "Your Wi-Fi is weak here: closer to the router is quicker. "
                                   "You can leave this page; it goes on."
                                 : "You can leave this page; it goes on.",
                             38);
                else if (m.stage() == Stage::failed && over_home(m))
                    ui::para(p, Role::muted, on_computer, 38);
                break;
            default:
                break;
        }
    }

    void draw_missing(ui::Page& p, const ShelfHost& host) const noexcept {
        const bool continent = lacks_continent(host);
        if (!continent && !wishes_size_) {
            p.add(Role::text, "Nothing is missing.");
            return;
        }
        if (continent) ui::addf(p, Role::text, "%c %s", ui::ic::map, host.continent());
        for (std::size_t i = 0; i < wishes_size_; ++i)
            ui::addf(p, Role::text, "%c Streets around %s", ui::ic::pin, wishes_[i].whose.data());
        p.gap();
        ui::para(p, Role::text, on_computer, 38);
        ui::para(p, Role::muted,
                 wishes_size_ ? "About 12 miles or 20 km around each place, over your Wi-Fi. "
                                "OpenFreeMap, which gives the streets, sees which areas you ask "
                                "for."
                              : "The big picture, over your Wi-Fi.",
                 38);
    }
    void found(const map::Mover& m) noexcept {
        std::array<map::Net::Found, map::Net::found_max> all{};
        const auto n = m.networks(all.data(), all.size());
        near_size_ = 0;
        const auto own = std::strlen(map::Mover::own_name);
        for (std::size_t i = 0; i < n; ++i) {
            const bool device = std::strncmp(all[i].name.data(), map::Mover::own_name, own) == 0;
            if (device != site_) near_[near_size_++] = all[i];
        }
    }

    std::uint64_t look_next_{};
    bool asked_{};
    map::Item at_{};
    DeviceId who_{};
    std::array<char, name_max + 1> name_{};
    bool site_{}, all_{};
    std::array<StreetWish, wishes_max> wishes_{};
    std::size_t wishes_size_{};
    HomeWifi net_{};
    std::array<map::Net::Found, map::Net::found_max> near_{};
    std::size_t near_size_{};
    ui::qr::Code code_{};
    bool second_{}, code_ok_{};
    mutable map::Shelf shelf_{};
    mutable bool known_{};  // what is on the card
    mutable std::array<ShelfHost::Invited, invites_max> invites_{};
    mutable std::size_t invites_size_{};
    // Asking for maps, and being asked (v0.1.260).
    mutable std::array<ShelfHost::Asking, askings_max> askings_{};
    mutable std::size_t askings_size_{}, fits_{};
    mutable std::array<std::uint8_t, map::Shelf::capacity> order_{};  // our maps, for them
    map::Request wish_{};
    bool for_them_{}, of_route_{};
};

}  // namespace meshable::contacts
