#pragma once
// The pages about the way somebody walks (v0.1.260), "My route" on the screen:
// tracking it, being led back along it, and the older ones on the card.
//
// A class of its own beside PlacePages, which opens it and shows the map.
#include "../clock/words.hpp"
#include "../place/finder.hpp"
#include "../place/way_file.hpp"
#include "keys.hpp"
#include "look.hpp"

namespace meshable::contacts {

class WayPage : private AppLook {
public:
    using Way = places::Way;
    using Keeper = places::WayKeeper;
    enum class After : std::uint8_t { stay, leave, map };

    void open() noexcept {
        page_ = Page::main;
        cursor_ = 0;
        note_ = nullptr;
    }
    // Every loop while the page is open.
    void service(Keeper& ways, std::uint64_t now) noexcept {
        if (note_ && now >= until_) note_ = nullptr;
        if (ways.take_unread()) {
            page_ = Page::older;
            say("There is no route in this file.", now);
        }
    }

    // `dice`: a number nobody can guess, for a new way.
    After input(Key key, Keeper& ways, std::uint32_t dice, std::uint64_t now) noexcept {
        auto& way = *ways.way();
        Rows rows;
        const auto n = list(rows, ways);
        if (cursor_ >= n) cursor_ = n ? n - 1 : 0;
        if (key == Key::up || key == Key::down) {
            if (key == Key::down ? cursor_ + 1 < n : cursor_ > 0)
                cursor_ += key == Key::down ? 1 : static_cast<std::size_t>(-1);
            return After::stay;
        }
        if (key == Key::back) {
            if (page_ == Page::main) return After::leave;
            to(Page::main);
            return After::stay;
        }
        if (key != Key::select || !n) return After::stay;
        switch (rows[cursor_].what) {
            case Do::start:
                way.start(dice, now);
                to(Page::main);
                break;
            case Do::back:
            case Do::forth:
                way.follow(rows[cursor_].what == Do::forth);
                to(Page::main);
                break;
            case Do::map:
                return After::map;
            case Do::stop:
                way.stop();
                to(Page::main);
                break;
            case Do::on:
                way.go_on(dice, now);
                to(Page::main);
                break;
            case Do::older:
                ways.look();
                to(Page::older);
                break;
            case Do::open:
                ways.open(ways.kept(rows[cursor_].index));
                to(Page::main);
                break;
            case Do::drop:
                to(Page::sure);
                break;
            case Do::keep:
                to(Page::main);
                break;
            case Do::dropped:
                ways.forget();
                to(Page::main);
                say("Deleted.", now);
                break;
        }
        return After::stay;
    }

    void draw(ui::Page& p, const Keeper& ways, const places::Finder& finder, bool miles,
              std::uint64_t now, const KeyLabels& keys) const noexcept {
        p.tone = ui::violet;
        const auto& way = *ways.way();
        if (page_ == Page::older) {
            title(p, ui::ic::steps, "Older routes");
            if (!ways.listed())
                p.add(Role::muted, "Reading the card...");
            else if (!ways.kept())
                ui::para(p, Role::text,
                         "None yet. A route stays here when you begin another one, and GPX files "
                         "in MESHABLE/ROUTES are listed, too.",
                         38);
        } else if (page_ == Page::sure) {
            title(p, ui::ic::steps, "Delete this route?");
            ui::para(p, Role::text,
                     way.running() ? "Tracking ends, and nothing leads you back any more."
                                   : "It is deleted here and on the card.",
                     38);
            p.gap();
        } else {
            head(p, ways, finder, miles, now);
        }
        Rows rows;
        const auto n = list(rows, ways);
        const auto cursor = cursor_ < n ? cursor_ : n ? n - 1 : 0;
        for (std::size_t i = 0; i < n; ++i) {
            const auto at = draw_row(p, i == cursor, rows[i], ways);
            if (i == cursor) p.anchor = at;
        }
        if (page_ == Page::main && way.running()) {
            p.gap();
            ui::para(p, Role::muted,
                     "The GPS receiver stays on and uses the battery. The footsteps at the top of "
                     "every page say so.",
                     38);
        }
        if (note_) notice_lines(p, note_);
        char text[64];
        fit(text, sizeof text, "%s: choose  %s: back", keys.select, keys.back);
        hint(p, text);
    }

