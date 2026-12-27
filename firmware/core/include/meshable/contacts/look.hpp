#pragma once
// The app's visual language (v0.1.240, split out of app.hpp): section hues,
// title bands, chips, avatars, rows and menus, chat bubbles and the words for
// failures and matches. Pure drawing helpers with no app state; App inherits
// them privately, so its views call them unqualified as before.
#include "chat.hpp"
#include "link.hpp"
#include "radio_settings.hpp"
#include "../ui/page.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace meshable::contacts {

class AppLook {
protected:
    using Role = ui::Role;

    static void mhz(std::uint32_t khz, char* out, std::size_t size) noexcept {
        auto frac = khz % 1000;
        if (!frac) {
            fit(out, size, "%u", static_cast<unsigned>(khz / 1000));
            return;
        }
        unsigned digits = 3;
        while (frac % 10 == 0) {
            frac /= 10;
            --digits;
        }
        fit(out, size, "%u.%0*u", static_cast<unsigned>(khz / 1000), static_cast<int>(digits),
            static_cast<unsigned>(frac));
    }

    static void hint(ui::Page& p, const char* text) noexcept { p.hint.set(Role::hint, text); }

    // Section hues: each part of the app keeps one colour for its title band,
    // focus and emphasis, so people learn where they are at a glance.
    static constexpr std::uint8_t tone_home = ui::mint, tone_pair = ui::sky,
                                  tone_network = ui::violet, tone_tag = ui::pink,
                                  tone_settings = ui::amber, tone_setup = ui::cyan,
                                  tone_danger = ui::coral;

    // Title band: icon, a space, then the words.
    static void title(ui::Page& p, char icon, const char* text) noexcept {
        char t[ui::line_bytes + 1];
        fit(t, sizeof t, "%c %s", icon, text);
        p.title.set(Role::title, t);
    }

    // " [icon ]WORDS " in a coloured chip; `kind` is a ui::mk chip code.
    static std::size_t chip(char* out, std::size_t size, char kind, char icon,
                            const char* words) noexcept {
        if (icon)
            fit(out, size, "%c %c %s %c", kind, icon, words, ui::mk::end);
        else
            fit(out, size, "%c %s %c", kind, words, ui::mk::end);
        return std::strlen(out);
    }

    // Two-letter initials in the person's own colour.
    static void avatar(char* out, std::size_t size, const char* name) noexcept {
        char two[3];
        ui::initials(name, two);
        fit(out, size, "%c%-2s%c", ui::mk::avatar(ui::hue_of(name)), two, ui::mk::end);
    }

    // An icon drawn in one hue, then back to the row's colour.
    static void tinted(char* out, std::size_t size, std::uint8_t hue, char icon) noexcept {
        fit(out, size, "%c%c%c", ui::mk::ink(hue), icon, ui::mk::end);
    }

    // A notice as amber text, wrapped to as many rows as it needs.
    static void warn_lines(ui::Page& p, const char* text) noexcept {
        ui::para(p, Role::warn, text);
    }

    // The same just above the key hint, where it is seen whatever the page
    // shows (v0.1.248: below a list it was out of sight on the Pager).
    static void notice_lines(ui::Page& p, const char* text) noexcept {
        ui::wrap(text, ui::page_cols, [&](const char* line) {
            p.add_footer(Role::warn, line);
            return true;
        });
    }

    // Count badge for unread messages ("3 new"), right-aligned by the caller.
    static void unread_chip(char* out, std::size_t size, std::size_t n) noexcept {
        if (!n) {
            if (size) out[0] = 0;
            return;
        }
        char words[12];
        fit(words, sizeof words, "%u new", static_cast<unsigned>(n > 99 ? 99 : n));
        chip(out, size, ui::mk::danger, 0, words);
    }

