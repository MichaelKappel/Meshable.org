#pragma once
// "Check this device" (v0.1.254): what works, part by part, and a walk through
// what only a person can tell: is the chime heard, do the keys light up, does
// every key give the sign printed on it. A class of its own beside App, like
// the pages about the time: App hands it the keys while its view is open, does
// what it wishes for and tells it what came of it.
#include "keys.hpp"
#include "look.hpp"
#include "nfc.hpp"
#include "../check/report.hpp"
#include <initializer_list>

namespace meshable::contacts {

class CheckPages : private AppLook {
public:
    using Part = checks::Part;
    using Result = checks::Result;
    using Report = checks::Report;
    // What the pages need done; take() reports each once.
    enum class Wish : std::uint8_t {
        chime,
        shake,
        read_tag,
        stop_tag,
        ask,  // peer() is to answer over LoRa
        tell  // the walk is over: the report can go out
    };
    // Contacts LoRa can reach, by name; none while it is not running.
    static constexpr std::size_t peers_max = 8;
    struct Peers {
        std::array<const char*, peers_max> name{};
        std::size_t size{};
    };
    static constexpr std::uint64_t tag_ms = 60000;
    static constexpr const char* sentence = "Hi 12?!";

    void open(const Report& report) noexcept {
        leave();
        cursor_ = 0;
        finished_ = false;
        arrange(report);
    }
    // Out of sight: whatever still runs ends.
    void leave() noexcept {
        if (page_ == Page::step) stop_step();
        page_ = Page::overview;
    }
    bool take(Wish w) noexcept {
        const auto bit = static_cast<std::uint8_t>(1u << static_cast<unsigned>(w));
        const bool on = wishes_ & bit;
        wishes_ = static_cast<std::uint8_t>(wishes_ & ~bit);
        return on;
    }
    std::size_t peer() const noexcept { return peer_; }
    // This part is being tried with the user right now.
    bool trying(Part part) const noexcept { return page_ == Page::step && steps_[at_] == part; }
    bool typing() const noexcept { return trying(Part::keys); }
    bool rolling() const noexcept { return trying(Part::roller); }

    // Moving in a list is the app's: it also scrolls what stands below.
    std::size_t rows(const Peers& peers) const noexcept {
        if (page_ == Page::overview) return 1 + listed_;
        if (page_ == Page::part) return 1;
        switch (steps_[at_]) {
            case Part::sound:
            case Part::vibration:
                return 3;
            case Part::light:
            case Part::tags:
                return 2;
            case Part::radio:
                return asking_ ? 0 : peers.size + 1;
            default:
                return 0;
        }
    }
    std::size_t& cursor() noexcept { return page_ == Page::step ? choice_ : cursor_; }

    // Any key while rolling(), else a key other than up and down. False: the
    // pages are left.
    bool input(Key key, char c, Report& report, const Peers& peers, std::uint64_t now) noexcept {
        now_ = now;
        switch (page_) {
            case Page::overview:
                finished_ = finished_ && key != Key::select;
                if (key == Key::back) return false;
                if (key == Key::select) choose(report, peers);
                break;
            case Page::part:
                if (key == Key::back) page_ = Page::overview;
                if (key == Key::select && can_try(part_, report, peers)) {
                    steps_[0] = part_;
                    count_ = 1;
                    enter(0);
                }
                break;
            case Page::step:
                step_input(key, c, report, peers);
                break;
        }
        return true;
    }
    // A tap while the touch screen is tried, in pixels from the target's middle.
    void touched(int x, int y, Report& report) noexcept {
        if (!trying(Part::touch)) return;
        const auto far = [](int v, int most) { return v > most || v < -most; };
        if (far(x, 64) || far(y, 12)) {
            miss_x_ = x;
            miss_y_ = y;
            if (++misses_ >= 4) end_touch(report);
        } else if (++hits_ == targets) {
            end_touch(report);
        }
    }
    void tag(Nfc::Result r, Report& report) noexcept {
        if (!trying(Part::tags) || r == Nfc::Result::pending) return;
        if (r == Nfc::Result::unavailable) return next(report, Result::fails, "no answer");
        if (r != Nfc::Result::failed) return next(report, Result::works, "a tag was read");
        // It answered and was gone again, or is of a kind this does not read.
        if (++tag_tries_ < 3) return wish(Wish::read_tag);
        next(report, Result::look, "a tag answered, but was not read");
    }
    // What came of Wish::ask. The signal in quarter dB, if the answer had one.
    void answered(bool reached, const std::int8_t* signal, Report& report) noexcept {
        if (!trying(Part::radio) || !asking_) return;
        char text[40];
        if (!reached) return next(report, Result::look, "a contact did not answer");
        if (signal)
            fit(text, sizeof text, "a contact answered, heard at %d dB", *signal / 4);
        else
            fit(text, sizeof text, "a contact answered");
        next(report, Result::works, text);
    }
    // Every loop.
    void service(std::uint64_t now) noexcept {
        now_ = now;
        // The reader takes power; nobody holds a tag there for a minute.
        if (trying(Part::tags) && !tag_off_ && now - since_ >= tag_ms) {
            tag_off_ = true;
            wish(Wish::stop_tag);
        }
    }

