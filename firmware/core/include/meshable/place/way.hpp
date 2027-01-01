#pragma once
// The way somebody walked, and the way back along it (v0.1.260).
//
// Turned on by its owner, it takes the places the GPS receiver hears and keeps
// the ones that matter: where the way bends, and one every hundred metres. Then
// it leads along them, back to the start or to the other end: how far it still
// is, which way to go now, when to turn, and whether the way was left.
//
// Nothing here is guessed to be shorter. A loop is walked back as a loop, unless
// its owner takes the short cut: two legs of a mountain path may be ten metres
// apart and a cliff between them.
//
// This is arithmetic only. way_file.hpp keeps it on the card.
#include "../clock/nmea.hpp"
#include "../map/view.hpp"
#include <algorithm>
#include <array>
#include <cstring>

namespace meshable::places {

// Metres north and east of a place nearby: a float is exact enough for them.
struct Flat {
    float x{}, y{};
    float length() const noexcept { return std::sqrt(x * x + y * y); }
};
class Around {
public:
    explicit Around(Point middle) noexcept
        : middle_(middle),
          east_(std::max(std::cos(static_cast<float>(middle.lat) * radians), 0.01f) * north) {}
    Flat operator()(Point p) const noexcept {
        std::int64_t lon = std::int64_t{p.lon} - middle_.lon;
        lon += lon > 1800000000 ? -3600000000 : lon < -1800000000 ? 3600000000 : 0;
        return {static_cast<float>(lon) * east_,
                static_cast<float>(std::int64_t{p.lat} - middle_.lat) * north};
    }

private:
    static constexpr float radians = static_cast<float>(to_radians),
                           north = static_cast<float>(earth_m * to_radians);
    Point middle_;
    float east_;
};
inline float metres(Point a, Point b) noexcept {
    return Around{a}(b).length();
}
// How far the middle of `Around` is from the line a to b, and at which part.
struct Near {
    float off{}, part{};
};
inline Near from_line(Flat a, Flat b) noexcept {
    const float dx = b.x - a.x, dy = b.y - a.y, all = dx * dx + dy * dy;
    const float t = all > 0 ? std::max(0.0f, std::min(1.0f, -(a.x * dx + a.y * dy) / all)) : 0;
    return {Flat{a.x + t * dx, a.y + t * dy}.length(), t};
}
// Metres from p to the straight line from a to b.
inline float beside(Point p, Point a, Point b) noexcept {
    const Around here{p};
    return from_line(here(a), here(b)).off;
}
// From north over east, 0 to 359.
inline unsigned heading(Flat to) noexcept {
    const float at = std::atan2(to.x, to.y) * (180 / static_cast<float>(pi));
    return static_cast<unsigned>(std::lround(at + 360)) % 360;
}

class Way {
public:
    // 4,096 bends are more than a day on foot. A longer way loses the ones that
    // matter least, never its ends.
    static constexpr std::size_t capacity = 4096;
    static constexpr float each_m = 100, bend_m = 2.5f;

    struct Step {
        Point at{};
        map::Spot spot{};      // the same for the map: that arithmetic is slow
        float along{};         // metres from the start, as walked
        std::uint32_t when{};  // seconds since 1970; 0: the clock was not set
        bool gap{};            // nothing was heard between the step before and this
        bool kept{};           // way_file.hpp: it is on the card
    };
    enum class State : std::uint8_t {
        none,
        recording,
        stopped,
        following  // back to the start, or on to the end: forth()
    };
    enum class Event : std::uint8_t {
        none,
        astray,   // has left the way
        back_on,  // is on it again
        turned,   // walks it in the wrong direction
        arrived
    };
    // What to do now, while following.
    struct Guide {
        bool known{};   // a place came since
        bool on{};      // on the way; else `to` leads to it
        bool turned{};  // away from the goal
        bool gap{};     // this part was not heard: a straight line
        bool arrived{};
        float left{};   // metres to the goal, along the way
        float off{};    // metres from the way
        unsigned to{};  // which way to go, in degrees
        int turn{};     // the next bend: -1 left, 1 right, 0 none for a while
        float turn_in{};
    };

