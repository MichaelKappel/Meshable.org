#pragma once
// The map on the screen (v0.1.255): what part of it is shown, where the marks
// go, and what the keys do. It works without a map, too: then the same marks
// stand on a plain grid, with a scale beside them.
#include "../tracker/talk.hpp"
#include "../map/viewer.hpp"
#include "../place/way.hpp"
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
    // `way`: the line of a walk and where to go now, or null. `theirs`: the path
    // somebody has told, in their colour. `fence`: a tracker's circle, dotted.
    const ui::Picture& picture(const clocks::Fix* here, const Person* people, std::size_t count,
                               std::size_t chosen, bool miles, const places::Way* way = nullptr,
                               const char* lead = "", bool warn = false,
                               const TheirPath* theirs = nullptr, std::uint8_t hue = ui::violet,
                               const tracker::Fence* fence = nullptr) const noexcept {
        auto& p = picture_;
        p = {};
        p.width = width_;
        p.height = height_;
        p.world_x = view_.x - width_ / 2;
        p.world_y = view_.y - height_ / 2;
        (void)painted();
        fit(p.lead, sizeof p.lead, "%s", lead);
        p.warn = warn;
        p.add({ui::Mark::Kind::middle,
               0,
               static_cast<std::int16_t>(width_ / 2),
               static_cast<std::int16_t>(height_ / 2),
               {},
               false});
        const bool told = theirs && theirs->size, fenced = fence && fence->radius;
        if (told || fenced) {
            const auto number =
                (told ? theirs->number : 0) +
                (fenced ? fence->radius * 65599u +
                              static_cast<std::uint32_t>(fence->at.lat ^ fence->at.lon)
                        : 0);
            plot(theirs_, told ? static_cast<const void*>(theirs) : fence, number, hue,
                 [&](auto&& to) noexcept {
                     return (!told || their_dots(*theirs, to)) &&
                            (!fenced || circle_dots(*fence, to));
                 });
            p.theirs = &theirs_.track;
        }
        if (told) {
            ui::Mark s{ui::Mark::Kind::point, hue, 0, 0, "S", false};
            if (theirs->size > 1 && place(theirs->steps[0].spot, s)) p.add(s);
        }
        if (way && way->size()) {
            plot(way_, way, way->number(), ui::violet,
                 [&](auto&& to) noexcept { return way_dots(*way, to); });
            p.track = &way_.track;
            // Where it began, with an S on the flag.
            ui::Mark s{ui::Mark::Kind::point, ui::mint, 0, 0, "S", false};
            if (place((*way)[0].spot, s)) p.add(s);
        }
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
        if (here && place(map::spot_of(here->at), me)) {
            p.add(me);
            if (way && way->state() == places::Way::State::following && way->guide().known &&
                !way->guide().arrived) {
                ui::Mark to{ui::Mark::Kind::onward, ui::violet, me.x, me.y, {}, false};
                const float turn = static_cast<float>(way->guide().to) * 0.01745329f;
                to.dx = static_cast<std::int8_t>(std::lround(std::sin(turn) * 100));
                to.dy = static_cast<std::int8_t>(std::lround(std::cos(turn) * -100));
                p.add(to);
            }
        }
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
        p.credit = there && !viewer_->credit_inside() ? viewer_->credit() : nullptr;
        return &p;
    }