    void draw(ui::Page& p, const Report& report, const Peers& peers,
              const KeyLabels& keys) const noexcept {
        p.tone = tone_settings;
        switch (page_) {
            case Page::overview:
                return draw_overview(p, report, keys);
            case Page::part:
                return draw_part(p, report, peers, keys);
            case Page::step:
                return draw_step(p, peers, keys);
        }
    }
    // Where the target of the touch check stands: the middle of its words, in
    // columns. Its row is the focused one.
    std::size_t target_column() const noexcept { return target_at[hits_ % targets] + 6; }

private:
    enum class Page : std::uint8_t { overview, part, step };
    // In the order of the walk: what needs only a look first.
    static constexpr Part order[] = {Part::sound, Part::vibration, Part::light, Part::roller,
                                     Part::keys,  Part::touch,     Part::tags,  Part::radio};
    static constexpr std::size_t steps_max = sizeof order / sizeof order[0], targets = 3;
    static constexpr std::uint8_t target_at[targets] = {2, 26, 14}, target_row[targets] = {3, 9, 6};
    static constexpr std::uint8_t up = 1, down = 2, press = 4;

    void wish(Wish w) noexcept {
        wishes_ = static_cast<std::uint8_t>(wishes_ | 1u << static_cast<unsigned>(w));
    }
    // What does not work comes first: the Pager shows few rows at a time. The
    // order stays while the list is open, so that no row moves under a finger.
    void arrange(const Report& report) noexcept {
        listed_ = 0;
        for (const auto r :
             {Result::fails, Result::look, Result::untried, Result::works, Result::off})
            for (std::size_t i = 0; i < checks::part_count; ++i)
                if (report.result(static_cast<Part>(i)) == r)
                    list_[listed_++] = static_cast<Part>(i);
    }
    static bool can_try(Part part, const Report& report, const Peers& peers) noexcept {
        if (!report.has(part)) return false;
        if (part == Part::radio) return peers.size;
        for (const auto p : order)
            if (p == part) return true;
        return false;
    }
    void choose(const Report& report, const Peers& peers) noexcept {
        if (cursor_) {
            part_ = list_[(cursor_ - 1) % list_.size()];
            page_ = Page::part;
            return;
        }
        count_ = 0;
        for (const auto p : order)
            if (can_try(p, report, peers)) steps_[count_++] = p;
        if (count_) enter(0);
    }
    void enter(std::size_t step) noexcept {
        page_ = Page::step;
        at_ = step;
        choice_ = typed_ = 0;
        wrong_ = hits_ = misses_ = tag_tries_ = seen_ = 0;
        got_ = 0;
        asking_ = tag_off_ = false;
        since_ = now_;
        if (steps_[at_] == Part::sound) wish(Wish::chime);
        if (steps_[at_] == Part::vibration) wish(Wish::shake);
        if (steps_[at_] == Part::tags) wish(Wish::read_tag);
    }
    void stop_step() noexcept {
        if (steps_[at_] == Part::tags) {
            (void)take(Wish::read_tag);
            wish(Wish::stop_tag);
        }
        (void)take(Wish::ask);
        asking_ = false;
    }
    // Notes the result and goes on, or back to the overview after the last.
    void next(Report& report, Result r, const char* detail) noexcept {
        report.tried(steps_[at_], r, detail);
        stop_step();
        if (at_ + 1 < count_) return enter(at_ + 1);
        page_ = count_ == 1 ? Page::part : Page::overview;
        if (count_ > 1) cursor_ = 0;
        if (count_ > 1) arrange(report);
        finished_ = true;
        wish(Wish::tell);
    }

