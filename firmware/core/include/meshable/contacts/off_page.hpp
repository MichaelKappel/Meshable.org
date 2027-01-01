#pragma once
// "Screen, power, buttons" (v0.1.267; owner: "There has to be a way to turn off
// the device"). What can be switched off, and what each button on the edge of
// the device does. Nothing is switched off here: App saves first, then the
// device does it (native-idf/main/idf_off.hpp).
//
// Before this nothing could turn the Pager off. Holding POWER only makes its
// charger chip start it again, which looked like "it just turns back on".
#include "card.hpp"
#include "choosing.hpp"

namespace meshable::contacts {

enum class Off : std::uint8_t { nothing, dark, off, restart };

class OffPage : private Choosing<std::uint8_t> {
public:
    void open() noexcept { to(menu_page); }
    void leave(Off what) noexcept {
        what_ = what;
        to(going);
    }
    Off leaving() const noexcept { return page_ == going ? what_ : Off::nothing; }
    // Moving in the list is the app's: it also scrolls what stands below.
    std::size_t rows() const noexcept { return page_ == menu_page ? 3 : page_ == sure ? 2 : 0; }
    std::size_t& cursor() noexcept { return cursor_; }

    // A key other than up and down. False: the page is left. `out`: what is wanted.
    bool input(Key key, Off& out) noexcept {
        out = Off::nothing;
        if (page_ == going) return true;
        if (key == Key::back) {
            if (page_ == menu_page) return false;
            to(menu_page);
        } else if (key == Key::select && page_ == sure) {
            if (cursor_)
                to(menu_page);
            else
                out = Off::off;
        } else if (key == Key::select && cursor_ == 1) {
            to(sure);
        } else if (key == Key::select) {
            out = cursor_ ? Off::restart : Off::dark;
        }
        return true;
    }

    // `cable`: it is being charged now, as far as the device can tell.
    void draw(ui::Page& p, Model model, bool cable, const KeyLabels& keys) const noexcept {
        const bool pager = model == Model::pager;
        p.tone = tone_settings;
        if (page_ == going) {
            const bool off = what_ == Off::off;
            title(p, ui::ic::power, off ? "Turning off" : "Starting again");
            ui::para(p, Role::text, "Saving first. One moment.");
            if (off) ui::para(p, Role::muted, turn_on(pager, cable));
            return;
        }
        if (page_ == sure) {
            title(p, ui::ic::power, "Turn off?");
            ui::para(p, Role::text, "No messages arrive while it is off.");
            ui::para(p, Role::strong, turn_on(pager, cable));
            row_at(p, 0, ui::coral, ui::ic::power, "Turn off");
            row_at(p, 1, ui::violet, ui::ic::back, "Leave it on");
            return draw_end(p, keys);
        }
        title(p, ui::ic::power, "Screen, power, buttons");
        row_at(p, 0, ui::amber, ui::ic::sun, "Screen off", pager ? "BOOT" : nullptr);
        row_at(p, 1, ui::coral, ui::ic::power, "Turn off", "only here");
        row_at(p, 2, ui::sky, ui::ic::home, "Start again", "RST");
        if (pager) {
            // With the three rows above, all that the Pager shows at once.
            p.add(Role::strong, "Left, RST: starts again, saves nothing");
            p.add(Role::strong, "Middle, BOOT: screen; hold: this page");
            p.add(Role::strong, "Right, POWER: hold 1 s to turn it on");
            ui::para(p, Role::text, "POWER cannot turn it off. Held for long, it starts again.");
            ui::para(p, Role::muted,
                     "If the installer does not find it: hold BOOT and press RST. The screen "
                     "stays dark. RST ends that.");
        } else {
            ui::para(p, Role::strong, "Switch and buttons:");
            ui::para(p, Role::text,
                     "Switch on the side: cuts the power. Turn off here first, "
                     "then everything is saved.");
            ui::para(p, Role::text, "RST on the side: starts again at once, without saving.");
            ui::para(p, Role::text,
                     "Trackball: press to choose. When off, hold it 1 s to turn on.");
            ui::para(p, Role::muted,
                     "If the installer does not find it: hold the trackball down and press RST. "
                     "The screen stays dark. RST ends that.");
        }
        draw_end(p, keys);
    }

private:
    static constexpr std::uint8_t menu_page = 0, sure = 1, going = 2;
    static const char* turn_on(bool pager, bool cable) noexcept {
        if (!pager) return "To turn it on again, hold the trackball down for 1 second.";
        return cable ? "The cable is in, so it goes on charging. To turn it on again, hold BOOT "
                       "for 1 second."
                     : "To turn it on again, hold POWER for 1 second.";
    }
    void row_at(ui::Page& p, std::size_t i, std::uint8_t hue, char icon, const char* words,
                const char* button = nullptr) const noexcept {
        const auto at = menu(p, i == cursor_, hue, icon, words, button);
        if (i == cursor_) p.anchor = at;
    }
    Off what_{};
};

}  // namespace meshable::contacts
