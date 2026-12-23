#pragma once
// Every other Device tools screen on the legible tier (v0.1.220): the shell's
// own compact frame, reflowed into a ui::Page with the v0.1.218 elements.
// Nothing about a screen is duplicated here: words, order and focus come from
// render_frame(); only the drawing changes. Input stays with the controller.
//
//   row 0 (header) and row 1 (battery/queue line)  -> the runtime title band
//   row 2 "Name | detail | detail"                  -> title "Name", detail muted
//   focused rows                                     -> Role::focus with '>'
//   rows of logical keys "Wheel: a | Back: b"         -> keycap hint rows
//   "...: ON" / "...: OFF"                           -> green / grey chips
//   longer rows                                      -> word-wrapped at 40
#include "frame.hpp"
#include "meshable/ui/page.hpp"
#include <cstring>

namespace meshable::pager_app {
namespace shell_page {

struct Look {
    char icon;
    std::uint8_t tone;
    const char* name;  // title when row 2 is empty
};
inline Look look(Screen s) noexcept {
    namespace ic = ui::ic;
    switch (s) {
        case Screen::networks:
            return {ic::lora, ui::violet, "Networks"};
        case Screen::compose:
            return {ic::note, ui::mint, "Compose"};
        case Screen::review:
            return {ic::check, ui::mint, "Review"};
        case Screen::inbox:
            return {ic::chat, ui::mint, "Inbox"};
        case Screen::power:
            return {ic::battery, ui::green, "Power"};
        case Screen::diagnostics:
            return {ic::tools, ui::violet, "Diagnostics"};
        case Screen::settings:
            return {ic::gear, ui::amber, "Settings"};
        case Screen::workspace:
            return {ic::lock, ui::cyan, "SD workspace"};
        case Screen::history:
            return {ic::clock, ui::cyan, "History"};
        case Screen::contacts:
            return {ic::people, ui::cyan, "Workspace contacts"};
        case Screen::contact_edit:
            return {ic::person, ui::cyan, "Edit contact"};
        case Screen::sd_initialize:
            return {ic::alert, ui::coral, "Set up SD card"};
        case Screen::outbox:
            return {ic::send, ui::sky, "Queued outbox"};
        case Screen::countdown:
            return {ic::clock, ui::pink, "Countdown timer"};
        case Screen::workspace_remove:
            return {ic::cross, ui::coral, "Remove"};
        case Screen::draft_replace:
            return {ic::alert, ui::amber, "Replace draft"};
        case Screen::archive_shelf:
            return {ic::note, ui::cyan, "Archive"};
        case Screen::tx_results:
            return {ic::send, ui::sky, "Send results"};
        case Screen::home:
            break;
    }
    return {ic::tools, ui::amber, "Device tools"};
}

// The shell names logical actions; the legible tier names the Pager's own
// keys (native pager_base_map): Enter selects, ALT tapped goes back, CAPS
// opens Control Center, the wheel press selects, and ALT held with a second
// key is a chord for the actions with no key of their own (v0.1.221).
struct KeyWord {
    const char* logical;
    const char* physical;
    const char* verb;  // replaces a bare "review" value: "Discard: review"
};
inline constexpr KeyWord key_words[] = {
    {"Wheel/Select", "Wheel or Enter", nullptr},
    {"Select", "Enter", nullptr},
    {"Back", "ALT", nullptr},
    {"Confirm", "ALT+Enter", "confirm"},
    {"Discard", "ALT+X", "discard"},
    {"Dismiss", "ALT+D", "dismiss"},
    {"Resume", "ALT+R", "resume"},
    {"Save draft key", "ALT+S", "save draft"},
};
// Every phrase start (the row's, after " | " and after "; ") that names a
// logical key gets the physical one: "Confirm: cancel | Back: keep running"
// -> "ALT+Enter: cancel | ALT: keep running", "Confirm queues only; Back
// edits" -> "ALT+Enter queues only; ALT edits", and the compose shortcut
// "Save draft shortcut" -> "ALT+S: save" (it shares the hint row). " | " is kept.
inline void translate(const char* row, char* out, std::size_t size) noexcept {
    std::size_t n = 0;
    auto put = [&](const char* t, std::size_t len) noexcept {
        for (std::size_t i = 0; i < len && n + 1 < size; ++i)
            out[n++] = t[i];
    };
    bool start = true;
    for (const char* p = row; *p && n + 1 < size;) {
        if (start) {
            start = false;
            static constexpr char shortcut[] = "Save draft shortcut";
            const std::size_t sl = sizeof shortcut - 1;
            if (std::strncmp(p, shortcut, sl) == 0 &&
                (p[sl] == 0 || std::strncmp(p + sl, " | ", 3) == 0)) {
                put("ALT+S: save", 11);
                p += sl;
                continue;
            }
            bool done = false;
            for (const auto& k : key_words) {
                const std::size_t kl = std::strlen(k.logical);
                if (std::strncmp(p, k.logical, kl) != 0 ||
                    (p[kl] != ':' && p[kl] != ' ' && p[kl] != 0))
                    continue;
                put(k.physical, std::strlen(k.physical));
                p += kl;
                if (k.verb && std::strncmp(p, ": review", 8) == 0 &&
                    (p[8] == 0 || std::strncmp(p + 8, " | ", 3) == 0)) {
                    put(": ", 2);
                    put(k.verb, std::strlen(k.verb));
                    p += 8;
                }
                done = true;
                break;
            }
            if (done) continue;
        }
        if (std::strncmp(p, " | ", 3) == 0 || std::strncmp(p, "; ", 2) == 0) {
            const std::size_t sep = p[1] == '|' ? 3 : 2;
            put(p, sep);
            p += sep;
            start = true;
            continue;
        }
        out[n++] = *p++;
    }
    out[n] = 0;
}
// Physical key names a hint segment may start with (after translate()).
inline bool key_name(const char* s, std::size_t n) noexcept {
    static constexpr const char* keys[] = {
        "Wheel", "Enter", "ALT", "CAPS", "Wheel or Enter", "Space", "Y", "N", "R", "P", "B"};
    if (n > 4 && std::strncmp(s, "ALT+", 4) == 0) return true;
    for (const char* k : keys)
        if (std::strlen(k) == n && std::strncmp(k, s, n) == 0) return true;
    return false;
}
// "Wheel: duration | Enter: start" -> "Wheel: duration  Enter: start" when
// every segment starts with a key; false otherwise. Takes a translated row.
inline bool as_hint(const char* row, char* out, std::size_t size) noexcept {
    std::size_t n = 0, segments = 0;
    const char* p = row;
    while (*p) {
        const char* end = std::strstr(p, " | ");
        const std::size_t len = end ? static_cast<std::size_t>(end - p) : std::strlen(p);
        const char* colon = static_cast<const char*>(std::memchr(p, ':', len));
        if (!colon || colon[1] != ' ' || !key_name(p, static_cast<std::size_t>(colon - p)))
            return false;
        if (segments++ && n + 2 < size) {
            out[n++] = ' ';
            out[n++] = ' ';
        }
        for (std::size_t i = 0; i < len && n + 1 < size; ++i)
            out[n++] = p[i];
        p = end ? end + 3 : p + len;
    }
    out[n] = 0;
    return segments > 0;
}
// " | " -> " - ", and a trailing or bracketed ON/OFF value becomes a chip.
inline void decorate(const char* row, char* out, std::size_t size) noexcept {
    std::size_t n = 0;
    for (const char* p = row; *p && n + 8 < size;) {
        if (std::strncmp(p, " | ", 3) == 0) {
            out[n++] = ' ';
            out[n++] = '-';
            out[n++] = ' ';
            p += 3;
            continue;
        }
        const bool on = std::strncmp(p, ": ON", 4) == 0 && (p[4] == 0 || p[4] == ' ');
        const bool off = std::strncmp(p, ": OFF", 5) == 0 && (p[5] == 0 || p[5] == ' ');
        if (on || off) {
            out[n++] = ':';
            out[n++] = ' ';
            out[n++] = on ? ui::mk::ok : ui::mk::key;
            out[n++] = ' ';
            for (const char* w = on ? "ON" : "OFF"; *w && n + 3 < size; ++w)
                out[n++] = *w;
            out[n++] = ' ';
            out[n++] = ui::mk::end;
            p += on ? 4 : 5;
            continue;
        }
        out[n++] = *p++;
    }
    out[n] = 0;
}
// Compact-tier filler that only repeats what the legible title band or key
// hint already says; dropped so the useful rows fit.
inline bool filler(const char* row) noexcept {
    return std::strcmp(row, "Messaging + message alerts independent of display") == 0 ||
           std::strncmp(row, "Saver shortcut: toggle", 22) == 0;
}
inline constexpr std::size_t wrap_cols = ui::page_cols - 2;
inline std::size_t trimmed(const char* s) noexcept {
    std::size_t n = std::strlen(s);
    while (n && s[n - 1] == ' ')
        --n;
    return n;
}

// The states the compact row 1 carries that change what the device does:
// radio blocked, transmit hold, queued messages, mute or silent alerts and
// inbox overflow. Nothing when all is ordinary.
inline void state_chips(const Shell& shell, const Controller& controls, char* out,
                        std::size_t size) noexcept {
    const auto st = shell.status();
    const auto& prefs = controls.settings().value();
    std::size_t n = 0;
    out[0] = 0;
    auto chip = [&](char kind, const char* text) noexcept {
        const int w =
            std::snprintf(out + n, size - n, "%s%c %s %c", n ? " " : "", kind, text, ui::mk::end);
        if (w > 0 && static_cast<std::size_t>(w) < size - n)
            n += static_cast<std::size_t>(w);
        else
            out[n] = 0;
    };
    if (st.release_pending) chip(ui::mk::danger, "RADIO BLOCKED");
    if (st.tx_held) chip(ui::mk::danger, "TX HOLD");
    if (st.meshtastic_pending || st.meshcore_pending) {
        char q[24];
        std::snprintf(q, sizeof q, "QUEUE MT %zu MC %zu", st.meshtastic_pending,
                      st.meshcore_pending);
        chip(ui::mk::info, q);
    }
    if (prefs.mute)
        chip(ui::mk::warn, "MUTE");
    else if (!controls.energy().message_sound)
        chip(ui::mk::warn, "VOL 0");
    if (st.inbox_rejected) chip(ui::mk::danger, "INBOX FULL");
}

}  // namespace shell_page

// Builds the shown shell screen as a legible page; false when nothing should
// be drawn this way (blank screen).
inline bool legible_shell(const Frame& frame, const Shell& shell, const Controller& controls,
                          ui::Page& p) noexcept {
    if (frame.blank) return false;
    using namespace shell_page;
    const auto screen = shell.status().screen;
    const bool overlay = controls.overlay() != Overlay::none;
    Look lk = look(screen);
    if (overlay) lk = {ui::ic::gear, ui::amber, "Review"};
    p.clear();
    p.tone = lk.tone;
    // Title: the first part of row 2, the rest of row 2 as a muted line.
    char row2[Frame::cols + 1]{};
    std::memcpy(row2, frame.lines[2].data(), trimmed(frame.lines[2].data()));
    char title[ui::line_bytes + 1];
    const char* bar = std::strstr(row2, " | ");
    std::size_t first = 3;
    if (row2[0] && !frame.focused[2]) {
        const std::size_t len = bar ? static_cast<std::size_t>(bar - row2) : std::strlen(row2);
        std::snprintf(title, sizeof title, "%c %.*s", lk.icon, static_cast<int>(len), row2);
        if (bar) {
            char rest[ui::line_bytes + 1], shown[ui::line_bytes + 1];
            translate(bar + 3, rest, sizeof rest);
            if (rest[0] >= 'a' && rest[0] <= 'z') rest[0] = static_cast<char>(rest[0] - 'a' + 'A');
            decorate(rest, shown, sizeof shown);
            ui::para(p, ui::Role::muted, shown);
        }
    } else {
        std::snprintf(title, sizeof title, "%c %s", lk.icon, lk.name);
        first = 2;
    }
    p.title.set(ui::Role::title, title);
    char chips[ui::line_bytes + 1];
    state_chips(shell, controls, chips, sizeof chips);
    if (chips[0]) p.add(ui::Role::text, chips);
    // Body rows; the last key row becomes the page's key hint.
    char hint[ui::line_bytes + 1] = "";
    bool soft_gap = false;
    for (std::size_t r = first; r < Frame::rows; ++r) {
        char raw[Frame::cols + 1]{};
        std::memcpy(raw, frame.lines[r].data(), trimmed(frame.lines[r].data()));
        if (filler(raw)) continue;
        char row[ui::line_bytes + 1];
        translate(raw, row, sizeof row);
        if (!row[0]) {
            if (!soft_gap && p.size) p.gap();
            soft_gap = true;
            continue;
        }
        soft_gap = false;
        char keys[ui::line_bytes + 1];
        if (!frame.focused[r] && as_hint(row, keys, sizeof keys)) {
            if (hint[0]) p.add(ui::Role::hint, hint);  // an earlier key row stays in the body
            std::snprintf(hint, sizeof hint, "%s", keys);
            continue;
        }
        char shown[ui::line_bytes + 1];
        if (frame.focused[r]) {
            char marked[ui::line_bytes + 3];
            std::snprintf(marked, sizeof marked, "%s%s", row[0] == '>' ? "" : "> ", row);
            decorate(marked, shown, sizeof shown);
            const auto at = p.add(ui::Role::focus, shown);
            p.anchor = at;
            continue;
        }
        decorate(row, shown, sizeof shown);
        // The last column carries the scroll cue: rows keep one blank column
        // before it and longer ones wrap at word boundaries (without chips).
        if (ui::visible(shown) <= wrap_cols)
            p.add(ui::Role::text, shown);
        else {
            char words[ui::line_bytes + 1];
            ui::plain(shown, words, sizeof words);
            ui::para(p, ui::Role::text, words, wrap_cols);
        }
    }
    const char* fallback =
        p.anchor != ui::Page::none ? "Wheel: move  Enter: open  ALT: back" : "ALT: back";
    p.hint.set(ui::Role::hint, hint[0] ? hint : fallback);
    return true;
}

}  // namespace meshable::pager_app