    void step_input(Key key, char c, Report& report, const Peers& peers) noexcept {
        const auto part = steps_[at_];
        if (part == Part::roller) return roll(key, report);
        if (part == Part::touch) {
            if (key == Key::back || key == Key::select) end_touch(report);
            return;
        }
        if (key == Key::back) return leave();
        if (part == Part::keys) return type(key, c, report);
        if (key != Key::select) return;
        switch (part) {
            case Part::sound:
                if (choice_ == 2) return wish(Wish::chime);
                return next(report, choice_ ? Result::fails : Result::works,
                            choice_ ? "not heard" : "heard");
            case Part::vibration:
                if (choice_ == 2) return wish(Wish::shake);
                return next(report, choice_ ? Result::fails : Result::works,
                            choice_ ? "not felt" : "felt");
            case Part::light:
                return next(report, choice_ ? Result::fails : Result::works,
                            choice_ ? "the keys stay dark" : "the keys blinked");
            case Part::tags:
                return choice_ ? next(report, Result::fails, "a tag was held and not found")
                               : next(report, Result::untried, "no tag at hand");
            default:
                if (asking_) return;
                if (choice_ >= peers.size) return next(report, Result::untried, "nobody near");
                peer_ = choice_;
                asking_ = true;
                since_ = now_;
                wish(Wish::ask);
        }
    }
    void roll(Key key, Report& report) noexcept {
        if (key == Key::up) seen_ |= up;
        if (key == Key::down) seen_ |= down;
        if (key == Key::select) seen_ |= press;
        if (seen_ == (up | down | press))
            return next(report, Result::works, "up, down and press came");
        if (key != Key::back) return;
        char text[40];
        fit(text, sizeof text, "missing:%s%s%s", seen_ & up ? "" : " up",
            seen_ & down ? "" : " down", seen_ & press ? "" : " press");
        next(report, Result::fails, text);
    }
    void type(Key key, char c, Report& report) noexcept {
        char text[40];
        if (key == Key::character && c == sentence[typed_]) {
            if (sentence[++typed_]) return;
            if (wrong_)
                fit(text, sizeof text, "all came, after %u others", static_cast<unsigned>(wrong_));
            else
                fit(text, sizeof text, "every sign came right");
            next(report, Result::works, text);
        } else if (key == Key::character) {
            got_ = c;
            if (wrong_ < 99) ++wrong_;
        } else if (key == Key::select) {
            if (!typed_ && !wrong_) return next(report, Result::untried, "");
            if (got_)
                fit(text, sizeof text, "wanted %c, got %c", sentence[typed_], got_);
            else
                fit(text, sizeof text, "stopped before %c", sentence[typed_]);
            next(report, got_ ? Result::fails : Result::look, text);
        }
    }
    void end_touch(Report& report) noexcept {
        char text[48];
        if (!hits_ && !misses_) return next(report, Result::fails, "no tap came");
        if (!misses_)
            fit(text, sizeof text, "%u of 3 taps right", static_cast<unsigned>(hits_));
        else
            fit(text, sizeof text, "%u right, %u beside: %d right, %d down",
                static_cast<unsigned>(hits_), static_cast<unsigned>(misses_), miss_x_, miss_y_);
        next(report,
             hits_ < targets ? Result::fails
             : misses_       ? Result::look
                             : Result::works,
             text);
    }

