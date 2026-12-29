#pragma once
// The pages about the time (v0.1.253): what the device believes and where from,
// the time zone, 12 or 24 hours, and setting it by hand.
//
// A class of its own beside App, which owns one, hands it the keys while its
// view is open and draws it.
#include "meshable/base/text.hpp"
#include "keys.hpp"
#include "look.hpp"
#include "../clock/words.hpp"

namespace meshable::contacts {

class TimePages : private AppLook {
public:
    // `region`: where the radio is used, to open the list of zones nearby.
    void open(const clocks::Clock& clock, std::uint8_t region) noexcept {
        page_ = Page::menu;
        cursor_ = 0;
        region_ = region;
        note_ = nullptr;
        find_zone(clock);
    }
    bool typing() const noexcept { return page_ == Page::typed; }
    // Moving in a list is the app's: it also scrolls what stands below.
    std::size_t rows() const noexcept {
        return page_ == Page::menu ? menu_rows : page_ == Page::zone ? clocks::place_count : 0;
    }
    std::size_t& cursor() noexcept { return page_ == Page::zone ? zone_ : cursor_; }

    // A key other than up and down. False: the pages are left.
    bool input(Key key, char c, clocks::Clock& clock, std::uint64_t now) noexcept {
        switch (page_) {
            case Page::menu:
                note_ = nullptr;
                if (key == Key::back) return false;
                if (key == Key::select) menu(clock);
                break;
            case Page::zone:
                if (key == Key::back) page_ = Page::menu;
                if (key == Key::select) pick_zone(clock);
                break;
            case Page::typed:
                type(key, c, clock, now);
                break;
        }
        return true;
    }

    void draw(ui::Page& p, const clocks::Clock& clock, std::uint64_t now,
              const KeyLabels& keys) const noexcept {
        p.tone = tone_settings;
        switch (page_) {
            case Page::menu:
                return draw_menu(p, clock, now, keys);
            case Page::zone:
                return draw_zones(p, clock, now, keys);
            case Page::typed:
                return draw_typed(p, keys);
        }
    }

private:
    enum class Page : std::uint8_t { menu, zone, typed };
    static constexpr std::size_t menu_rows = 3, digits = 12;

    void find_zone(const clocks::Clock& clock) noexcept {
        const auto row = clocks::place_of(clock.look().zone);
        zone_ = clock.look().zone_known && row < clocks::place_count ? row
                                                                     : clocks::place_near(region_);
    }
    void menu(clocks::Clock& clock) noexcept {
        if (cursor_ == 1) {
            auto look = clock.look();
            look.hours24 = !look.hours24;
            clock.change(look);
            return;
        }
        if (cursor_ == 2 && clock.look().zone_known) {
            used_ = 0;
            page_ = Page::typed;
            return;
        }
        // What is typed is local time, so the zone comes first.
        if (cursor_ == 2) note_ = "Choose your time zone first, then type the time.";
        find_zone(clock);
        page_ = Page::zone;
    }
    void pick_zone(clocks::Clock& clock) noexcept {
        auto look = clock.look();
        look.zone = clocks::places[zone_ < clocks::place_count ? zone_ : 0].zone;
        look.zone_known = look.zone_picked = true;
        clock.change(look);
        page_ = Page::menu;
        note_ = nullptr;
    }
    void type(Key key, char c, clocks::Clock& clock, std::uint64_t now) noexcept {
        if (key == Key::back) {
            page_ = Page::menu;
            note_ = nullptr;
        } else if (key == Key::erase) {
            note_ = nullptr;
            if (used_) --used_;
        } else if (key == Key::character && base::is_digit(c) && used_ < digits) {
            note_ = nullptr;
            typed_[used_++] = c;
        } else if (key == Key::select) {
            finish(clock, now);
        }
    }
    unsigned part(std::size_t from, std::size_t n) const noexcept {
        unsigned v = 0;
        for (std::size_t i = from; i < from + n; ++i)
            v = v * 10 + static_cast<unsigned>(typed_[i] - '0');
        return v;
    }
    void finish(clocks::Clock& clock, std::uint64_t now) noexcept {
        if (used_ != digits) {
            note_ = "Type all twelve numbers.";
            return;
        }
        const auto year = static_cast<std::int32_t>(part(0, 4));
        const auto month = part(4, 2), day = part(6, 2), hour = part(8, 2), minute = part(10, 2);
        if (!clocks::real_date(year, month, day) || hour > 23 || minute > 59) {
            note_ = "There is no such day or time.";
            return;
        }
        const auto utc = clocks::utc_of(clock.look().zone,
                                        clocks::seconds_of(year, month, day, hour, minute, 0));
        if (!clocks::plausible(utc) ||
            !clock.set(clocks::Source::typed, static_cast<std::uint32_t>(utc), now)) {
            note_ = "That day is too long ago or too far off.";
            return;
        }
        note_ = nullptr;
        page_ = Page::menu;
        cursor_ = 0;
    }