    // ---- the owner's wishes -------------------------------------------------------
    // `id`: a number nobody else's way has.
    void start(std::uint32_t id, std::uint64_t now) noexcept {
        clear();
        id_ = id ? id : 1;
        state_ = State::recording;
        anew(now);
    }
    void stop() noexcept {
        fix_tip();
        if (state_ != State::none) enter(size_ ? State::stopped : State::none);
    }
    // Goes on where it is. After walking part of the way back the rest of it is
    // left out, and it is a new way: `id`.
    void go_on(std::uint32_t id, std::uint64_t now) noexcept {
        if (state_ == State::none || state_ == State::recording) return;
        const bool part = placed_ && !forth_ && guide_.known && along_ + 1 < length();
        if (part) cut(along_);
        if (part || copy_) {
            id_ = id ? id : 1;
            copy_ = false;
            name_[0] = 0;
            ++shape_;
        }
        anew(now);
        enter(State::recording);
    }
    void follow(bool forth) noexcept {
        fix_tip();
        if (size_ < 2) return;
        // From where the recording ended, else from wherever its owner is.
        placed_ = state_ == State::recording && !forth;
        along_ = placed_ ? length() : 0;
        forth_ = forth;
        guide_ = {};
        guide_.left = left();
        least_ = guide_.left;
        elsewhere_ = astray_ = 0;
        was_ = {};
        enter(State::following);
    }
    void forget() noexcept { clear(); }

    // ---- what the receiver heard --------------------------------------------------
    // Every new place, with the time of day if it is known.
    Event take(const clocks::Fix& fix, std::uint64_t now, std::uint32_t when) noexcept {
        if (!fix.at.valid()) return Event::none;
        if (state_ == State::recording) record(fix, now, when);
        if (state_ == State::following) return lead(fix);
        return Event::none;
    }

    // ---- what there is ------------------------------------------------------------
    State state() const noexcept { return state_; }
    bool running() const noexcept {
        return state_ == State::recording || (state_ == State::following && !guide_.arrived);
    }
    bool forth() const noexcept { return forth_; }
    std::uint32_t id() const noexcept { return id_; }
    std::size_t size() const noexcept { return size_; }
    const Step& operator[](std::size_t i) const noexcept { return steps_[i]; }
    // With the last bit, which is not a step yet.
    float length() const noexcept {
        return size_ ? steps_[size_ - 1].along + (tip_.at.valid() ? tip_.along : 0) : 0;
    }
    const Step* tip() const noexcept { return tip_.at.valid() ? &tip_ : nullptr; }
    const Guide& guide() const noexcept { return guide_; }
    float along() const noexcept { return along_; }
    // Seconds from the first step to the last, 0 if that is not known.
    std::uint32_t seconds() const noexcept {
        const auto last = tip_.at.valid() && tip_.when ? tip_.when : size_ ? last_when() : 0;
        const auto first = size_ ? steps_[0].when : 0;
        return first && last > first ? last - first : 0;
    }
    // Changes with everything one could see.
    std::uint32_t number() const noexcept { return number_; }
    // Changes when what the card has is not a part of this any more.
    std::uint32_t shape() const noexcept { return shape_; }
    // Where the way is at so many metres.
    Point at(float along) const noexcept {
        if (!size_) return {};
        const auto i = after(along);
        if (!i) return steps_[0].at;
        if (i == size_) return tip_.at.valid() && along >= length() ? tip_.at : steps_[i - 1].at;
        return between(i, along);
    }

    // What it is called, on the card, too. Empty: nothing yet.
    static constexpr std::size_t name_max = 40;
    const char* name() const noexcept { return name_; }
    void call(const char* name) noexcept {
        std::size_t n = 0;
        for (; *name && n < name_max; ++name)
            // What a file name may have on any computer.
            if (static_cast<unsigned char>(*name) >= ' ' && !std::strchr("\"*/:<>?\\|&", *name))
                name_[n++] = *name;
        while (n && (name_[n - 1] == ' ' || name_[n - 1] == '.'))
            --n;
        name_[n] = 0;
    }
    // One of the ways kept on the card, not one that is being made.
    bool copy() const noexcept { return copy_; }
    void mark_copy() noexcept { copy_ = true; }

