#pragma once
// What a tracker says by itself (v0.1.265), in words: a line for its conversation
// and, when somebody needs help, a page of its own over whatever was on the screen.
#include "tracker_pages.hpp"

namespace meshable::contacts {

// As a message from it. Its place goes behind the words, so that it can be opened on
// a map everywhere.
inline void news_words(const tracker::News& n, bool miles, char* out, std::size_t size) noexcept {
    using tracker::What;
    char heat[16];
    switch (n.what) {
        case What::help:
            return fit(out, size, "HELP! Its button was pressed five times.");
        case What::here:
            return fit(out, size, "All is well. I am here.");
        case What::moved:
            return fit(out, size, "Somebody is moving me.");
        case What::left:
            return fit(out, size, "I have left my circle.");
        case What::back:
            return fit(out, size, "I am back in my circle.");
        case What::low:
            return fit(out, size, "My battery is low: %u%%.", static_cast<unsigned>(n.value));
        case What::hot:
            TrackerPages::heat_words(n.value, miles, heat, sizeof heat);
            return fit(out, size, "It is hot here: %s.", heat);
        case What::off:
            return fit(out, size,
                       n.value ? "My battery is empty. This was my last word."
                               : "I am being switched off.");
        case What::found:
            return fit(out, size, "Somebody has found me and pressed my button.");
    }
    fit(out, size, "I have news that this version does not know.");
}
constexpr bool urgent(tracker::What w) noexcept {
    return w == tracker::What::help || w == tracker::What::moved || w == tracker::What::left ||
           w == tracker::What::hot;
}

// Somebody needs help: until a key is pressed, for five minutes, it rings.
class HelpCall : protected AppLook {
public:
    static constexpr std::uint64_t ring_ms = 6000, rings_for_ms = 5ull * 60 * 1000;
    DeviceId who{};
    std::uint32_t number{};
    std::uint64_t since{}, next{};
    bool mine{};  // this device itself is looked for (v0.1.268)
    bool on() const noexcept { return number != 0; }
    bool rings_here(std::uint64_t now) const noexcept {
        return on() && mine && now - since <= rings_for_ms;
    }
    void begin(const DeviceId& from, std::uint32_t n, std::uint64_t now) noexcept {
        who = from;
        number = n;
        mine = false;
        since = now;
        next = now + ring_ms;
    }
    bool rings(std::uint64_t now) noexcept {
        if (!on() || now < next || now - since > rings_for_ms) return false;
        next = now + ring_ms;
        return true;
    }
    void draw(ui::Page& p, const char* name, const char* where, std::uint64_t now,
              const KeyLabels& keys) const noexcept {
        char t[48];
        p.tone = ui::coral;
        if (mine) {
            title(p, ui::ic::bell, "Here I am");
            p.gap();
            ui::addf(p, Role::strong, "%s looks for this device", name);
            p.gap();
            fit(t, sizeof t, "%s: found", keys.select);
            hint(p, t);
            return;
        }
        title(p, ui::ic::bell, "Help is needed");
        p.gap();
        ui::addf(p, Role::strong, "%s calls for help", name);
        ago_words(now - since, t, sizeof t);
        ui::addf(p, Role::text, "%s", t);
        p.gap();
        p.add(Role::text, *where ? where : "Its place is not known yet.");
        p.gap();
        ui::para(p, Role::muted, "It hears a tune when you say that you have seen it.", 38);
        fit(t, sizeof t, "%s: I have seen it", keys.select);
        hint(p, t);
    }
};

}  // namespace meshable::contacts