private:
    // A line in dots of this picture, worked out when one of them has changed.
    struct Plot {
        ui::Track track{};
        const void* of{};
        std::uint32_t number{};
        map::View view{};
    };
    // `each(to)` calls to(spot, kind, must) for every place of it, until that is
    // false: there is no room for so many. Then what is nearer to the dot before
    // than some pixels is left out.
    template <class Each>
    void plot(Plot& p, const void* of, std::uint32_t number, std::uint8_t hue,
              Each&& each) const noexcept {
        if (p.of == of && p.number == number && p.view == view_ && p.track.hue == hue &&
            p.track.number)
            return;
        p.of = of;
        p.number = number;
        p.view = view_;
        p.track.hue = hue;
        for (int least = 3;; least *= 2) {
            p.track.size = 0;
            std::int32_t x0 = 0, y0 = 0;
            const auto to = [&](map::Spot at, ui::Track::Kind kind, bool must) noexcept {
                return dot_to(p.track, least, at, kind, must, x0, y0);
            };
            if (each(to)) break;
        }
        ++p.track.number;
    }
    bool dot_to(ui::Track& t, int least, map::Spot at, ui::Track::Kind kind, bool must,
                std::int32_t& x0, std::int32_t& y0) const noexcept {
        using Kind = ui::Track::Kind;
        const auto side = map::side_px(view_.zoom);
        const auto dot = [&](std::int32_t x, std::int32_t y, Kind k) noexcept {
            if (t.size == t.dots.size()) return false;
            t.dots[t.size++] = {static_cast<std::int16_t>(x), static_cast<std::int16_t>(y), k};
            return true;
        };
        const auto v = map::view_of(at, view_.zoom);
        std::int32_t dx = v.x - view_.x;
        dx += dx > side / 2 ? -side : dx < -side / 2 ? side : 0;
        const std::int32_t x1 = dx + width_ / 2, y1 = v.y - view_.y + height_ / 2;
        if (kind != Kind::start) {
            if (!must && std::abs(x1 - x0) < least && std::abs(y1 - y0) < least) return true;
            float a = 0, b = 1;
            if (crosses(x0, y0, x1, y1, a, b)) {
                const auto along = [&](float part, std::int32_t p, std::int32_t q) noexcept {
                    return p + static_cast<std::int32_t>(static_cast<float>(q - p) * part);
                };
                const auto ax = along(a, x0, x1), ay = along(a, y0, y1);
                if (!t.size || t.dots[t.size - 1].x != ax || t.dots[t.size - 1].y != ay)
                    if (!dot(ax, ay, Kind::start)) return false;
                if (!dot(b < 1 ? along(b, x0, x1) : x1, b < 1 ? along(b, y0, y1) : y1, kind))
                    return false;
            }
        }
        x0 = x1;
        y0 = y1;
        return true;
    }
    template <class To>
    static bool their_dots(const TheirPath& p, To&& to) noexcept {
        using Kind = ui::Track::Kind;
        for (std::size_t i = 0; i < p.size; ++i) {
            const auto& s = p.steps[i];
            const auto kind = !i ? Kind::start : s.gap ? Kind::unsure : Kind::ahead;
            if (!to(s.spot, kind, s.gap || i + 1 == p.size)) return false;
        }
        return true;
    }
    template <class To>
    static bool circle_dots(const tracker::Fence& f, To&& to) noexcept {
        using Kind = ui::Track::Kind;
        constexpr int parts = 48;
        for (int i = 0; i <= parts; ++i) {
            const double turn = i * 2 * places::pi / parts, r = f.radius;
            const auto at = places::moved(f.at, r * std::cos(turn), r * std::sin(turn));
            if (!to(map::spot_of(at), i ? Kind::unsure : Kind::start, i == parts)) return false;
        }
        return true;
    }
    template <class To>
    static bool way_dots(const places::Way& w, To&& to) noexcept {
        using Kind = ui::Track::Kind;
        const bool back = w.state() == places::Way::State::following && w.guide().known;
        for (std::size_t i = 0; i < w.size(); ++i) {
            const auto& s = w[i];
            const auto kind = [&](float along) noexcept {
                return s.gap                                      ? Kind::unsure
                       : back && (along > w.along()) != w.forth() ? Kind::done
                                                                  : Kind::ahead;
            };
            // Where its owner is, the line changes.
            const bool split =
                i && back && !s.gap && w[i - 1].along < w.along() && w.along() < s.along;
            if (split && !to(map::spot_of(w.at(w.along())), kind(w.along() - 0.01f), true))
                return false;
            const bool must = split || s.gap || i + 1 == w.size();
            if (!to(s.spot, i ? kind(s.along) : Kind::start, must)) return false;
        }
        return !w.tip() || to(w.tip()->spot, Kind::ahead, true);
    }
    // Which part of a line is in the picture or just beside it.
    bool crosses(std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1, float& a,
                 float& b) const noexcept {
        constexpr std::int32_t beside = 40;
        const auto cut = [&](std::int32_t p, std::int32_t q, std::int32_t least,
                             std::int32_t most) noexcept {
            const auto d = static_cast<float>(q - p);
            if (p == q) return p >= least && p <= most;
            const float u = static_cast<float>(least - p) / d, v = static_cast<float>(most - p) / d;
            a = std::max(a, std::min(u, v));
            b = std::min(b, std::max(u, v));
            return a <= b;
        };
        return cut(x0, x1, -beside, width_ + beside) && cut(y0, y1, -beside, height_ + beside);
    }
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
    mutable Plot way_{}, theirs_{};
};

}  // namespace meshable::contacts
