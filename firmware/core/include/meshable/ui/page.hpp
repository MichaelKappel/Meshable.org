#pragma once
#include "markup.hpp"
#include "qr.hpp"
#include "theme.hpp"
#include "../reset.hpp"
#include <array>
#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cstring>

// One screen described once, laid out per device. A Page is title, body,
// pinned footer and key hint; layout() fits it to a device's row count:
// spacing lines go first, then the body scrolls so the focused line (or the
// newest line) stays visible, with ^ and v marking hidden lines.
namespace meshable::ui {
inline constexpr std::size_t page_cols = 40;
inline constexpr std::size_t line_bytes = 72;  // 40 visible columns plus markup

struct Line {
    std::array<char, line_bytes + 1> text{};
    Role role{Role::text};
    // Copies `s`, clipping at 40 visible columns (markup is zero-width).
    void set(Role r, const char* s) noexcept {
        role = r;
        text.fill(0);
        std::size_t cols = 0;
        for (std::size_t i = 0; s && s[i] && i < line_bytes; ++i) {
            const bool shows = is_visible(static_cast<unsigned char>(s[i]));
            if (shows && cols == page_cols) break;
            text[i] = s[i];
            cols += shows;
        }
    }
    std::size_t size() const noexcept { return std::strlen(text.data()); }
    std::size_t columns() const noexcept { return visible(text.data()); }
};

struct Picture;  // picture.hpp
struct Page {
    static constexpr std::size_t capacity = 40, footers = 4, none = static_cast<std::size_t>(-1);
    Line title, hint;
    std::array<Line, capacity> body{};
    std::array<bool, capacity> soft{};  // spacing the layout may drop
    std::size_t size{};
    std::array<Line, footers> footer{};
    std::size_t footer_size{};
    std::size_t anchor{none};  // body line that must stay visible
    bool bottom{};             // no anchor: keep the newest (last) lines visible
    bool pack_bottom{};        // short bodies sit just above the footer (chat)
    int scroll{};              // reader's offset from the anchored window, in lines
    std::uint8_t tone{mint};   // section hue: title band, focus, strong text
    const qr::Code* code{};    // shown instead of the body, hint and footers
    const Picture* picture{};  // shown instead of the body