    // ---- words ---------------------------------------------------------------
    static const char* name(Part part, const KeyLabels& keys) noexcept {
        switch (part) {
            case Part::radio:
                return "LoRa radio";
            case Part::bluetooth:
                return "Bluetooth";
            case Part::sound:
                return "Sound";
            case Part::vibration:
                return "Vibration";
            case Part::light:
                return "Keyboard light";
            case Part::keys:
                return "Keys";
            case Part::roller:
                return keys.typing ? "Wheel" : "Trackball";
            case Part::touch:
                return "Touch screen";
            case Part::tags:
                return "NFC tags";
            case Part::card:
                return "Memory card";
            case Part::storage:
                return "Saved contacts";
            case Part::battery:
                return "Battery";
            case Part::clock:
                return "Time";
            case Part::gps:
                return "GPS receiver";
            case Part::memory:
                return "Working memory";
            case Part::start:
                break;
        }
        return "Last start";
    }
    static char icon(Part part) noexcept {
        constexpr char icons[checks::part_count] = {
            ui::ic::lora,  ui::ic::bt,     ui::ic::bell,   ui::ic::shake,
            ui::ic::sun,   ui::ic::note,   ui::ic::ring,   ui::ic::dot,
            ui::ic::nfc,   ui::ic::person, ui::ic::people, ui::ic::battery,
            ui::ic::clock, ui::ic::pin,    ui::ic::tools,  ui::ic::power};
        return icons[static_cast<std::size_t>(part)];
    }
    static std::uint8_t hue(Result r) noexcept {
        return r == Result::works   ? ui::mint
               : r == Result::look  ? ui::amber
               : r == Result::fails ? ui::coral
                                    : ui::sky;
    }
    static const char* word(Part part, Result r) noexcept {
        switch (r) {
            case Result::works:
                return "works";
            case Result::look:
                return "look";
            case Result::fails:
                return "fails";
            case Result::off:
                return part == Part::card ? "none in" : "off";
            case Result::none:
            case Result::untried:
                break;
        }
        return part == Part::clock ? "not set" : "not tried";
    }
    // What to do about it; null where there is nothing to do.
    static const char* advice(Part part, Result r) noexcept {
        const bool fails = r == Result::fails;
        if (r == Result::works) return nullptr;
        switch (part) {
            case Part::radio:
                return fails ? "The radio chip does not start. Switch the device off and on. If it "
                               "stays like this, report it."
                       : r == Result::off
                           ? "Choose your region under My network and tags, or turn LoRa on there."
                       : r == Result::look
                           ? "Is the other device on, near, and on the same region and channel? A "
                             "nearly empty battery also stops the radio."
                           : "Nobody was heard yet. Try it with a contact nearby.";
            case Part::bluetooth:
                return fails ? "Restart the device." : "Turn it on in the list of contacts.";
            case Part::sound:
                return fails ? "Choose Sound in the list of contacts to make it louder. If "
                               "nothing is ever heard, report it."
                             : nullptr;
            case Part::vibration:
                return fails ? "Restart the device and try once more, then report it." : nullptr;
            case Part::light:
                return fails ? "Some T-Deck keyboards are too old for this. ALT and B may light "
                               "them."
                             : nullptr;
            case Part::keys:
                return fails ? "Report which key gives which sign." : nullptr;
            case Part::roller:
                return fails ? "Clean around it and try again. Then report it." : nullptr;
            case Part::touch:
                return r == Result::untried ? nullptr
                                            : "Trackball and keys do everything touch does. "
                                              "Please report the numbers above.";
            case Part::tags:
                return fails ? "Hold the tag flat on the back and move it slowly. Then report it."
                             : nullptr;
            case Part::card:
                return r == Result::look
                           ? "It has to be formatted as FAT32. Nothing was written to it."
                           : "With a card in, your identity and messages stay on the card.";
            case Part::storage:
                return "Contacts and settings will be gone after a restart. Please report it.";
            case Part::battery:
                return "Charge it. Until then nothing is passed on for others.";
            case Part::clock:
                return "It comes with the installer page on a computer, or by hand under Time.";
            case Part::gps:
                return fails ? "Without it the device cannot tell where it is. The time can come "
                               "from your computer."
                             : "Open Places, wait a moment, then look here again.";
            case Part::memory:
                return "Please report the numbers above.";
            case Part::start:
                break;
        }
        return "The device restarted by itself. Charge the battery; if it happens again, report "
               "it.";
    }

