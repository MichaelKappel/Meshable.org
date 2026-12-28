#pragma once
// The pages about the maps on the card (v0.1.258): which there are, giving one
// to somebody, getting one from a device nearby or from the website, copying
// one to another card, and removing one.
//
// What goes on is map::Mover's and map::Copy's (map/mover.hpp, map/copy.hpp)
// and does not end when these pages are left.
#include "../map/mover.hpp"
#include "../map/viewer.hpp"
#include "../ui/qr.hpp"
#include "keys.hpp"
#include "look.hpp"

namespace meshable::contacts {

// The Wi-Fi network that leads to the website. Kept in the device, never on a
// card: a lost card must not tell how to get into somebody's network.
struct HomeWifi {
    char name[map::Net::name_max + 1]{}, key[map::Net::key_max + 1]{};
    bool set() const noexcept { return *name; }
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
    virtual std::size_t readers() const noexcept = 0;
    virtual Reader reader(std::size_t i) const noexcept = 0;
    // Gives a map to a contact: tells them how to get it, then opens the way.
    virtual bool offer(const DeviceId& who, const map::Item& what, bool bluetooth) noexcept = 0;
    // To whoever has the key that is shown. `page`: a phone or a computer.
    virtual bool offer_openly(const map::Shelf& what, bool page) noexcept = 0;
    // Maps others offer now; how many.
    virtual std::size_t invites(Invited* out, std::size_t room) const noexcept = 0;
    virtual bool accept(const Invited& what) noexcept = 0;
    virtual const HomeWifi& home() const noexcept = 0;
    virtual void keep_home(const HomeWifi& wifi) noexcept = 0;
    // The continent the owner is on, as the website calls it, or "".
    virtual const char* continent() const noexcept = 0;
    virtual bool battery_low() const noexcept = 0;

protected:
    ~ShelfHost() = default;
};

class ShelfPages : private AppLook {
public:
    enum class Page : std::uint8_t {
        list,
        map,   // one of them: `at_`
        whom,  // give it to
        how,   // Wi-Fi or Bluetooth
        giving,
        code,      // for a phone's camera
        source,    // get one from
        networks,  // near
        key,       // of one of them
        coming,
        copy
    };

    void open() noexcept {
        to(Page::list);
        asked_ = false;
    }
    bool typing() const noexcept { return page_ == Page::key; }
    Page page() const noexcept { return page_; }
    // Straight to the website's maps, from an empty map.
    void open_source() noexcept { to(Page::source); }

    void service(map::Viewer* viewer, map::Passing& pass, std::uint64_t now) noexcept {
        if (note_ && now >= note_until_) {
            note_ = nullptr;
            asked_ = false;
        }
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
        const auto n = list(rows, pass, host);
        if (cursor_ >= n) cursor_ = n ? n - 1 : 0;
        if (key == Key::up || key == Key::down) {
            if (key == Key::down ? cursor_ + 1 < n : cursor_ > 0)
                cursor_ += key == Key::down ? 1 : static_cast<std::size_t>(-1);
            asked_ = false;
            return true;
        }
        if (key == Key::back) return back(pass);
        if (key == Key::select && n) choose(rows[cursor_], viewer, pass, host, now);
        return true;
    }

    void draw(ui::Page& p, const map::Viewer* viewer, const map::Passing& pass,
              const ShelfHost& host, const KeyLabels& keys) const noexcept {
        p.tone = ui::sky;
        see(viewer, host);
        char text[64];
        if (page_ == Page::code) return draw_code(p, pass, keys);
        if (page_ == Page::key) return draw_key(p, keys);
        Rows rows;
        const auto n = list(rows, pass, host);
        const auto cursor = cursor_ < n ? cursor_ : n ? n - 1 : 0;
        head(p, viewer, pass, host);
        for (std::size_t i = 0; i < n; ++i) {
            const auto at = draw_row(p, i == cursor, rows[i], pass, host);
            if (i == cursor) p.anchor = at;
        }
        foot(p, viewer, pass, host);
        if (note_) notice_lines(p, note_);
        fit(text, sizeof text, "%s: choose  %s: back", keys.select, keys.back);
        hint(p, text);
    }

private:
    enum class Do : std::uint8_t {
        moving,  // what is going on: back to its page
        copying,
        invited,  // index
        map,      // index
        get,
        page,  // to and from a phone or a computer
        give,
        copy,
        remove,
        anyone,
        reader,  // index
        wifi,
        bluetooth,
        code,
        stop,
        near,
        site,
        other,  // Wi-Fi than the one that is kept
        forget,
        network,  // index
        again,
        offer,  // index
        done
    };
    struct Row {
        Do what{};
        std::size_t index{};
    };
    using Rows = std::array<Row, 40>;
    static constexpr std::size_t invites_max = 3;
    static constexpr std::uint64_t note_ms = 6000;
    using Stage = map::Mover::Stage;
    using Goal = map::Mover::Goal;
    using Step = map::Copy::Step;