    // One list row: focus mark, then `left`, with `right` at the far edge.
    static std::size_t row(ui::Page& p, bool focus, const char* left, const char* right) noexcept {
        char text[ui::line_bytes + 1], edge[32];
        fit(text, sizeof text, "%c %s", focus ? '>' : ' ', left);
        fit(edge, sizeof edge, "%s%s", right ? right : "",
            right && *right ? " " : "");  // one column clear of the edge
        ui::Line l{};
        ui::spread(l, focus ? Role::focus : Role::text, text, edge);
        return p.add(l.role, l.text.data());
    }

    // A menu row with a coloured icon, and its value at the far edge if any.
    static std::size_t menu(ui::Page& p, bool focus, std::uint8_t hue, char icon, const char* words,
                            const char* value = nullptr) noexcept {
        char left[ui::line_bytes + 1], ic[4], right[24];
        fit(right, sizeof right, "%s ", value ? value : "");  // clear of the scroll mark
        tinted(ic, sizeof ic, hue, icon);
        fit(left, sizeof left, "%s %s", ic, words);
        return row(p, focus, left, value ? right : nullptr);
    }

    static const char* failure_text(Failure f) noexcept {
        switch (f) {
            case Failure::out_of_range:
                return "the device was out of range";
            case Failure::rejected:
                return "the code was not confirmed";
            case Failure::timeout:
                return "it took too long";
            case Failure::link_lost:
                return "the connection dropped";
            case Failure::security:
                return "the secure link failed";
            case Failure::busy:
                return "Bluetooth was busy";
            case Failure::invalid:
                return "the other device sent bad data";
            case Failure::too_long:  // messages only
            case Failure::none:
                break;
        }
        return "Bluetooth is not available";
    }

    static const char* match_text(Match m) noexcept {
        switch (m) {
            case Match::same:
                return "same settings";
            case Match::heard:
                return "working";
            case Match::unset:
                return "not set on either";
            case Match::different:
                return "! settings differ";
            case Match::they_unset:
                return "! they have not set it";
            case Match::we_unset:
                return "! you have not set it";
            case Match::unsupported:
                return "! theirs not understood";
        }
        return "";
    }

    // Delivery state beside my last bubble row: an icon, plus words when it
    // needs attention ("waiting", "not sent"). A link before the mark: another
    // device passed it on, and nobody has confirmed it (yet).
    static void status_mark(const Entry& e, char* out, std::size_t size) noexcept {
        const char hop[] = {e.passed_on ? ui::ic::link : '\0', '\0'};
        switch (e.status) {
            case Status::sent:
                fit(out, size, " %c%s%c%c", ui::mk::ink_muted, hop, ui::ic::check, ui::mk::end);
                return;
            case Status::delivered:  // green: only the contact can have confirmed it
                fit(out, size, " %c%c%c", e.proven ? ui::mk::ink_ok : ui::mk::ink_muted,
                    ui::ic::checks, ui::mk::end);
                return;
            case Status::sending:
                fit(out, size, " %c%s%c%c", ui::mk::ink_muted, hop, ui::ic::clock, ui::mk::end);
                return;
            case Status::waiting:
                fit(out, size, " %c%c waiting%c", ui::mk::ink(ui::amber), ui::ic::clock,
                    ui::mk::end);
                return;
            case Status::failed:
                fit(out, size, " %c%c not sent%c", ui::mk::ink_danger, ui::ic::alert, ui::mk::end);
                return;
            case Status::received:
                break;
        }
        if (size) out[0] = 0;
    }

    // One message as a chat bubble: mine on the right in the section tint,
    // theirs on the left. Words wrap at 28 columns; the bubble is a rectangle
    // as wide as its longest row. Channel messages keep "Name:" in that
    // sender's colour. `when` stands beside the last row, where there is room.
    static constexpr std::size_t bubble_cols = 27, bubble_rows = 8;

    struct Wrapped {
        std::array<std::array<char, ui::line_bytes + 1>, bubble_rows + 1> rows{};
        std::size_t count{};
        bool day{};  // the first row names the day
    };