    // ---- for the list of places and for the map ------------------------------------
    static void length_words(const Way& way, bool miles, char* out, std::size_t size) noexcept {
        const auto& g = way.guide();
        const bool led = way.state() == Way::State::following && !g.arrived;
        char far[16];
        places::distance_words(led ? g.left : way.length(), miles, far, sizeof far);
        fit(out, size, "%s%s", far, led ? " left" : "");
    }
    // One line for the foot of the map while it leads. False: nothing to say.
    static bool lead_words(const Way& way, bool miles, char* out, std::size_t size,
                           bool& warn) noexcept {
        if (way.state() != Way::State::following) return false;
        const auto& g = way.guide();
        warn = false;
        char far[16];
        if (!g.known) {
            fit(out, size, "Waiting for satellites...");
        } else if (g.arrived) {
            fit(out, size, "%s", there(way));
        } else if (g.turned) {
            warn = true;
            fit(out, size, "Wrong way. Turn round.");
        } else if (!g.on) {
            warn = true;
            places::distance_words(g.off, miles, far, sizeof far);
            fit(out, size, "Your route: %s to the %s", far, places::direction(g.to));
        } else if (g.turn) {
            places::distance_words(g.turn_in, miles, far, sizeof far);
            fit(out, size, "Go %s. In %s: %s", places::direction(g.to), far,
                g.turn < 0 ? "left" : "right");
        } else {
            fit(out, size, "Go %s", places::direction(g.to));
        }
        return true;
    }
    static const char* there(const Way& way) noexcept {
        return way.forth() ? "You are at the end." : "You are back at the start.";
    }

private:
    enum class Page : std::uint8_t { main, older, sure };
    enum class Do : std::uint8_t {
        start,
        back,
        forth,
        map,
        stop,
        on,
        older,
        open,  // index
        drop,
        keep,
        dropped
    };
    struct Row {
        Do what{};
        std::size_t index{};
    };
    using Rows = std::array<Row, Keeper::kept_max>;
    static constexpr std::uint16_t walking = 80;  // cm a second

