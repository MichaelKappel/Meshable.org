#pragma once
// The map on the screen (v0.1.255): what part of it is shown, where the marks
// go, and what the keys do. It works without a map, too: then the same marks
// stand on a plain grid, with a scale beside them.
#include "../map/viewer.hpp"
#include "look.hpp"
#include "places.hpp"

namespace meshable::contacts {

class MapPage {
public:
    struct Person {
        const char* name;
        map::Spot at;
        bool point{};  // a place with a name, not somebody
    };
    static constexpr unsigned zoom_min = 2, zoom_start = 14;

    // `width`, `height`: the room for the picture. null: no card reader here.
    void open(map::Viewer* viewer, std::uint16_t width, std::uint16_t height,
              std::optional<places::Point> at) noexcept {
        viewer_ = viewer;
        width_ = width;
        height_ = height;
        if (viewer_) viewer_->open(width, height);
        open_ = true;
        follow_ = false;
        if (at) {
            go(*at, placed_ ? view_.zoom : zoom_start);
            placed_ = true;
        } else {
            show();
        }
    }
    void close() noexcept {
        if (viewer_ && open_) viewer_->close();
        open_ = false;
    }
    bool is_open() const noexcept { return open_; }

    // ---- moving about -------------------------------------------------------------
    void go(places::Point at, unsigned zoom) noexcept {
        view_ = map::view_of(at, limit(zoom));
        show();
    }
    void go(places::Point at) noexcept {
        placed_ = true;
        go(at, view_.zoom < 10 ? zoom_start : view_.zoom);
    }
    void follow(bool on) noexcept { follow_ = on; }
    void pan(int dx, int dy) noexcept {
        follow_ = false;
        const auto side = map::side_px(view_.zoom);
        view_.x = ((view_.x + dx) % side + side) % side;
        view_.y = std::max<std::int32_t>(0, std::min<std::int32_t>(side - 1, view_.y + dy));
        placed_ = true;
        show();
    }
    void zoom(bool in) noexcept {
        const unsigned to = limit(in ? view_.zoom + 1u : view_.zoom ? view_.zoom - 1u : 0u);
        if (to == view_.zoom) return;
        view_.x = in ? view_.x * 2 + 1 : view_.x / 2;
        view_.y = in ? view_.y * 2 + 1 : view_.y / 2;
        view_.zoom = static_cast<std::uint8_t>(to);
        show();
    }
    // A finger: the spot it touches comes to the middle; the middle, touched
    // again, comes nearer.
    void touch(int x, int y) noexcept {
        const int dx = x - width_ / 2, dy = y - height_ / 2;
        if (dx * dx + dy * dy <= 24 * 24)
            zoom(true);
        else
            pan(dx, dy);
    }
    const map::View& view() const noexcept { return view_; }
    bool working() const noexcept { return viewer_ && viewer_->working(); }
    map::Viewer::Maps maps() const noexcept {
        return viewer_ ? viewer_->maps() : map::Viewer::Maps::no_card;
    }

    void service(const clocks::Fix* here) noexcept {
        if (!open_) return;
        places::Point at{};
        if (!placed_ && (here || (viewer_ && viewer_->somewhere(at)))) {
            // The first place known, or else what the card has a map of.
            placed_ = true;
            follow_ = here != nullptr;
            go(here ? here->at : at, zoom_start);
        }
        if (follow_ && here) {
            const auto now = map::view_of(here->at, view_.zoom);
            // Only when it has moved enough to be worth a new picture.
            if (std::abs(now.x - view_.x) > width_ / 4 || std::abs(now.y - view_.y) > height_ / 4)
                go(here->at, view_.zoom);
        }
        // The maps may turn out to end before this zoom.
        if (const auto z = limit(view_.zoom); z != view_.zoom) go(map::point_of(view_), z);
    }

