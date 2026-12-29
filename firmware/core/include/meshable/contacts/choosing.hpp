#pragma once
// Pages that are a list to choose from (v0.1.262), as the places, the maps on
// the card and the owner's route have them: which row is marked, how the keys
// move it, and a note at the foot that goes away after a while. PlacePages,
// ShelfPages and WayPage add their rows and what each of them does.
#include "meshable/base/queue.hpp"
#include "keys.hpp"
#include "look.hpp"
#include <cstddef>
#include <cstdint>

namespace meshable::contacts {

template <class Do>
struct Choice {
    Do what{};
    std::size_t index{};
};
// The rows of one page; more than there is room for are left out.
template <class Do, std::size_t N>
class Choices : public base::Queue<Choice<Do>, N> {
public:
    void add(Do what, std::size_t index = 0) noexcept {
        (void)base::Queue<Choice<Do>, N>::add({what, index});
    }
};

template <class Page>
class Choosing : protected AppLook {
protected:
    void say(const char* text, std::uint64_t now) noexcept {
        note_ = text;
        note_until_ = now + 6000;
    }
    // True when a note has just gone.
    bool forget_note(std::uint64_t now) noexcept {
        if (!note_ || now < note_until_) return false;
        note_ = nullptr;
        return true;
    }
    void to(Page page) noexcept {
        page_ = page;
        cursor_ = 0;
        note_ = nullptr;
    }
    // The marked row of `n`; a list can have become shorter meanwhile.
    std::size_t marked(std::size_t n) const noexcept {
        return cursor_ < n ? cursor_ : n ? n - 1 : 0;
    }
    // Whether the key moved the mark, or would have.
    bool move(Key key, std::size_t n) noexcept {
        cursor_ = marked(n);
        if (key == Key::up && cursor_ > 0) --cursor_;
        if (key == Key::down && cursor_ + 1 < n) ++cursor_;
        return key == Key::up || key == Key::down;
    }
    // `row(marked, choice)` draws one and says where on the page it stands.
    template <class Rows, class Row>
    void draw_rows(ui::Page& p, const Rows& rows, Row row) const noexcept {
        const auto cursor = marked(rows.size());
        for (std::size_t i = 0; i < rows.size(); ++i) {
            const auto at = row(i == cursor, rows[i]);
            if (i == cursor) p.anchor = at;
        }
    }
    void draw_end(ui::Page& p, const KeyLabels& keys) const noexcept {
        if (note_) notice_lines(p, note_);
        char text[64];
        fit(text, sizeof text, "%s: choose  %s: back", keys.select, keys.back);
        hint(p, text);
    }

    Page page_{};
    std::size_t cursor_{};
    const char* note_{};
    std::uint64_t note_until_{};
};

}  // namespace meshable::contacts