    // ---- from and to the card (way_file.hpp) --------------------------------------
    void load_begin(std::uint32_t id, bool copy) noexcept {
        clear();
        id_ = id ? id : 1;
        copy_ = copy;
    }
    void load(Point at, std::uint32_t when, bool gap) noexcept {
        if (!at.valid()) return;
        push(at, when, gap && size_);
        steps_[size_ - 1].kept = !copy_;
    }
    void load_end(State state, bool forth, std::uint64_t now) noexcept {
        if (size_ < 2 && state == State::following) state = State::stopped;
        anew(now);
        state_ = size_ || state == State::recording ? State::stopped : State::none;
        if (state == State::following)
            follow(forth);
        else if (state == State::recording)
            enter(State::recording);
        ++number_;
    }
    // It goes on (v0.1.263): somebody walks ahead and tells their path. Who had
    // come to its end is led on.
    void more(Point at, std::uint32_t when, bool gap) noexcept {
        if (state_ == State::recording || !size_) return;
        load(at, when, gap);
        guide_.arrived = false;
        guide_.left = left();
        ++number_;
    }
    // The first step the card does not have; size(): none.
    std::size_t unkept() const noexcept {
        auto i = size_;
        while (i && !steps_[i - 1].kept)
            --i;
        return i;
    }
    void keep(std::size_t from, std::size_t to) noexcept {
        for (auto i = from; i < to && i < size_; ++i)
            steps_[i].kept = true;
    }
    void keep_nothing() noexcept {
        for (std::size_t i = 0; i < size_; ++i)
            steps_[i].kept = false;
    }

private:
    void clear() noexcept {
        size_ = 0;
        tip_ = {};
        wild_ = {};
        guide_ = {};
        state_ = State::none;
        forth_ = placed_ = false;
        copy_ = false;
        name_[0] = 0;
        id_ = 0;
        along_ = 0;
        ++number_;
        ++shape_;
    }
    void enter(State s) noexcept {
        state_ = s;
        ++number_;
    }

    // Recording begins, or goes on after a while in which nobody listened.
    void anew(std::uint64_t now) noexcept {
        heard_ = now;
        fresh_ = true;
        placed_ = false;
        wild_ = {};
    }

    // ---- recording ------------------------------------------------------------------
    static Step step_at(Point at, std::uint32_t when) noexcept {
        Step s{};
        s.at = at;
        s.spot = map::spot_of(at);
        s.when = when;
        return s;
    }
    void push(Point at, std::uint32_t when, bool gap) noexcept {
        if (size_ == capacity) thin();
        auto s = step_at(at, when);
        s.gap = gap;
        s.along = size_ ? steps_[size_ - 1].along + metres(steps_[size_ - 1].at, at) : 0;
        steps_[size_++] = s;
    }
    void fix_tip() noexcept {
        if (!tip_.at.valid()) return;
        const auto t = tip_;
        tip_ = {};
        push(t.at, t.when, false);
        ++number_;
    }
    void record(const clocks::Fix& fix, std::uint64_t now, std::uint32_t when) noexcept {
        if (fix.about_m > (size_ ? 60 : 40)) return;
        if (!size_) {
            push(fix.at, when, false);
            heard_ = now;
            fresh_ = false;
            ++number_;
            return;
        }
        const auto last = tip_.at.valid() ? tip_.at : steps_[size_ - 1].at;
        const auto silent = static_cast<float>(now - heard_) / 1000;
        const float far = metres(last, fix.at), about = std::max<float>(fix.about_m, 5),
                    speed = fix.speed_cm / 100.0f;
        // Farther than anybody gets in that time: a reflection from a house or a
        // rock, unless the next place agrees with it.
        if (!fresh_ && far > (2 * speed + 10) * std::max(silent, 1.0f) + 3 * about + 30 &&
            !(wild_.valid() && metres(wild_, fix.at) < 2 * speed + 3 * about + 10)) {
            wild_ = fix.at;
            return;
        }
        wild_ = {};
        heard_ = now;
        // Who stands still wanders on the map all the same.
        const float least = std::max(10.0f, about);
        if (far < least || (speed < 0.4f && far < 3 * least)) return;
        ++number_;
        const bool unheard = (silent > 60 && far > each_m) || (fresh_ && far > 3 * least);
        fresh_ = false;
        if (unheard) {
            fix_tip();
            push(fix.at, when, true);
            return;
        }
        const auto& from = steps_[size_ - 1].at;
        if (tip_.at.valid() && (metres(from, fix.at) > each_m || bends(from, tip_.at, fix.at)))
            fix_tip();
        tip_ = step_at(fix.at, when);
        tip_.along = metres(steps_[size_ - 1].at, fix.at);
    }
    // Whether b matters between a and c.
    static bool bends(Point a, Point b, Point c) noexcept { return beside(b, a, c) > bend_m; }
    // Leaves out a quarter: always the ones nearest to the line of their
    // neighbours, never two beside each other at once. `along` stays as walked.
    void thin() noexcept {
        const auto wanted = capacity * 3 / 4;
        for (float limit = bend_m; size_ > wanted; limit *= 2) {
            std::size_t to = 1;
            bool left_out = false;
            for (std::size_t i = 1; i < size_; ++i) {
                const auto& s = steps_[i];
                const bool out = !left_out && i + 1 < size_ && !s.gap && !steps_[i + 1].gap &&
                                 size_ - i + to > wanted &&
                                 beside(s.at, steps_[to - 1].at, steps_[i + 1].at) < limit;
                left_out = out;
                if (!out) steps_[to++] = s;
            }
            size_ = to;
        }
    }
    void cut(float along) noexcept {
        const auto i = after(along);
        if (i && i < size_) {
            const auto at = between(i, along);
            const auto when = steps_[i].when;
            const bool gap = steps_[i].gap;
            size_ = i;
            if (metres(steps_[i - 1].at, at) > 1) push(at, when, gap);
        }
        ++shape_;
        ++number_;
    }

