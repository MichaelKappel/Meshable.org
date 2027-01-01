#pragma once
// How a tracker is doing, over the cable (v0.1.265): the lines that a Pager writes
// about itself, too (check/report.hpp), so that the website shows both the same way.
// They say nothing of who its owners are or where it is.
#include "tracker.hpp"

namespace meshable::tracker {

// What only the board knows.
struct Facts {
    int battery_mv{}, warmth{-100};
    bool charging{}, motion{}, gps_on{}, store{}, bluetooth{};
    std::uint32_t gps_lines{}, stack_left{}, memory_left{};
    unsigned bad_starts{};
    const char* started{""};
    bool gave_up{};  // the program ended itself, or was ended, instead of a person
};
inline constexpr const char* check_request = "MESHABLE-CHECK 1";

// Calls `say(line)` for each line, without "Check: ".
template <class Say>
void check(const Tracker& t, const Facts& f, const char* version, std::uint32_t percent,
           std::uint64_t now, Say&& say) noexcept {
    char line[120];
    unsigned works = 0, look = 0, fails = 0, untried = 0;
    const auto part = [&](unsigned& count, const char* what, const char* word, const char* format,
                          auto... more) noexcept {
        ++count;
        const int n = std::snprintf(line, sizeof line, "%s %s: ", what, word);
        (void)std::snprintf(line + n, sizeof line - static_cast<unsigned>(n), format, more...);
        say(line);
    };
    const auto s = [](std::uint64_t ms) noexcept { return static_cast<unsigned long>(ms / 1000); };
    (void)std::snprintf(line, sizeof line, "Meshable %s on a SenseCAP T1000-E, running for %lu s",
                        version, s(now));
    say(line);

    if (f.bad_starts)
        part(look, "start", "look", "%s, after %u starts that ended early", f.started,
             f.bad_starts);
    else if (f.gave_up)
        part(look, "start", "look", "again, by itself (%s)", f.started);
    else
        part(works, "start", "works", "%s", f.started);
    if (percent > 100)
        part(fails, "battery", "fails", "%s", "cannot be measured");
    else
        part(percent < 20 && !f.charging ? look : works, "battery",
             percent < 20 && !f.charging ? "look" : "works", "%lu%%, %d mV%s",
             static_cast<unsigned long>(percent), f.battery_mv, f.charging ? ", charging" : "");
    if (f.store)
        part(works, "storage", "works", "%u of %u owners", static_cast<unsigned>(t.owners()),
             static_cast<unsigned>(Tracker::owners_max));
    else
        part(fails, "storage", "fails", "%s", "its records cannot be read");
    if (f.bluetooth)
        part(works, "bluetooth", "works", "%s", t.pairing(now) ? "open for pairing" : "on");
    else
        part(fails, "bluetooth", "fails", "%s", "it does not start");
    if (t.radio_on())
        part(works, "radio", "works", "on, %s", t.profile().meshcore ? "MeshCore" : "Meshtastic");
    else if (!t.owners())
        part(untried, "radio", "untried", "%s", "it starts once the tracker is paired");
    else if (t.dozing())
        part(works, "radio", "works", "%s", "resting between two words");
    else if (t.radio_failed())
        part(fails, "radio", "fails", "%s", "the chip does not start");
    else
        part(look, "radio", "look", "%s", "no region is set");
    // On a table indoors it is on, and hears nothing.
    if (!f.gps_on)
        part(untried, "gps", "untried", "%s", "resting");
    else if (!f.gps_lines)
        part(now > 30000 ? fails : untried, "gps", now > 30000 ? "fails" : "untried", "%s",
             "no word from the receiver");
    else if (t.known(now))
        part(works, "gps", "works", "it knows its place, %u satellites", t.satellites());
    else
        part(untried, "gps", "untried", "%s", "it answers and looks for satellites; go outside");
    part(f.motion ? works : fails, "motion", f.motion ? "works" : "fails", "%s",
         f.motion ? "it feels movement" : "no answer; the satellites stay on all the time");
    if (f.warmth > -100)
        part(works, "warmth", "works", "%d C, %d F", f.warmth, f.warmth * 9 / 5 + 32);
    else
        part(look, "warmth", "look", "%s", "no sensible value");
    part(works, "routes", "works", "%lu places kept", static_cast<unsigned long>(t.log().size()));
    part(f.memory_left < 8000 || f.stack_left < 1500 ? look : works, "memory",
         f.memory_left < 8000 || f.stack_left < 1500 ? "look" : "works",
         "%lu bytes free at the least, stack %lu", static_cast<unsigned long>(f.memory_left),
         static_cast<unsigned long>(f.stack_left));
    (void)std::snprintf(line, sizeof line, "end, %u work, %u to look at, %u fail, %u not tried",
                        works, look, fails, untried);
    say(line);
}

}  // namespace meshable::tracker
