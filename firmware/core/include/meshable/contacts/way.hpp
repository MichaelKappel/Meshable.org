#pragma once
// "The way to ..." (v0.1.250): which devices a message travels over and how
// well each heard the one before. Pure drawing, like look.hpp; the app says
// who the devices are.
#include "look.hpp"
#include "../mesh/route.hpp"

namespace meshable::contacts {

class WayLook : protected AppLook {
protected:
    // How much better than the weakest signal this spreading factor can read:
    // 2.5 dB per step, from -7.5 dB at SF7 to -20 dB at SF12.
    enum class Signal : std::uint8_t { unknown, weak, fair, good };
    static Signal signal(std::int8_t quarter_db, unsigned spreading) noexcept {
        if (quarter_db == mesh::meshtastic::signal_unknown) return Signal::unknown;
        const int spare = quarter_db + 10 * (static_cast<int>(spreading) - 4);
        return spare >= 40 ? Signal::good : spare >= 16 ? Signal::fair : Signal::weak;
    }
    // One stop: a chip, its name, and how well it heard the one above it.
    static void stop(ui::Page& p, const char* face, const char* name, std::int8_t quarter_db,
                     unsigned spreading) noexcept {
        char left[ui::line_bytes + 1], edge[24];
        fit(left, sizeof left, "%s %s", face, name);
        const auto s = signal(quarter_db, spreading);
        if (s == Signal::unknown)
            fit(edge, sizeof edge, "%c? ", ui::mk::ink_muted);  // clear of the scroll mark
        else
            fit(edge, sizeof edge, "%c%s %d dB ",
                ui::mk::ink(s == Signal::good   ? ui::mint
                            : s == Signal::fair ? ui::amber
                                                : ui::coral),
                s == Signal::good   ? "good"
                : s == Signal::fair ? "fair"
                                    : "weak",
                quarter_db / 4);
        row(p, false, left, edge);
    }
    // "There: over 2 devices" / "Back: directly"
    static void heading(ui::Page& p, const char* word, unsigned nodes) noexcept {
        if (nodes)
            ui::addf(p, Role::strong, "%s: over %u device%s", word, nodes, nodes == 1 ? "" : "s");
        else
            ui::addf(p, Role::strong, "%s: directly", word);
    }
    static void unknown_face(char* out, std::size_t size) noexcept {
        fit(out, size, "%c??%c", ui::mk::key, ui::mk::end);
    }
    // The one thing to choose on a page that is otherwise read.
    static void only_choice(ui::Page& p, std::uint8_t hue, char icon, const char* words) noexcept {
        char ic[4], left[ui::line_bytes + 1];
        tinted(ic, sizeof ic, hue, icon);
        fit(left, sizeof left, "> %s %s", ic, words);
        p.add_footer(Role::focus, left);
    }
};

}  // namespace meshable::contacts