    void draw_menu(ui::Page& p, const clocks::Clock& clock, std::uint64_t now,
                   const KeyLabels& keys) const noexcept {
        title(p, ui::ic::clock, "Time");
        const auto& look = clock.look();
        char text[64], right[24];
        if (const auto m = clock.here(now)) {
            char date[24], time[12];
            clocks::date_words(m->date, look.hours24, date, sizeof date);
            clocks::time_words(*m, look.hours24, time, sizeof time);
            ui::addf(p, Role::strong, "%s  %s %d", time, date, static_cast<int>(m->date.year));
            ui::addf(p, Role::muted, "Time %s", clocks::source_words(clock.source()));
        } else {
            p.add(Role::strong,
                  clock.known() ? "Which time zone are you in?" : "The time is not known yet.");
        }
        const auto row = clocks::place_of(look.zone);
        if (!look.zone_known)
            fit(right, sizeof right, "choose");
        else if (row < clocks::place_count)
            fit(right, sizeof right, "%s", clocks::places[row].name);
        else
            clocks::offset_words(look.zone, right, sizeof right);
        const std::size_t at[menu_rows] = {
            AppLook::menu(p, cursor_ == 0, ui::sky, ui::ic::globe, "Time zone", right),
            AppLook::menu(p, cursor_ == 1, ui::amber, ui::ic::clock, "Clock",
                          look.hours24 ? "24 hours" : "12 hours"),
            AppLook::menu(p, cursor_ == 2, ui::mint, ui::ic::gear, "Set it by hand")};
        if (cursor_ < menu_rows) p.anchor = at[cursor_];
        p.gap();
        if (!clock.known()) {
            ui::para(p, Role::muted,
                     "It comes from the computer you install with, from GPS on a T-Deck Plus, or "
                     "from devices nearby. Until then messages show how long ago they came.",
                     39);
        }
        fit(text, sizeof text, "%s: %s  %s: back", keys.select, cursor_ == 1 ? "change" : "open",
            keys.back);
        hint(p, text);
    }
    void draw_zones(ui::Page& p, const clocks::Clock& clock, std::uint64_t now,
                    const KeyLabels& keys) const noexcept {
        title(p, ui::ic::globe, "Time zone");
        const auto utc = clock.at(now);
        // A page holds 40 lines and the list is longer: the rows around the
        // chosen one are enough for any screen.
        constexpr std::size_t around = 16;
        const std::size_t first = zone_ > around ? zone_ - around : 0;
        for (std::size_t i = first; i < clocks::place_count && i <= zone_ + around; ++i) {
            const auto& place = clocks::places[i];
            char value[16], right[20];
            if (utc)
                clocks::time_words(clocks::local(place.zone, utc), clock.look().hours24, value,
                                   sizeof value);
            else
                clocks::offset_words(place.zone, value, sizeof value);
            fit(right, sizeof right, "%s ", value);  // clear of the scroll mark
            const auto at = row(p, i == zone_, place.name, right);
            if (i == zone_) p.anchor = at;
        }
        if (note_)
            notice_lines(p, note_);
        else
            p.add_footer(Role::muted, utc ? "Choose the row that shows your time."
                                          : "Summer time is added by itself.");
        char text[64];
        fit(text, sizeof text, "%s: choose  %s: back", keys.select, keys.back);
        hint(p, text);
    }
    void draw_typed(ui::Page& p, const KeyLabels& keys) const noexcept {
        title(p, ui::ic::clock, "Set the time by hand");
        p.add(Role::text, "Year, month, day, hour (0-23), minute:");
        p.gap();
        char text[64];
        std::size_t n = 0;
        text[n++] = ' ';
        text[n++] = ' ';
        for (std::size_t i = 0; i < digits; ++i) {
            if (i == 4 || i == 6) text[n++] = '-';
            if (i == 8) {
                text[n++] = ' ';
                text[n++] = ' ';
            }
            if (i == 10) text[n++] = ':';
            text[n++] = i < used_ ? typed_[i] : i == used_ ? '_' : '.';
        }
        text[n] = 0;
        p.anchor = p.add(Role::focus, text);
        p.gap();
        if (note_) {
            notice_lines(p, note_);
        } else {
            p.add_footer(Role::muted,
                         keys.typing ? "Numbers: ALT with the key" : "Numbers: SYM with the key");
        }
        if (used_ == digits)
            fit(text, sizeof text, "%s: set it  %s: back", keys.send, keys.back);
        else
            fit(text, sizeof text, "%s: back", keys.back);
        hint(p, text);
    }

    Page page_{};
    std::size_t cursor_{}, zone_{};
    std::uint8_t region_{};
    std::array<char, digits> typed_{};
    std::size_t used_{};
    const char* note_{};
};

}  // namespace meshable::contacts
