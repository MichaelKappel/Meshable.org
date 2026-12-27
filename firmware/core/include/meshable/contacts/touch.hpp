#pragma once
// Touch for the contacts app on screens with a touch panel (T-Deck Plus,
// v0.1.230). Device code turns panel reports into Touch samples in screen
// pixels; this header turns them into taps and vertical swipes, and a tap on
// a row into the same up/down/select keys the trackball sends, so every list
// view works without per-view touch code.
#include "meshable/contacts/app.hpp"
#include "meshable/ui/page.hpp"
#include <cstddef>
#include <cstdint>
#include <optional>

namespace meshable::contacts {

struct Touch {
    bool pressed{};
    int x{}, y{};  // screen pixels, origin top left
};

class Gestures {
public:
    enum class Kind : std::uint8_t { none, tap, swipe_up, swipe_down, swipe_aside };
    struct Result {
        Kind kind{Kind::none};
        int x{}, y{};
        unsigned steps{};  // list steps for a swipe
        int dx{}, dy{};    // how far the finger went
    };
    static constexpr int tap_slop = 12;            // px a finger may wander in a tap
    static constexpr int swipe_px = 24;            // px before a vertical move is a swipe
    static constexpr int row_px = 16;              // one list step per row height
    static constexpr std::uint64_t tap_ms = 700;   // longer presses are not taps
    static constexpr std::uint64_t lost_ms = 250;  // no report this long: finger lifted
    static constexpr unsigned max_steps = 8;