    // ---- following --------------------------------------------------------------------
    // The first step at or beyond so many metres; size_: the way ends before.
    std::size_t after(float along) const noexcept {
        std::size_t lo = 0, hi = size_;
        while (lo < hi) {
            const auto mid = (lo + hi) / 2;
            if (steps_[mid].along < along)
                lo = mid + 1;
            else
                hi = mid;
        }
        return lo;
    }
    Point between(std::size_t i, float along) const noexcept {
        const auto &a = steps_[i - 1], &b = steps_[i];
        const float all = b.along - a.along, t = all > 0 ? (along - a.along) / all : 0;
        std::int64_t lon = std::int64_t{b.at.lon} - a.at.lon;
        lon += lon > 1800000000 ? -3600000000 : lon < -1800000000 ? 3600000000 : 0;
        lon = a.at.lon + static_cast<std::int64_t>(static_cast<double>(lon) * t);
        lon += lon > 1800000000 ? -3600000000 : lon < -1800000000 ? 3600000000 : 0;
        return {static_cast<std::int32_t>(
                    a.at.lat + static_cast<std::int64_t>(
                                   static_cast<double>(std::int64_t{b.at.lat} - a.at.lat) * t)),
                static_cast<std::int32_t>(lon)};
    }
    struct Found {
        float off{1e12f}, along{};
        std::size_t to{};  // the step this piece ends at
    };
    // The nearest part of the way between two distances.
    Found nearest(Point p, float from, float to) const noexcept {
        Found best;
        const Around here{p};
        auto i = std::max<std::size_t>(after(from), 1);
        if (i >= size_) i = size_ - 1;
        auto a = here(steps_[i - 1].at);
        for (; i < size_ && (steps_[i - 1].along <= to || best.to == 0); ++i) {
            const auto b = here(steps_[i].at);
            const auto n = from_line(a, b);
            const auto &s = steps_[i - 1], &e = steps_[i];
            const float along =
                std::max(from, std::min(to, s.along + n.part * (e.along - s.along)));
            if (n.off < best.off) best = {n.off, along, i};
            a = b;
        }
        return best;
    }
    // Where on the whole way this is. Where it passes the same spot twice, the
    // time that is farther from the goal: then nothing is left out.
    Found anywhere(Point p) const noexcept {
        const float limit = nearest(p, 0, length()).off + 10;
        const Around here{p};
        Found chosen, pass;
        auto a = here(steps_[0].at);
        for (std::size_t i = 1; i <= size_; ++i) {
            Near n{1e12f, 0};
            if (i < size_) {
                const auto b = here(steps_[i].at);
                n = from_line(a, b);
                a = b;
            }
            if (n.off <= limit) {
                const auto &s = steps_[i - 1], &e = steps_[i];
                if (n.off < pass.off) pass = {n.off, s.along + n.part * (e.along - s.along), i};
            } else if (pass.to) {
                if (!chosen.to || !forth_) chosen = pass;
                pass = {};
            }
        }
        return chosen;
    }
    float left() const noexcept { return forth_ ? length() - along_ : along_; }