    // `chosen`: the person whose name is written out, or none.
    const ui::Picture& picture(const clocks::Fix* here, const Person* people, std::size_t count,
                               std::size_t chosen, bool miles) const noexcept {
        auto& p = picture_;
        p = {};
        p.width = width_;
        p.height = height_;
        p.world_x = view_.x - width_ / 2;
        p.world_y = view_.y - height_ / 2;
        (void)painted();
        p.add({ui::Mark::Kind::middle,
               0,
               static_cast<std::int16_t>(width_ / 2),
               static_cast<std::int16_t>(height_ / 2),
               {},
               false});
        for (std::size_t round = 0; round < 2; ++round)  // the chosen one on top
            for (std::size_t i = 0; i < count; ++i) {
                const Person& who = people[i];
                if ((i == chosen) != (round == 1)) continue;
                ui::Mark m{who.point ? ui::Mark::Kind::point : ui::Mark::Kind::person,
                           who.point ? std::uint8_t{ui::amber} : ui::hue_of(who.name),
                           0,
                           0,
                           {},
                           i == chosen};
                if (!place(who.at, m)) continue;
                char two[3];
                ui::initials(who.name, two);
                fit(m.text, sizeof m.text, "%s", m.chosen ? who.name : two);
                p.add(m);
            }
        ui::Mark me{ui::Mark::Kind::me, ui::mint, 0, 0, {}, false};
        if (here && place(map::spot_of(here->at), me)) p.add(me);
        scale(p, miles);
        return p;
    }

    // The same picture, right before it is painted: what is under the marks may
    // have been replaced or given back since it was drawn. The last one moves
    // along until the new one is there.
    const ui::Picture* painted() const noexcept {
        auto& p = picture_;
        const bool there =
            open_ && viewer_ && viewer_->base() && viewer_->shown().zoom == view_.zoom;
        p.base = there ? viewer_->base() : nullptr;
        p.base_x = there ? viewer_->shown().x - view_.x : 0;
        p.base_y = there ? viewer_->shown().y - view_.y : 0;
        p.base_number = there ? viewer_->number() : 0;
        p.credit = there ? viewer_->credit() : nullptr;
        return &p;
    }

private:
    unsigned limit(unsigned zoom) const noexcept {
        unsigned least = zoom_min, most = map::zoom_max;
        // A step or two beyond the finest tiles still helps the eye.
        if (viewer_ && viewer_->range(map::point_of(view_), least, most))
            most = std::min(most + 2, map::zoom_max);
        least = zoom_min;
        return std::max(least, std::min(most, zoom));
    }
    void show() noexcept {
        if (viewer_) viewer_->show(view_);
    }
    // Where a place is in the picture. False: outside.
    bool place(map::Spot at, ui::Mark& m) const noexcept {
        const auto v = map::view_of(at, view_.zoom);
        const auto side = map::side_px(view_.zoom);
        std::int32_t dx = v.x - view_.x;
        if (dx > side / 2) dx -= side;
        if (dx < -side / 2) dx += side;
        const std::int32_t x = dx + width_ / 2, y = v.y - view_.y + height_ / 2;
        if (x < -20 || y < -20 || x > width_ + 20 || y > height_ + 40) return false;
        m.x = static_cast<std::int16_t>(x);
        m.y = static_cast<std::int16_t>(y);
        return true;
    }
    // The longest round distance that fits into about a quarter of the width.
    void scale(ui::Picture& p, bool miles) const noexcept {
        const double each = map::metres_per_px(view_), most = each * 96;
        const bool small = miles ? most < 304.8 : most < 1000;  // feet or metres
        const double unit = miles ? (small ? 0.3048 : 1609.344) : (small ? 1 : 1000);
        double best = 0;
        for (double ten = 0.1; ten < 1e5; ten *= 10)
            for (const double v : {1.0, 2.0, 5.0})
                if (v * ten * unit <= most && (ten > 0.5 || miles)) best = v * ten;
        if (best <= 0) return;
        fit(p.scale, sizeof p.scale, best < 1 ? "%.1f %s" : "%.0f %s", best,
            miles ? (small ? "ft" : "mi") : (small ? "m" : "km"));
        p.scale_px = static_cast<std::uint16_t>(best * unit / each);
    }

    map::Viewer* viewer_{};
    std::uint16_t width_{320}, height_{208};
    map::View view_{zoom_min, 512, 512};
    bool open_{}, placed_{}, follow_{};
    mutable ui::Picture picture_{};
};

}  // namespace meshable::contacts