    // ---- drawing ---------------------------------------------------------------
    void draw_overview(ui::Page& p, const Report& report, const KeyLabels& keys) const noexcept {
        title(p, ui::ic::checks, "Check this device");
        const auto at = menu(p, cursor_ == 0, ui::mint, ui::ic::chevron,
                             finished_ ? "Go through it again" : "Start the check", "2 min");
        if (!cursor_) p.anchor = at;
        for (std::size_t i = 0; i < listed_; ++i) {
            const auto part = list_[i];
            const auto r = report.result(part);
            char right[20];
            fit(right, sizeof right, "%c%s%c",
                r == Result::untried || r == Result::off ? ui::mk::ink_muted : ui::mk::ink(hue(r)),
                word(part, r), ui::mk::end);
            const bool focus = i + 1 == cursor_;
            const auto row = menu(p, focus, hue(r), icon(part), name(part, keys), right);
            if (focus) p.anchor = row;
        }
        char text[64];
        fit(text, sizeof text, "%u work, %u to look at, %u fail",
            static_cast<unsigned>(report.count(Result::works)),
            static_cast<unsigned>(report.count(Result::look)),
            static_cast<unsigned>(report.count(Result::fails)));
        p.add_footer(report.count(Result::fails) ? Role::warn : Role::muted, text);
        if (finished_) p.add_footer(Role::strong, "Report: meshable.org/install, USB log");
        fit(text, sizeof text, "%s: move  %s: open  %s: back", keys.move, keys.select, keys.back);
        hint(p, text);
    }
    void draw_part(ui::Page& p, const Report& report, const Peers& peers,
                   const KeyLabels& keys) const noexcept {
        title(p, icon(part_), name(part_, keys));
        const auto r = report.result(part_);
        p.add(r == Result::look || r == Result::fails ? Role::warn : Role::strong,
              r == Result::works     ? "It works."
              : r == Result::look    ? "Worth a look."
              : r == Result::fails   ? "It does not work."
              : r == Result::off     ? (part_ == Part::card ? "No card is in." : "It is off.")
              : part_ == Part::clock ? "The time is not known yet."
                                     : "Not tried yet.");
        for (const auto* f : {&report.tried(part_), &report.measured(part_)})
            if (f->detail[0]) sentence_line(p, f->detail.data());
        // The advice below the choice: on the Pager one reads on by going past it.
        const char* words = advice(part_, r);
        char text[64];
        if (can_try(part_, report, peers)) {
            p.gap();
            p.anchor = menu(p, true, ui::mint, ui::ic::chevron, "Try it now");
            p.gap();
            fit(text, sizeof text, "%s: try it  %s: back", keys.select, keys.back);
        } else {
            fit(text, sizeof text, "%s: back", keys.back);
        }
        if (words) ui::para(p, Role::muted, words, 39);
        hint(p, text);
    }
    // A detail starts small in the log and as a sentence on the screen.
    static void sentence_line(ui::Page& p, const char* detail) noexcept {
        char text[64];
        fit(text, sizeof text, "%s.", detail);
        if (text[0] >= 'a' && text[0] <= 'z') text[0] = static_cast<char>(text[0] - 32);
        ui::para(p, Role::text, text, 39);
    }