    Event lead(const clocks::Fix& fix) noexcept {
        if (guide_.arrived) return Event::none;
        const float about = std::max<float>(fix.about_m, 5);
        // How far off still counts as on it.
        float near = std::max(25.0f, std::min(80.0f, 2.5f * about));
        const float moved = was_.valid() ? metres(was_, fix.at) : 0;
        was_ = fix.at;
        const bool first = !guide_.known;
        guide_.known = true;
        // On from where it was, no farther than somebody can have come: on a path
        // with hairpin bends the next leg may be nearer than this one.
        Found here{};
        if (placed_) {
            const float reach = 2 * moved + 30;
            here =
                nearest(fix.at, std::max(0.0f, along_ - reach), std::min(length(), along_ + reach));
        }
        if (!placed_ || here.off > near) {
            // Another part of the way: after a short cut, or where it begins.
            const auto any = anywhere(fix.at);
            elsewhere_ = any.off <= near ? elsewhere_ + 1 : 0;
            if (!placed_ || elsewhere_ >= 3) {
                here = any;
                if (any.off <= near) {
                    placed_ = true;
                    along_ = any.along;
                    least_ = left();
                }
                elsewhere_ = 0;
            } else if (here.off > any.off) {
                here.off = any.off;  // so far away, and it is there
                here.along = any.along;
                here.to = any.to;
            }
        } else {
            elsewhere_ = 0;
        }
        guide_.gap = here.to && steps_[here.to].gap;
        // What was not heard is a straight line, which nobody walked.
        if (guide_.gap)
            near = std::max(near, (steps_[here.to].along - steps_[here.to - 1].along) / 2);
        const bool on = here.off <= near;
        if (on) along_ = here.along;
        guide_.off = here.off;
        guide_.left = left();
        ++number_;
        // At the goal, and not only passing it on the way there.
        if (on && guide_.left <= std::max(20.0f, about) &&
            metres(fix.at, at(forth_ ? length() : 0)) <= std::max(25.0f, 1.5f * about)) {
            guide_.arrived = guide_.on = true;
            guide_.turned = false;
            guide_.turn = 0;
            return Event::arrived;
        }
        const Around me{fix.at};
        if (!on) {
            guide_.to = heading(me(at(here.along)));
            guide_.turn = 0;
            guide_.turned = false;
            // One place beside the way is no news; three are.
            astray_ = std::min(astray_ + 1, 3u);
            const bool was = guide_.on;
            if (astray_ >= 3 || first) guide_.on = false;
            return was && !guide_.on ? Event::astray : Event::none;
        }
        const bool back = !guide_.on && !first;
        astray_ = 0;
        guide_.on = true;
        // Far enough ahead that a place a few metres off does not turn it round.
        guide_.to = heading(me(ahead(std::max(25.0f, 2 * about))));
        look_ahead();
        least_ = std::min(least_, guide_.left);
        if (!guide_.turned) {
            worst_ = guide_.left;
            guide_.turned = guide_.left > least_ + 50;
            if (guide_.turned) return Event::turned;
        } else if (guide_.left < worst_ - 15) {
            least_ = guide_.left;  // turned round: all is well at once
            guide_.turned = false;
        } else {
            worst_ = std::max(worst_, guide_.left);
        }
        return back ? Event::back_on : Event::none;
    }
    // So many metres further towards the goal.
    Point ahead(float m) const noexcept {
        return at(std::max(0.0f, std::min(length(), along_ + (forth_ ? m : -m))));
    }
    // The next real bend within a kilometre: where 30 metres of the way point 45
    // degrees or more away from the 30 before.
    void look_ahead() noexcept {
        constexpr float piece = 30;
        guide_.turn = 0;
        guide_.turn_in = 0;
        const float end = std::min(guide_.left - piece, 1000.0f);
        Point a = ahead(0), b = ahead(piece);
        int before = static_cast<int>(heading(Around{a}(b)));
        for (float m = piece; m <= end; m += piece / 2) {
            const auto from = ahead(m), to = ahead(m + piece);
            const int now = static_cast<int>(heading(Around{from}(to)));
            const int by = (now - before + 540) % 360 - 180;
            if (by >= 45 || by <= -45) {
                guide_.turn = by < 0 ? -1 : 1;
                guide_.turn_in = m;
                return;
            }
            // A long curve is no bend: follow it.
            if (m > 2 * piece) before = before + by / 4;
        }
    }
    std::uint32_t last_when() const noexcept {
        for (auto i = size_; i-- > 0;)
            if (steps_[i].when) return steps_[i].when;
        return 0;
    }

    std::array<Step, capacity> steps_{};
    std::size_t size_{};
    Step tip_{};  // since the last step the way was straight up to here
    Point wild_{}, was_{};
    std::uint64_t heard_{};
    State state_{State::none};
    bool forth_{};
    bool placed_{};  // it is known where on the way its owner is
    bool fresh_{};   // nobody listened before the next place
    float along_{}, least_{}, worst_{};
    unsigned elsewhere_{}, astray_{};
    std::uint32_t id_{}, number_{}, shape_{};
    char name_[name_max + 1]{};
    bool copy_{};
    Guide guide_{};
};

}  // namespace meshable::places