    // One poll: a new report, or nothing new from the panel this time.
    Result feed(const std::optional<Touch>& sample, std::uint64_t now_ms) noexcept {
        if (!sample) {
            if (down_ && now_ms - last_ms_ >= lost_ms) return release();
            return {};
        }
        last_ms_ = now_ms;
        if (sample->pressed) {
            if (!down_) {
                down_ = true;
                x0_ = x1_ = sample->x;
                y0_ = y1_ = sample->y;
                t0_ = now_ms;
            } else {
                x1_ = sample->x;
                y1_ = sample->y;
            }
            end_ms_ = now_ms;
            return {};
        }
        return down_ ? release() : Result{};
    }
    // The current touch woke the screen: ignore it until the finger lifts.
    void cancel() noexcept { ignore_ = down_; }
    bool down() const noexcept { return down_; }

private:
    Result release() noexcept {
        down_ = false;
        if (ignore_) {
            ignore_ = false;
            return {};
        }
        const int dx = x1_ - x0_, dy = y1_ - y0_;
        const int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
        Result r{};
        r.dx = dx;
        r.dy = dy;
        if (ay >= swipe_px && ay > ax) {
            r.kind = dy < 0 ? Kind::swipe_up : Kind::swipe_down;
            const unsigned steps = static_cast<unsigned>(ay / row_px);
            r.steps = steps < 1 ? 1 : steps > max_steps ? max_steps : steps;
        } else if (ax >= swipe_px) {
            r.kind = Kind::swipe_aside;  // only a map cares
        } else if (ax <= tap_slop && ay <= tap_slop && end_ms_ - t0_ <= tap_ms) {
            // Where the finger was last (v0.1.237): the panel's first report
            // of a press can still carry the previous touch.
            r.kind = Kind::tap;
            r.x = x1_;
            r.y = y1_;
        }
        return r;
    }
    bool down_{}, ignore_{};
    int x0_{}, y0_{}, x1_{}, y1_{};
    std::uint64_t t0_{}, end_ms_{}, last_ms_{};
};

enum class TapResult : std::uint8_t { none, selected, moved };

// The row the app's cursor is on (drawn in the focus role), or -1.
inline int focus_row(const ui::Screen& s) noexcept {
    for (std::size_t i = 0; i < s.count && i < s.rows.size(); ++i)
        if (s.rows[i].role == ui::Role::focus) return static_cast<int>(i);
    return -1;
}

// Tells two drawn screens apart: did a step move anything, or was the cursor
// already at the end of its list?
inline std::uint32_t fingerprint(const ui::Screen& s) noexcept {
    std::uint32_t h = 2166136261u;
    for (std::size_t i = 0; i < s.count && i < s.rows.size(); ++i) {
        h = (h ^ static_cast<std::uint32_t>(s.rows[i].role)) * 16777619u;
        for (const char c : s.rows[i].text) {
            if (!c) break;
            h = (h ^ static_cast<unsigned char>(c)) * 16777619u;
        }
        h = (h ^ 0xFFu) * 16777619u;
    }
    return h;
}

// A tap on screen row `row` (v0.1.237, owner 2026-12-22: "highlight choices
// on the first click and do action on the second click of the same
// element"): a tap on the highlighted row opens it; a tap on another row only
// moves the highlight there (up/down steps), so the user sees what a second
// tap will choose. A row the cursor cannot reach (title, hint, text) changes
// nothing: the steps taken are undone. A step that did nothing at the end of
// the list is not one of them (v0.1.245: a tap on the title used to leave the
// highlight one row lower).
template <class AppT>
TapResult tap(AppT& app, ui::Screen& screen, std::size_t row, std::uint64_t now_ms) {
    app.draw(screen);
    int f = focus_row(screen);
    const int target = static_cast<int>(row);
    if (f < 0 || row >= screen.count) return TapResult::none;
    if (f == target) {
        app.input(Key::select, 0, now_ms);
        return TapResult::selected;
    }
    const Key step = target > f ? Key::down : Key::up;
    const Key undo = step == Key::down ? Key::up : Key::down;
    unsigned taken = 0;
    std::uint32_t before = fingerprint(screen);
    for (unsigned guard = 0; guard < ui::Screen::max_rows * 2; ++guard) {
        app.input(step, 0, now_ms);
        app.draw(screen);
        const std::uint32_t after = fingerprint(screen);
        if (after == before) break;
        before = after;
        ++taken;
        const int g = focus_row(screen);
        if (g == target) return TapResult::moved;
        // Scrolled, or stepped past the row.
        if (g < 0 || g == f || (step == Key::down ? g > target : g < target)) break;
        f = g;
    }
    for (unsigned i = 0; i < taken; ++i)
        app.input(undo, 0, now_ms);
    app.draw(screen);
    return TapResult::none;
}

// While the touch screen is being tried (v0.1.254) a tap goes to that page
// with its distance from the words it should have hit. False: not now.
inline bool check_tap(App& app, ui::Screen& screen, int x, int y) {
    if (!app.trying(checks::Part::touch)) return false;
    app.draw(screen);
    const int row = focus_row(screen), column = static_cast<int>(app.check_column());
    if (row >= 0)
        app.check_touched(x - column * 8, y - (row * Gestures::row_px + Gestures::row_px / 2));
    return true;
}

// On the map (v0.1.255) the finger pushes it, a tap brings a spot to the
// middle, and a tap on the middle goes nearer. False: no map there now.
inline bool map_gesture(App& app, const Gestures::Result& g) {
    if (!app.map_open()) return false;
    if (g.kind == Gestures::Kind::tap)
        app.map_touch(g.x, g.y - Gestures::row_px);
    else if (g.kind != Gestures::Kind::none)
        app.map_pan(-g.dx, -g.dy);
    return true;
}
// A swipe moves the list: finger up shows what is below, as on a phone.
template <class AppT>
void swipe(AppT& app, const Gestures::Result& g, std::uint64_t now_ms) {
    if (g.kind == Gestures::Kind::swipe_aside) return;
    const Key k = g.kind == Gestures::Kind::swipe_up ? Key::down : Key::up;
    for (unsigned i = 0; i < g.steps; ++i)
        app.input(k, 0, now_ms);
}

}  // namespace meshable::contacts