    void say(const char* text, std::uint64_t now) noexcept {
        note_ = text;
        note_until_ = now + note_ms;
    }
    void to(Page page) noexcept {
        page_ = page;
        cursor_ = 0;
        note_ = nullptr;
        asked_ = false;
    }
    // What the rows of a page are about, as it is at this moment.
    void see(const map::Viewer* viewer, const ShelfHost& host) const noexcept {
        if (viewer)
            viewer->shelf(shelf_);
        else
            shelf_ = {};
        invites_size_ = host.invites(invites_.data(), invites_.size());
    }
    bool back(map::Passing& pass) noexcept {
        switch (page_) {
            case Page::list:
                return false;
            case Page::map:
            case Page::source:
            case Page::copy:
                to(Page::list);
                return true;
            case Page::whom:
                to(Page::map);
                return true;
            case Page::how:
                to(Page::whom);
                return true;
            case Page::networks:
                pass.mover.stop();
                to(Page::source);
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
    std::size_t list(Rows& rows, const map::Passing& pass, const ShelfHost& host) const noexcept {
        std::size_t n = 0;
        const auto add = [&](Do what, std::size_t index = 0) noexcept {
            if (n < rows.size()) rows[n++] = {what, index};
        };
        const auto& m = pass.mover;
        switch (page_) {
            case Page::list:
                if (m.stage() != Stage::idle) add(Do::moving);
                if (pass.copy.step() != Step::idle) add(Do::copying);
                for (std::size_t i = 0; i < invites_size_; ++i)
                    add(Do::invited, i);
                for (std::size_t i = 0; i < shelf_.size; ++i)
                    add(Do::map, i);
                add(Do::get);
                add(Do::page);
                break;
            case Page::map:
                add(Do::give);
                add(Do::copy);
                add(Do::remove);
                break;
            case Page::whom:
                for (std::size_t i = 0; i < host.readers(); ++i)
                    add(Do::reader, i);
                add(Do::anyone);
                break;
            case Page::how:
                add(Do::wifi);
                add(Do::bluetooth);
                break;
            case Page::giving:
                if (m.stage() == Stage::open && !m.over_bluetooth()) add(Do::code);
                add(m.busy() ? Do::stop : Do::done);
                break;
            case Page::source:
                for (std::size_t i = 0; i < invites_size_; ++i)
                    add(Do::invited, i);
                add(Do::near);
                add(Do::site);
                if (host.home().set()) {
                    add(Do::other);
                    add(Do::forget);
                }
                break;
            case Page::networks:
                for (std::size_t i = 0; i < near_size_; ++i)
                    add(Do::network, i);
                if (!m.looking()) add(Do::again);
                break;
            case Page::coming:
                if (m.stage() == Stage::choosing)
                    for (std::size_t i = 0; i < m.offers_size(); ++i)
                        add(Do::offer, i);
                add(m.busy() ? Do::stop : Do::done);
                break;
            case Page::copy:
                add(pass.copy.step() == Step::done || pass.copy.step() == Step::failed ? Do::done
                                                                                       : Do::stop);
                break;
            case Page::code:
            case Page::key:
                break;
        }
        return n;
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
                map::Shelf one{};
                one.at[one.size++] = at_;
                if (!host.offer_openly(one, false)) return say(no_wifi, now);
                who_ = {};
                return to(Page::giving);
            }
            case Do::reader: {
                const auto r = host.reader(row.index);
                who_ = r.id;
                name_ = {};
                fit(name_.data(), name_.size(), "%s", r.name);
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
            case Do::near:
            case Do::other:
                if (taken(pass, host, now)) return;
                if (!m.has_wifi()) return say(no_wifi, now);
                site_ = row.what == Do::other;
                near_size_ = 0;
                m.look();
                return to(Page::networks);
            case Do::site:
                if (taken(pass, host, now)) return;
                if (!m.has_wifi()) return say(no_wifi, now);
                site_ = true;
                if (host.home().set()) return from_site(host.home(), pass, host);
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
        }
    }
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
        const bool wanted = *host.continent() && !map::find(shelf_, own);
        pass.mover.get(wifi.name, wifi.key, true, wanted ? &own : nullptr);
        to(Page::coming);
    }