    void say(const char* text, std::uint64_t now) noexcept {
        note_ = text;
        until_ = now + 6000;
    }
    void to(Page page) noexcept {
        page_ = page;
        cursor_ = 0;
        note_ = nullptr;
    }
    std::size_t list(Rows& rows, const Keeper& ways) const noexcept {
        const auto& way = *ways.way();
        const bool card = ways.card() != Keeper::Card::none;
        std::size_t n = 0;
        const auto add = [&](Do what, std::size_t index = 0) noexcept {
            if (n < rows.size()) rows[n++] = {what, index};
        };
        if (page_ == Page::sure) {
            add(Do::keep);
            add(Do::dropped);
            return n;
        }
        if (page_ == Page::older) {
            for (std::size_t i = 0; ways.listed() && i < ways.kept(); ++i)
                add(Do::open, i);
            return n;
        }
        if (ways.opening()) return 0;
        using State = Way::State;
        const bool two = way.size() + (way.tip() ? 1u : 0u) >= 2;
        switch (way.state()) {
            case State::none:
                add(Do::start);
                if (card) add(Do::older);
                return n;
            case State::recording:
                if (two) add(Do::back);
                add(Do::map);
                add(Do::stop);
                break;
            case State::following:
                if (!way.guide().arrived) {
                    add(Do::map);
                    add(Do::on);
                    add(Do::stop);
                    break;
                }
                [[fallthrough]];
            case State::stopped:
                if (two) {
                    add(Do::back);
                    add(Do::forth);
                }
                add(Do::map);
                add(Do::on);
                add(Do::start);
                if (card) add(Do::older);
                break;
        }
        add(Do::drop);
        return n;
    }
    void head(ui::Page& p, const Keeper& ways, const places::Finder& finder, bool miles,
              std::uint64_t now) const noexcept {
        using State = Way::State;
        const auto& way = *ways.way();
        const auto* here = finder.here(now, places::Finder::fresh_ms);
        const auto state = way.state();
        const auto& g = way.guide();
        char far[16];
        title(p, ui::ic::steps,
              state == State::following && !g.arrived
                  ? way.forth() ? "Along my route" : "The way back"
                  : "My route");
        if (ways.opening()) {
            p.add(Role::muted, "Reading the card...");
            return;
        }
        if (state == State::none) {
            ui::para(p, Role::text,
                     "The device remembers where you walk, and leads you back the way you came.",
                     38);
            if (ways.card() == Keeper::Card::reading) p.add(Role::muted, "Reading the card...");
            p.gap();
            return;
        }
        if (state == State::following && !g.arrived) {
            lead(p, way, here, miles);
        } else {
            if (g.arrived && state == State::following) p.add(Role::strong, there(way));
            places::distance_words(way.length(), miles, far, sizeof far);
            const auto minutes = (way.seconds() + 30) / 60;
            if (minutes >= 60)
                ui::addf(p, Role::strong, "%s in %u h %02u min", far,
                         static_cast<unsigned>(minutes / 60), static_cast<unsigned>(minutes % 60));
            else if (minutes)
                ui::addf(p, Role::strong, "%s in %u min", far, static_cast<unsigned>(minutes));
            else
                p.add(Role::strong, far);
            if (*way.name()) {
                char name[Way::name_max + 2];
                name_words(way.name(), name);
                ui::addf(p, Role::text, "%s %s", state == State::recording ? "Since" : "From",
                         name);
            }
            if (here && way.size() && !g.arrived) {
                const auto start = way[0].at;
                const float off = places::metres(here->at, start);
                places::distance_words(off, miles, far, sizeof far);
                if (off > 40)
                    ui::addf(p, Role::text, "The start is %s %s", far,
                             places::short_direction(places::bearing(here->at, start)));
            }
        }
        if (way.running() && !here) waiting(p, finder, now);
        switch (ways.card()) {
            case Keeper::Card::none:
                ui::para(p, Role::warn, "No card: it is known until you switch off.", 38);
                break;
            case Keeper::Card::other:
                ui::para(p, Role::warn,
                         "Another card is in. This route is known until you switch off.", 38);
                break;
            case Keeper::Card::failed:
                ui::para(p, Role::warn,
                         "The card cannot be written. It is known until you switch off.", 38);
                break;
            default:
                if (state == State::recording) p.add(Role::muted, "Kept on the card as you walk.");
                break;
        }
        p.gap();
    }
    // "2026-12-28 1405" with the colon no file name may have.
    static void name_words(const char* name, char (&out)[Way::name_max + 2]) noexcept {
        const auto digit = [name](std::size_t i) noexcept {
            return name[i] >= '0' && name[i] <= '9';
        };
        const auto n = std::strlen(name);
        if (n >= 15 && name[4] == '-' && name[7] == '-' && name[10] == ' ' && digit(11) &&
            digit(12) && digit(13) && digit(14) && (n == 15 || name[15] == ' '))
            fit(out, sizeof out, "%.13s:%s", name, name + 13);
        else
            fit(out, sizeof out, "%s", name);
    }
    static void waiting(ui::Page& p, const places::Finder& finder, std::uint64_t now) noexcept {
        using State = places::Finder::State;
        const auto s = finder.state(now);
        if (s == State::absent)
            p.add(Role::warn, "This device has no GPS receiver.");
        else if (s == State::silent)
            p.add(Role::warn, "The GPS receiver does not answer.");
        else if (finder.in_view())
            ui::addf(p, Role::muted, "Looking for satellites, %u heard...", finder.in_view());
        else
            p.add(Role::muted, "Looking for satellites. Go outside.");
    }
    static void lead(ui::Page& p, const Way& way, const clocks::Fix* here, bool miles) noexcept {
        const auto& g = way.guide();
        char far[16];
        places::distance_words(g.left, miles, far, sizeof far);
        ui::addf(p, Role::strong, "%s to %s", far, way.forth() ? "the end" : "the start");
        if (!g.known) return;
        const bool moves = here && here->speed_cm >= walking;
        if (g.turned) p.add(Role::warn, "This is the wrong way. Turn round.");
        if (!g.on) {
            places::distance_words(g.off, miles, far, sizeof far);
            ui::addf(p, Role::warn, "You are %s beside your route.", far);
        }
        if (moves)
            ui::addf(p, Role::text, "%s %s, %s", g.on ? "Go" : "It is", places::direction(g.to),
                     places::side(g.to, here->course));
        else
            ui::addf(p, Role::text, "%s %s", g.on ? "Go" : "It is", places::direction(g.to));
        if (g.on && g.turn && !g.turned) {
            places::distance_words(g.turn_in, miles, far, sizeof far);
            ui::addf(p, Role::text, "In %s to the %s", far, g.turn < 0 ? "left" : "right");
        }
        if (g.on && g.gap) p.add(Role::muted, "No satellites were heard here before.");
    }
    std::size_t draw_row(ui::Page& p, bool focus, const Row& r, const Keeper& ways) const noexcept {
        const auto& way = *ways.way();
        char name[Way::name_max + 2];
        switch (r.what) {
            case Do::start:
                return menu(
                    p, focus, ui::violet, ui::ic::steps,
                    way.state() == Way::State::none ? "Track my route" : "Start a new route");
            case Do::back:
                return menu(
                    p, focus, ui::mint, ui::ic::back,
                    way.state() == Way::State::recording ? "Take me back" : "Take me to its start");
            case Do::forth:
                return menu(p, focus, ui::mint, ui::ic::chevron, "Take me to its end");
            case Do::map:
                return menu(p, focus, ui::sky, ui::ic::map, "Show it on the map");
            case Do::stop:
                return menu(
                    p, focus, ui::coral, ui::ic::cross,
                    way.state() == Way::State::recording ? "Stop tracking" : "Stop leading me");
            case Do::on:
                return menu(p, focus, ui::violet, ui::ic::steps,
                            way.state() == Way::State::following && !way.guide().arrived
                                ? "Track on from here"
                                : "Go on tracking");
            case Do::older:
                return menu(p, focus, ui::sky, ui::ic::note, "Older routes");
            case Do::open:
                name_words(ways.kept(r.index), name);
                return menu(p, focus, ui::violet, ui::ic::steps, name);
            case Do::drop:
                return menu(p, focus, ui::coral, ui::ic::cross, "Delete it");
            case Do::keep:
                return menu(p, focus, ui::mint, ui::ic::back, "Keep it");
            case Do::dropped:
                return menu(p, focus, ui::coral, ui::ic::cross, "Delete it");
        }
        return ui::Page::none;
    }

    Page page_{};
    std::size_t cursor_{};
    const char* note_{};
    std::uint64_t until_{};
};

}  // namespace meshable::contacts