    struct Answer {
        std::uint8_t hue;
        char icon;
        const char* words;
    };
    void draw_step(ui::Page& p, const Peers& peers, const KeyLabels& keys) const noexcept {
        const auto part = steps_[at_];
        char text[96];
        if (count_ > 1)
            fit(text, sizeof text, "%s, %u of %u", name(part, keys), static_cast<unsigned>(at_ + 1),
                static_cast<unsigned>(count_));
        else
            fit(text, sizeof text, "%s", name(part, keys));
        title(p, icon(part), text);
        fit(text, sizeof text, "%s: choose  %s: stop", keys.select, keys.back);
        hint(p, text);
        constexpr Answer no{ui::coral, ui::ic::cross, "No, nothing"};
        switch (part) {
            case Part::sound:
                question(p, "The device plays its message sound.", "Do you hear it?");
                return choices(p, {{ui::mint, ui::ic::check, "Yes, I hear it"},
                                   no,
                                   {ui::amber, ui::ic::bell, "Play it again"}});
            case Part::vibration:
                question(p, "The device shakes twice.", "Do you feel it?");
                return choices(p, {{ui::mint, ui::ic::check, "Yes, I feel it"},
                                   no,
                                   {ui::amber, ui::ic::shake, "Once more"}});
            case Part::light:
                question(p, "The keys go bright and dark in turn.", "Do you see it?");
                return choices(p, {{ui::mint, ui::ic::check, "Yes, they blink"},
                                   {ui::coral, ui::ic::cross, "No, they stay as they are"}});
            case Part::roller:
                return draw_roller(p, keys);
            case Part::keys:
                return draw_keys(p, keys);
            case Part::touch:
                return draw_touch(p, keys);
            case Part::tags:
                ui::para(p, Role::text, "Hold an NFC tag flat on the back of the device.", 39);
                p.gap();
                return choices(p, {{ui::sky, ui::ic::chevron, "I have no tag here"},
                                   {ui::coral, ui::ic::cross, "I hold one, nothing happens"}});
            default:
                return draw_radio(p, peers, keys);
        }
    }
    static void question(ui::Page& p, const char* what, const char* asked) noexcept {
        p.add(Role::text, what);
        p.add(Role::strong, asked);
        p.gap();
    }
    void choices(ui::Page& p, std::initializer_list<Answer> list) const noexcept {
        std::size_t i = 0;
        for (const auto& a : list) {
            const bool focus = i++ == choice_;
            const auto at = menu(p, focus, a.hue, a.icon, a.words);
            if (focus) p.anchor = at;
        }
    }
    void draw_roller(ui::Page& p, const KeyLabels& keys) const noexcept {
        ui::para(p, Role::text,
                 keys.typing ? "Turn the wheel up, turn it down, then press it."
                             : "Roll the ball up, roll it down, then click it.",
                 39);
        p.gap();
        char all[ui::line_bytes + 1] = " ";
        std::size_t n = 1;
        const struct {
            std::uint8_t bit;
            const char* word;
        } parts[] = {{up, "up"}, {down, "down"}, {press, keys.typing ? "press" : "click"}};
        for (const auto& part : parts) {
            const bool on = seen_ & part.bit;
            n += chip(all + n, sizeof all - n, on ? ui::mk::ok : ui::mk::key,
                      on ? ui::ic::check : ui::ic::ring, part.word);
            all[n++] = ' ';
            all[n] = 0;
        }
        p.add(Role::text, all);
        char text[64];
        fit(text, sizeof text, "%s: something does not come", keys.back);
        hint(p, text);
    }
    void draw_keys(ui::Page& p, const KeyLabels& keys) const noexcept {
        p.add(Role::text, "Type exactly this, with the capital:");
        p.gap();
        char text[64];
        ui::addf(p, Role::strong, "   %s", sentence);
        fit(text, sizeof text, "   %.*s_", static_cast<int>(typed_), sentence);
        p.anchor = p.add(Role::focus, text);
        p.gap();
        if (got_)
            ui::addf(p, Role::warn, "That came as \"%c\". Wanted: \"%c\"", got_, sentence[typed_]);
        else
            p.add(Role::muted, keys.typing ? keys.typing : "Symbols: SYM with the key");
        fit(text, sizeof text, "%s: leave it out  %s: stop", keys.select, keys.back);
        hint(p, text);
    }
    void draw_touch(ui::Page& p, const KeyLabels& keys) const noexcept {
        const std::size_t target = hits_ % targets;
        p.add(Role::text, "Tap the words with a finger.");
        while (p.size < target_row[target])
            p.gap();
        char text[64];
        fit(text, sizeof text, "%*s[ Tap here ]", static_cast<int>(target_at[target]), "");
        p.anchor = p.add(Role::focus, text);
        if (misses_)
            ui::addf(p, Role::warn, "That tap came %d right, %d down of it.", miss_x_, miss_y_);
        fit(text, sizeof text, "%s: nothing happens", keys.select);
        hint(p, text);
    }
    void draw_radio(ui::Page& p, const Peers& peers, const KeyLabels& keys) const noexcept {
        char text[96];
        if (asking_) {
            fit(text, sizeof text, "Asking %s over LoRa...",
                peer_ < peers.size ? peers.name[peer_] : "them");
            p.add(Role::strong, text);
            ui::para(p, Role::text,
                     "Up to a minute. Bluetooth is not used for this, so it can stay on.", 39);
            fit(text, sizeof text, "%s: stop", keys.back);
            hint(p, text);
            return;
        }
        ui::para(p, Role::text, "Who is near and switched on? Their device answers by itself.", 39);
        p.gap();
        for (std::size_t i = 0; i <= peers.size; ++i) {
            const bool focus = i == choice_;
            char face[8], left[ui::line_bytes + 1];
            std::size_t at = 0;
            if (i < peers.size) {
                avatar(face, sizeof face, peers.name[i]);
                fit(left, sizeof left, "%s %s", face, peers.name[i]);
                at = row(p, focus, left, nullptr);
            } else {
                at = menu(p, focus, ui::sky, ui::ic::chevron, "Nobody is near");
            }
            if (focus) p.anchor = at;
        }
    }

    Page page_{};
    Part part_{};
    std::array<Part, steps_max> steps_{};
    std::array<Part, checks::part_count> list_{};
    std::size_t listed_{};
    std::size_t count_{}, at_{}, cursor_{}, choice_{}, typed_{}, peer_{};
    std::uint8_t wishes_{}, wrong_{}, hits_{}, misses_{}, tag_tries_{}, seen_{};
    char got_{};
    int miss_x_{}, miss_y_{};
    bool asking_{}, tag_off_{}, finished_{};
    std::uint64_t now_{}, since_{};
};

}  // namespace meshable::contacts