    // ---- the key of a network --------------------------------------------------------
    bool key_input(Key key, char c, map::Passing& pass, ShelfHost& host) noexcept {
        const auto n = std::strlen(net_.key);
        if (key == Key::back) {
            to(Page::networks);
        } else if (key == Key::erase) {
            if (n) net_.key[n - 1] = 0;
        } else if (key == Key::character) {
            if (c >= ' ' && c < 127 && n + 1 < sizeof net_.key) net_.key[n] = c;
        } else if (key == Key::select && n >= map::Net::key_min) {
            join(pass, host);
        }
        return true;
    }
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
    static constexpr const char* no_wifi = "Wi-Fi is not there on this device.";
    static const char* why_words(map::Mover::Why why) noexcept {
        using W = map::Mover::Why;
        switch (why) {
            case W::memory:
                return "There is not enough memory now. Restart the device and try again.";
            case W::not_there:
                return "The network was not found. Bring the devices close together.";
            case W::key:
                return "The key was not accepted.";
            case W::address:
                return "Joined, but the network does not talk to this device.";
            case W::lost:
                return "The connection was lost.";
            case W::refused:
                return "The other side did not give it.";
            case W::nothing:
                return "There is no map to get.";
            case W::room:
                return "The card has no room for it.";
            case W::card:
                return "The card could not be written.";
            case W::no_card:
                return "The SD card is out.";
            case W::unsuited:
                return "It is no map this device can show.";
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
                return "The other card has a map of this name already.";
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
                title(p, ui::ic::map, map::title_of(at_.path).data());
                map::size_words(at_.bytes, size, sizeof size);
                ui::addf(p, Role::text, "%s, zoom steps %u to %u", size,
                         static_cast<unsigned>(at_.about.least),
                         static_cast<unsigned>(at_.about.most));
                p.gap();
                break;
            case Page::whom:
                title(p, ui::ic::send, "Give the map to");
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
        title(p, ui::ic::send, page ? "Phone or computer" : "Giving a map");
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
                ui::para(p, Role::warn, why_words(m.why()), 38);
                break;
            default:
                break;
        }
        p.gap();
    }
    void draw_coming(ui::Page& p, const map::Mover& m, const ShelfHost& host) const noexcept {
        const auto& r = m.report();
        title(p, ui::ic::map, "Getting a map");
        switch (m.stage()) {
            case Stage::waiting:
            case Stage::joining:
                if (m.over_bluetooth())
                    p.add(Role::text, "Connecting over Bluetooth...");
                else
                    ui::addf(p, Role::text, "Joining %s...", m.network());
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
            case Stage::done:
                ui::addf(p, Role::strong, "%c %s", ui::ic::check, r.name.data());
                p.add(Role::text, "It is on the card.");
                break;
            case Stage::failed:
                ui::para(p, Role::warn, why_words(m.why()), 38);
                break;
            default:
                p.add(Role::text, "It has ended.");
                break;
        }
        (void)host;
        p.gap();
    }
    void draw_copy(ui::Page& p, const map::Copy& c) const noexcept {
        const auto name = map::title_of(c.what().path);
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
            case Do::map: {
                const auto& item = shelf_.at[r.index];
                map::size_words(item.bytes, right, sizeof right);
                fit(text, sizeof text, "%.24s", map::title_of(item.path).data());
                return menu(p, focus, ui::sky, ui::ic::map, text, right);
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
                return menu(p, focus, ui::mint, ui::ic::people, "A device nearby");
            case Do::site:
                if (host.home().set()) fit(right, sizeof right, "%.12s", host.home().name);
                return menu(p, focus, ui::sky, ui::ic::globe, "meshable.org",
                            host.home().set() ? right : nullptr);
            case Do::other:
                return menu(p, focus, ui::violet, ui::ic::globe, "meshable.org over other Wi-Fi");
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
                if (host.readers())
                    ui::para(p, Role::muted,
                             "A contact's device gets the key with a message. Anyone else types it "
                             "in.",
                             38);
                break;
            case Page::giving:
                if (m.busy() && !m.over_bluetooth())
                    ui::para(p, Role::muted,
                             "Only maps are given, nothing else on the card. Bluetooth is off "
                             "meanwhile, and Wi-Fi goes off by itself.",
                             38);
                break;
            case Page::source:
                ui::para(p, Role::muted,
                         "A device nearby is quicker and needs no internet: there, choose the map "
                         "and \"Give it to someone\".",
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
                else if (m.stage() == Stage::getting)
                    ui::para(p, Role::muted, "You can leave this page; it goes on.", 38);
                break;
            default:
                break;
        }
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

    Page page_{};
    std::size_t cursor_{};
    const char* note_{};
    std::uint64_t note_until_{}, look_next_{};
    bool asked_{};
    map::Item at_{};
    DeviceId who_{};
    std::array<char, name_max + 1> name_{};
    bool site_{};
    HomeWifi net_{};
    std::array<map::Net::Found, map::Net::found_max> near_{};
    std::size_t near_size_{};
    ui::qr::Code code_{};
    bool second_{}, code_ok_{};
    mutable map::Shelf shelf_{};
    mutable std::array<ShelfHost::Invited, invites_max> invites_{};
    mutable std::size_t invites_size_{};
};

}  // namespace meshable::contacts
