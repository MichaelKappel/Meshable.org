#pragma once
#include "theme.hpp"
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

struct Line {
    std::array<char, page_cols + 1> text{};
    Role role{Role::text};
    void set(Role r, const char* s) noexcept {
        role = r;
        text.fill(0);
        for (std::size_t i = 0; s && i < page_cols && s[i]; ++i) text[i] = s[i];  // clips at 40
    }
    std::size_t size() const noexcept { return std::strlen(text.data()); }
};

struct Page {
    static constexpr std::size_t capacity = 40, footers = 2, none = static_cast<std::size_t>(-1);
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

    void clear() noexcept { *this = Page{}; }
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
        if (anchor != Page::none) base = anchor >= w.view ? static_cast<long>(anchor - w.view + 1) : 0;
        else if (page.bottom) base = last;
        base += page.scroll;
        w.start = static_cast<std::size_t>(base < 0 ? 0 : base > last ? last : base);
    }
    return w;
}

// Fits `page` into `rows` rows (4..15): title first, hint last, footers just
// above the hint, body in between.
inline void layout(const Page& page, std::size_t rows, Screen& out) noexcept {
    const Window w = window(page, rows);
    out = Screen{};
    out.count = w.rows;
    out.rows[0] = page.title;
    out.rows[w.rows - 1] = page.hint;
    out.rows[w.rows - 1].role = page.hint.role == Role::text ? Role::hint : page.hint.role;
    for (std::size_t i = 0; i < w.footers; ++i) out.rows[w.rows - 1 - w.footers + i] = page.footer[i];
    const std::size_t shown = w.kept - w.start < w.view ? w.kept - w.start : w.view;
    const std::size_t top = page.pack_bottom ? 1 + w.view - shown : 1;
    for (std::size_t r = 0; r < shown; ++r) out.rows[top + r] = page.body[w.keep[w.start + r]];
    if (w.kept > w.view) {
        out.hidden_above = w.start;
        out.hidden_below = w.kept - w.start - w.view;
    }
    // Hidden-line cues in the last column of the first and last body rows.
    auto cue = [&](std::size_t r, char c) noexcept {
        auto& t = out.rows[r].text;
        for (std::size_t i = 0; i + 1 < page_cols; ++i)
            if (!t[i]) t[i] = ' ';
        t[page_cols - 1] = c;
    };
    if (out.hidden_above) cue(1, '^');
    if (out.hidden_below) cue(w.view, 'v');
}

// printf into one 40-column line, truncating safely.
#if defined(__GNUC__)
__attribute__((format(printf, 3, 4)))
#endif
inline std::size_t addf(Page& page, Role role, const char* format, ...) noexcept {
    char scratch[160];
    va_list args;
    va_start(args, format);
    const int n = std::vsnprintf(scratch, sizeof scratch, format, args);
    va_end(args);
    return page.add(role, n > 0 ? scratch : "");
}
}  // namespace meshable::ui