    static void wrap(const Entry& e, const char* t, const char* when, bool channel,
                     Wrapped& out) noexcept {
        char lines[bubble_rows][bubble_cols + 1]{};
        std::size_t nl = 0, widest = 0;
        while (*t && nl < bubble_rows) {
            while (*t == ' ')
                ++t;
            if (!*t) break;
            const std::size_t len = std::strlen(t);
            std::size_t take = len;
            if (len > bubble_cols) {
                take = bubble_cols;
                while (take > 0 && t[take] != ' ')
                    --take;
                if (take == 0) take = bubble_cols;
            }
            std::memcpy(lines[nl], t, take);
            lines[nl][take] = 0;
            widest = take > widest ? take : widest;
            ++nl;
            t += take;
        }
        if (!nl) nl = 1;
        const bool mine = e.direction == Direction::outgoing;
        char mark[24];
        status_mark(e, mark, sizeof mark);
        const std::size_t mark_cols = ui::visible(mark);
        // Sender prefix in channel messages ("Alex: ..."): coloured on the first row.
        std::size_t prefix = 0;
        if (channel && !mine)
            if (const char* colon = std::strstr(lines[0], ": "))
                prefix = static_cast<std::size_t>(colon - lines[0]) + 1;
        for (std::size_t k = 0; k < nl; ++k) {
            const char code = mine ? ui::mk::out : ui::mk::in;
            char body[ui::line_bytes + 1]{};
            std::size_t b = 0;
            body[b++] = code;
            if (k == 0) body[b++] = code;  // first row of the message
            body[b++] = ' ';
            const std::size_t len = std::strlen(lines[k]);
            for (std::size_t i = 0; i < len; ++i) {
                if (k == 0 && prefix && i == 0) {
                    char sender[bubble_cols + 1]{};
                    std::memcpy(sender, lines[0], prefix - 1);
                    body[b++] = ui::mk::ink(ui::hue_of(sender));
                }
                body[b++] = lines[k][i];
                if (k == 0 && prefix && i + 1 == prefix) body[b++] = ui::mk::ink_text;
            }
            for (std::size_t i = len; i < widest; ++i)
                body[b++] = ' ';
            body[b++] = ' ';
            body[b++] = ui::mk::end;
            if (k + 1 == nl) body[b++] = ui::mk::end;  // last row of the message
            auto& row = out.rows[out.count];
            char beside[24]{};
            const bool last = k + 1 == nl;
            if (last && *when)
                fit(beside, sizeof beside, "%c%s%c", ui::mk::ink_muted, when, ui::mk::end);
            const std::size_t beside_cols = ui::visible(beside);
            if (mine) {
                // Right-aligned: the delivery mark sits beside the last row,
                // the time on its other side.
                const std::size_t width = widest + 2 + mark_cols + 1,
                                  pad = width < ui::page_cols ? ui::page_cols - width : 0;
                std::size_t cols = beside_cols;
                if (pad < cols + 1)  // "10:04 AM" is still something as "10:04"
                    if (const char* colon = std::strchr(when, ':'); last && colon) {
                        fit(beside, sizeof beside, "%c%.*s%c", ui::mk::ink_muted,
                            static_cast<int>(colon - when) + 3, when, ui::mk::end);
                        cols = ui::visible(beside);
                    }
                const bool room = cols && pad >= cols + 1;
                fit(row.data(), row.size(), "%*s%s%s%s%s",
                    static_cast<int>(room ? pad - cols - 1 : pad), "", room ? beside : "",
                    room ? " " : "", body, last ? mark : "");
            } else {
                fit(row.data(), row.size(), "%s%s%s", body, *beside ? " " : "", beside);
            }
            ++out.count;
            if (out.count == out.rows.size()) return;
        }
    }
};

}  // namespace meshable::contacts