    void clear() noexcept { reset(*this); }
    // Returns the new line's index, or none when the body is full.
    std::size_t add(Role role, const char* text) noexcept {
        if (size >= capacity) return none;
        body[size].set(role, text);
        soft[size] = false;
        return size++;
    }
    void gap() noexcept {
        if (size >= capacity) return;
        body[size].set(Role::text, "");
        soft[size++] = true;
    }
    void add_footer(Role role, const char* text) noexcept {
        if (footer_size < footers) footer[footer_size++].set(role, text);
    }
};

struct Screen {
    static constexpr std::size_t max_rows = 15;
    std::array<Line, max_rows> rows{};
    std::size_t count{}, hidden_above{}, hidden_below{};
    std::uint8_t tone{mint};
};

// Which body lines a device shows. `keep` lists body indices after spacing
// is dropped (only when everything does not fit); `start` is the first shown.
struct Window {
    std::array<std::size_t, Page::capacity> keep{};
    std::size_t kept{}, start{}, view{}, footers{}, rows{};
};
inline Window window(const Page& page, std::size_t rows) noexcept {
    Window w{};
    w.rows = rows < 4 ? 4 : rows > Screen::max_rows ? Screen::max_rows : rows;
    w.footers = page.footer_size < w.rows - 3 ? page.footer_size : w.rows - 3;
    w.view = w.rows - 2 - w.footers;
    std::size_t anchor = Page::none;
    const bool tight = page.size > w.view;
    for (std::size_t i = 0; i < page.size; ++i) {
        if (tight && page.soft[i]) continue;
        if (i == page.anchor) anchor = w.kept;
        w.keep[w.kept++] = i;
    }
    if (w.kept > w.view) {
        const long last = static_cast<long>(w.kept - w.view);
        long base = 0;
        if (anchor != Page::none)
            base = anchor >= w.view ? static_cast<long>(anchor - w.view + 1) : 0;
        else if (page.bottom)
            base = last;
        base += page.scroll;
        w.start = static_cast<std::size_t>(base < 0 ? 0 : base > last ? last : base);
    }
    return w;
}

inline bool code_screen(const Page& page, std::size_t rows, Screen& out) noexcept;  // qr_rows.hpp
inline void picture_row(const Picture& p, std::size_t row, Line& out) noexcept;     // picture.hpp

// Fits `page` into `rows` rows (4..15): title first, hint last, footers just
// above the hint, body in between. A page with a code shows that below its
// title, and its body only where the code does not fit.
inline void layout(const Page& page, std::size_t rows, Screen& out) noexcept {
    const Window w = window(page, rows);
    reset(out);
    if (page.code && page.code->size) {
        if (code_screen(page, w.rows, out)) return;
        reset(out);
    }
    out.count = w.rows;
    out.tone = page.tone;
    out.rows[0] = page.title;
    // Key hints start one column in, so the first keycap has room to its left.
    {
        char hint[line_bytes + 2]{' '};
        std::memcpy(hint + 1, page.hint.text.data(), page.hint.size());
        out.rows[w.rows - 1].set(page.hint.role == Role::text ? Role::hint : page.hint.role,
                                 page.hint.columns() + 2 <= page_cols && page.hint.size()
                                     ? hint
                                     : page.hint.text.data());
    }
    for (std::size_t i = 0; i < w.footers; ++i)
        out.rows[w.rows - 1 - w.footers + i] = page.footer[i];
    if (page.picture) {
        for (std::size_t r = 0; r < w.view; ++r)
            picture_row(*page.picture, r, out.rows[1 + r]);
        return;
    }
    const std::size_t shown = w.kept - w.start < w.view ? w.kept - w.start : w.view;
    const std::size_t top = page.pack_bottom ? 1 + w.view - shown : 1;
    for (std::size_t r = 0; r < shown; ++r)
        out.rows[top + r] = page.body[w.keep[w.start + r]];
    if (w.kept > w.view) {
        out.hidden_above = w.start;
        out.hidden_below = w.kept - w.start - w.view;
    }
    // Hidden-line cues in the last visible column of the first and last body
    // rows (any open style span is closed first).
    auto cue = [&](std::size_t r, char c) noexcept {
        char text[line_bytes + 1]{};
        const auto& t = out.rows[r].text;
        std::size_t n = 0, cols = 0;
        for (std::size_t i = 0; t[i] && n + 3 < line_bytes; ++i) {
            const bool shows = is_visible(static_cast<unsigned char>(t[i]));
            if (shows && cols + 1 == page_cols) break;
            text[n++] = t[i];
            cols += shows;
        }
        text[n++] = mk::end;
        while (cols + 1 < page_cols && n + 1 < line_bytes) {
            text[n++] = ' ';
            ++cols;
        }
        text[n] = c;
        out.rows[r].set(out.rows[r].role, text);
    };
    if (out.hidden_above) cue(1, '^');
    if (out.hidden_below) cue(w.view, 'v');
}

// Breaks `text` between words into lines of at most `width` columns (plain
// text only) and hands each to `line`, until that returns false. Returns the
// number of lines taken.
template <typename Add>
std::size_t wrap(const char* text, std::size_t width, Add add) noexcept {
    if (width == 0 || width > page_cols) width = page_cols;
    std::size_t added = 0;
    while (text && *text) {
        while (*text == ' ')
            ++text;
        if (!*text) break;
        const std::size_t len = std::strlen(text);
        std::size_t take = len;
        if (len > width) {
            take = width;
            while (take > 0 && text[take] != ' ')
                --take;
            if (take == 0) take = width;  // one long word: split it
        }
        char line[page_cols + 1]{};
        std::memcpy(line, text, take);
        if (!add(line)) break;
        ++added;
        text += take;
    }
    return added;
}
// Adds `text` as word-wrapped lines; returns how many. `width` below 40 leaves
// room before the scroll cue in the last column.
inline std::size_t para(Page& page, Role role, const char* text,
                        std::size_t width = page_cols) noexcept {
    return wrap(text, width, [&](const char* line) { return page.add(role, line) != Page::none; });
}
// Fills `line` with `left` and `right` aligned to the far edge (40 columns),
// clipping `left` first. Both may carry markup.
inline void spread(Line& line, Role role, const char* left, const char* right) noexcept {
    char text[line_bytes + 1]{};
    const std::size_t rc = visible(right), room = page_cols > rc ? page_cols - rc : 0;
    const std::size_t max_left = rc && room ? room - 1 : room;  // one space before `right`
    std::size_t n = 0, cols = 0;
    for (std::size_t i = 0; left && left[i] && n < line_bytes; ++i) {
        const bool shows = is_visible(static_cast<unsigned char>(left[i]));
        if (shows && cols == max_left) break;
        text[n++] = left[i];
        cols += shows;
    }
    if (n < line_bytes) text[n++] = mk::end;
    while (cols < room && n < line_bytes) {
        text[n++] = ' ';
        ++cols;
    }
    for (std::size_t i = 0; right && right[i] && n < line_bytes; ++i)
        text[n++] = right[i];
    line.set(role, text);
}

// The title band on a device that has no other place for its state: `right` at
// the far edge, and `extra` before it where the title leaves the room.
inline void title_band(Line& line, Role role, const char* extra, const char* right) noexcept {
    char left[line_bytes + 1]{}, both[line_bytes + 1]{};
    std::memcpy(left, line.text.data(), line.size());
    const std::size_t extra_cols = visible(extra), right_cols = visible(right);
    if (extra_cols && line.columns() + extra_cols + right_cols + 2 <= page_cols) {
        std::snprintf(both, sizeof both, "%s %s", extra, right);
        right = both;
    }
    spread(line, role, left, right);
}

// printf into one 40-column line, truncating safely.
#if defined(__GNUC__)
__attribute__((format(printf, 3, 4)))
#endif
inline std::size_t
addf(Page& page, Role role, const char* format, ...) noexcept {
    char scratch[200];
    va_list args;
    va_start(args, format);
    const int n = std::vsnprintf(scratch, sizeof scratch, format, args);
    va_end(args);
    return page.add(role, n > 0 ? scratch : "");
}
}  // namespace meshable::ui

#include "picture.hpp"  // defines picture_row
#include "qr_rows.hpp"  // defines code_screen
