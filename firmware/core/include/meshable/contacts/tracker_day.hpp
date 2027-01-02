#pragma once
// What somebody's day looked like (v0.1.268), out of the path they told: where they
// stayed, how long, and how they came from one place to the next.
#include "paths.hpp"

namespace meshable::contacts {

struct DayPart {
    bool stay{}, open{};  // open: it goes on
    std::uint32_t from{}, to{};
    float metres{};
    places::Point at{};
};

class TrackerDay {
public:
    static constexpr std::size_t capacity = 12;
    // Five minutes within a hundred metres is a stay.
    static constexpr std::uint32_t stay_s = 300;
    static constexpr float here_m = 100;

    // Worked out again only when the path has changed.
    void look(const TheirPath* path, std::uint32_t utc) noexcept {
        const auto number = path ? path->number : 0;
        if (number == number_ && path == path_ && utc / 60 == minute_) return;
        number_ = number;
        path_ = path;
        minute_ = utc / 60;
        size_ = 0;
        if (!path) return;
        const auto& p = *path;
        bool begins = true;  // what comes does not go on from what there is
        for (std::size_t i = 1; i < p.size; ++i) {
            const auto &a = p.steps[i - 1], &b = p.steps[i];
            if (!a.when || b.when <= a.when) continue;
            const auto far = places::metres(a.at, b.at);
            const bool stay = b.when - a.when >= stay_s && far < here_m;
            if (b.gap && !stay) {
                begins = true;
                continue;
            }
            add(stay, begins, a.when, b.when, stay ? 0 : far, a.at);
            begins = false;
        }
        const auto& last = p.steps[p.size - 1];
        if (utc > last.when && last.when && utc - last.when >= stay_s && !p.lacks()) {
            add(true, begins, last.when, utc, 0, last.at);
            parts_[size_ - 1].open = true;
        }
    }
    std::size_t size() const noexcept { return size_; }
    // The newest first.
    const DayPart& operator[](std::size_t i) const noexcept { return parts_[size_ - 1 - i]; }

private:
    void add(bool stay, bool begins, std::uint32_t from, std::uint32_t to, float metres,
             places::Point at) noexcept {
        if (size_ && !begins && parts_[size_ - 1].stay == stay) {
            parts_[size_ - 1].to = to;
            parts_[size_ - 1].metres += metres;
            return;
        }
        if (size_ == parts_.size()) {
            std::move(parts_.begin() + 1, parts_.end(), parts_.begin());
            --size_;
        }
        parts_[size_++] = {stay, false, from, to, metres, at};
    }
    std::array<DayPart, capacity> parts_{};
    std::size_t size_{};
    const TheirPath* path_{};
    std::uint32_t number_{}, minute_{};
};

}  // namespace meshable::contacts
