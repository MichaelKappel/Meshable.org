#pragma once
// Device tools Home on the legible tier (v0.1.219): the same ten items, in
// the same order, with the same focus as the compact frame (frame.hpp); only
// the drawing differs. Input stays with the controller. Other shell screens,
// overlays and a paused draft keep the compact frame for now.
#include "frame.hpp"
#include "meshable/ui/page.hpp"
#include <cstdio>

namespace meshable::pager_app {

// Builds Home as a legible page; false when Home is not what is shown.
// `meshable` adds the B key back to Meshable (the contacts app is attached);
// `chips` is the Bluetooth and LoRa status markup from the app, or empty.
inline bool legible_home(const Shell& shell, const Controller& controls, bool meshable,
                         bool sd_notes, const char* chips, ui::Page& p) noexcept {
    const auto status = shell.status();
    if (status.screen != Screen::home || controls.overlay() != Overlay::none ||
        shell.draft_paused())
        return false;
    namespace mk = ui::mk;
    namespace ic = ui::ic;
    p.clear();
    p.tone = ui::amber;
    char text[ui::line_bytes + 1];
    std::snprintf(text, sizeof text, "%c Device tools", ic::tools);
    p.title.set(ui::Role::title, text);
    const bool saver = controls.energy().mode == EnergyMode::saver;
    // The app's chips take under 48 of these 56 bytes; the rest always fits.
    std::snprintf(text, sizeof text, "%.56s%s%c %c %s %c", chips && *chips ? chips : "",
                  chips && *chips ? " " : "", saver ? mk::warn : mk::key, ic::sun,
                  saver ? "SAVER ON" : "SAVER OFF", mk::end);
    p.add(ui::Role::text, text);
    const auto timer = controls.countdown().state();
    const char* timer_text = timer == CountdownState::expired ? "Timer: EXPIRED"
                             : timer == CountdownState::running || timer == CountdownState::starting
                                 ? "Timer: active"
                             : timer == CountdownState::clock_fault ? "Timer: clock fault"
                                                                    : "Countdown timer";
    struct Item {
        char icon;
        std::uint8_t hue;
        const char* words;
    };
    const Item items[home_items] = {
        {ic::lora, ui::violet, "Networks"},      {ic::note, ui::mint, "Compose Meshtastic"},
        {ic::note, ui::sky, "Compose MeshCore"}, {ic::chat, ui::mint, "Inbox"},
        {ic::battery, ui::green, "Power"},       {ic::tools, ui::violet, "Diagnostics"},
        {ic::gear, ui::amber, "Settings"},       {ic::lock, ui::cyan, "SD workspace"},
        {ic::clock, ui::pink, timer_text},       {ic::sun, ui::amber, "Energy Saver"},
    };
    for (std::size_t i = 0; i < home_items; ++i) {
        const bool focus = controls.focus_index() == i;
        char left[ui::line_bytes + 1], right[32] = "";
        std::snprintf(left, sizeof left, "%c %c%c%c %s", focus ? '>' : ' ', mk::ink(items[i].hue),
                      items[i].icon, mk::end, items[i].words);
        if (i == 3 && (status.mt_unread || status.mc_unread))
            std::snprintf(right, sizeof right, "%c MT %zu MC %zu %c ", mk::danger, status.mt_unread,
                          status.mc_unread, mk::end);
        else if (i == 8 && timer == CountdownState::expired)
            std::snprintf(right, sizeof right, "%c done %c ", mk::danger, mk::end);
        else if (i == 9)
            std::snprintf(right, sizeof right, "%c %s %c ", saver ? mk::ok : mk::key,
                          saver ? "ON" : "OFF", mk::end);
        ui::Line l{};
        ui::spread(l, focus ? ui::Role::focus : ui::Role::text, left, right);
        const auto at = p.add(l.role, l.text.data());
        if (focus) p.anchor = at;
    }
    // Every row is for items: P (SD notes) shares the key hint instead of a footer.
    p.hint.set(ui::Role::hint, meshable && sd_notes ? "Enter: open  B: Meshable  P: SD notes"
                               : meshable           ? "Wheel: move  Enter: open  B: Meshable"
                               : sd_notes           ? "Wheel: move  Enter: open  P: SD notes"
                                                    : "Wheel: move  Enter: open");
    return true;
}

}  // namespace meshable::pager_app
