#pragma once
// The paths people share (v0.1.263): the one this device tells a contact, piece
// by piece, and the ones contacts tell this device.
//
// What is told are places and times (place/path_note.hpp); everybody sees them on
// the maps they have themselves. Theirs are kept in memory only, until their
// owner keeps one on the card.
#include "../map/view.hpp"
#include "../place/path_note.hpp"
#include "../place/way.hpp"
#include "card.hpp"
#include "my_places.hpp"
#include <algorithm>
#include <cstring>
#include <iterator>

namespace meshable::contacts {

// ---- telling ----------------------------------------------------------------------------
// What is told is any row of places in the order of their times, a trail:
//     std::size_t size() const;
//     PathStep operator[](std::size_t) const;
struct PathStep {
    places::Point at{};
    std::uint32_t when{};
    bool gap{};  // how they came here is not known
    places::PathPoint point() const noexcept { return {at, when}; }
};
// The own way with the bit at its end that is not a step yet.
struct WayTrail {
    const places::Way& way;
    std::size_t size() const noexcept { return way.size() + (way.tip() ? 1u : 0u); }
    PathStep operator[](std::size_t i) const noexcept {
        const auto& s = i < way.size() ? way[i] : *way.tip();
        // An older route may have no times: then the order of its places is all
        // there is to tell.
        const bool timed = way.size() && way[0].when;
        return {s.at, timed ? s.when : places::path_text::epoch + 1 + static_cast<unsigned>(i),
                i < way.size() && s.gap};
    }
};
// Where its owner is, while no way is written down.
struct PlaceTrail {
    places::Point at{};
    std::uint32_t when{};
    std::size_t size() const noexcept { return when ? 1 : 0; }
    PathStep operator[](std::size_t) const noexcept { return {at, when, false}; }
};

// One person who is told a path (v0.1.264): by itself only what is new, about once
// a minute, and what they lack when they ask for it. So nothing goes over the air
// twice, and nobody gets a whole path who has most of it.
//
// A tracker owes its owners everything (v0.1.268; owner: "if they can't reach the
// receiver radio for a while they should send all the missing location data from the
// missing time"): begin_all(). It remembers up to which moment they have it all.
// While nobody answers it only tries now and then, with its newest place; as soon as
// somebody does, that place comes first and then what is missing, the oldest first.
class PathTelling {
public:
    static constexpr std::uint64_t gap_ms = 60000, still_ms = 15ull * 60 * 1000, near_ms = 500,
                                   far_ms = 4000, wait_ms = 180000, retry_ms = 30000;
    static constexpr float moved_m = 25;
    static constexpr unsigned answer_tries = 3;
    using Line = char (&)[places::PathNote::line_max + 1];

    // `once`: all of it, and then it is over; else what is new, on and on.
    void begin(std::uint32_t id, bool once) noexcept {
        *this = {};
        id_ = id & places::PathNote::id_max;
        once_ = once;
    }
    // `from`: they have everything up to this moment; `fresh`: or it begins there
    // for them, and nothing before it is missing.
    void begin_all(std::uint32_t id, std::uint32_t from, bool fresh) noexcept {
        begin(id, false);
        all_ = true;
        fresh_ = fresh;
        told_ = {{}, from};
    }
    // Something older than the newest place has not reached them yet.
    bool behind() const noexcept { return behind_; }
    // Nobody has answered for a while.
    bool silent() const noexcept { return fails_ >= silent_after; }
    // They were heard: now is the time for what they lack.
    void reached(std::uint64_t now) noexcept {
        if (!all_ || !fails_) return;
        fails_ = 0;
        next_ = now + near_ms;
    }
    // Whatever is newest, now.
    void urge(std::uint64_t now) noexcept {
        fresh_at_ = 0;
        if (next_ > now + far_ms) next_ = now;
    }
    std::uint32_t id() const noexcept { return id_; }
    bool once() const noexcept { return once_; }
    bool begun() const noexcept { return told_.when != 0; }
    bool over() const noexcept { return ended_; }
    bool on_air() const noexcept { return sent_.kind != Kind::none; }
    bool answering() const noexcept { return answering_ || (once_ && !ended_); }
    // Bluetooth did not reach them a moment ago: LoRa for a while, if there is.
    bool far() const noexcept { return far_ != 0; }
    const places::PathPoint& told() const noexcept { return told_; }

    // They ask for what they lack. `fresh`: for them it begins there.
    void asked(const places::PathAsk& a, bool fresh = false) noexcept {
        if (once_) return;  // they get all of it anyway
        if (all_) {         // that is where they are
            told_ = {{}, a.since};
            fresh_ = fresh;
            live_ = {};
            behind_ = true;
            fresh_at_ = next_ = 0;
            fails_ = 0;
            return;
        }
        answer_ = {{}, a.id == id_ ? a.since : 0};
        answering_ = true;
        tries_ = 0;
        next_ = 0;
    }
    // Something to say now? `gap`: how often what is new is told; `level`: of the
    // battery. Afterwards call sent() or not_now().
    template <class Trail>
    bool next(const Trail& trail, const MyPlaces& mine, std::uint64_t now, std::uint64_t gap,
              std::uint32_t level, Line line) noexcept {
        if (on_air()) {
            if (now - since_ < wait_ms) return false;
            answered(false, now);
        }
        if (ended_ || now < next_ || !trail.size()) return false;
        sent_ = {};
        if (all_) return next_of_all(trail, mine, now, gap, level, line);
        if (once_ || answering_) {
            const auto& from = once_ ? told_ : answer_;
            Piece p{};
            if (piece(trail, mine, from, once_, level, p, line)) {
                p.kind = Kind::answer;
                making_ = p;
                return true;
            }
            answering_ = false;
            if (once_) {  // nothing of it may be told
                ended_ = true;
                return false;
            }
        }
        const auto last = trail[trail.size() - 1];
        const auto since = now - fresh_at_;
        const bool still = since >= std::max(still_ms, gap) && last.when > told_.when;
        if (fresh_at_ && !still &&
            (since < gap || last.when <= told_.when || places::metres(last.at, told_.at) < moved_m))
            return false;
        // As far back as one line reaches; whoever needs more asks for it.
        for (std::size_t back :
             {std::size_t{0}, std::size_t{24}, std::size_t{12}, std::size_t{4}, std::size_t{1}}) {
            auto from = told_;
            if (back) {
                if (back >= trail.size()) continue;
                const auto before = trail[trail.size() - 1 - back];
                if (before.when <= told_.when) continue;
                from = before.point();
            }
            Piece p{};
            if (!piece(trail, mine, from, false, level, p, line)) break;
            if (!p.all && back != 1) continue;
            p.kind = Kind::news;
            making_ = p;
            return true;
        }
        next_ = now + retry_ms / 3;  // near the home there is nothing to say
        return false;
    }
    void sent(std::uint64_t now) noexcept {
        sent_ = making_;
        since_ = now;
        if (sent_.kind == Kind::news || sent_.kind == Kind::live) fresh_at_ = now ? now : 1;
    }
    void not_now(std::uint64_t now) noexcept { next_ = now + retry_ms; }
    // What became of it. `near`: over Bluetooth, where nobody has to wait.
    void answered(bool ok, std::uint64_t now, bool near = false) noexcept {
        const auto was = sent_;
        sent_ = {};
        if (was.kind == Kind::none) return;
        const bool again = !ok && near && !near_failed_;
        near_failed_ = !ok && near;
        far_ = near_failed_ ? 5 : ok && far_ ? far_ - 1 : 0;
        if (again) {  // at once the other way
            next_ = now + near_ms;
            if (was.kind == Kind::news || was.kind == Kind::live) fresh_at_ = 0;
            return;
        }
        if (all_) return answered_all(was, ok, now, near);
        next_ = now + (near ? near_ms : far_ms);
        if (was.kind == Kind::news) {
            // Not there: the next one tells of this minute, too.
            if (ok && was.to.when > told_.when) told_ = was.to;
            return;
        }
        if (!ok) {
            ++tries_;
            next_ = now + (tries_ < 10 ? tries_ : 10) * retry_ms;
            // They will ask again when they are back.
            if (!once_ && tries_ >= answer_tries) answering_ = false;
            return;
        }
        tries_ = 0;
        if (once_) {
            told_ = was.to;
            ended_ = was.all;
            return;
        }
        answer_ = was.to;
        if (!was.all) return;
        answering_ = false;
        if (was.to.when > told_.when) told_ = was.to;
    }

private:
    enum class Kind : std::uint8_t {
        none,
        news,    // what is new, and nothing is missing before it
        answer,  // a part of what they lack
        live     // the newest place alone, while more is missing
    };
    struct Piece {
        Kind kind{};
        places::PathPoint to{};  // its last place
        bool all{};              // there is nothing behind it
        std::uint32_t from{};    // what they should have before it
    };
    template <class Trail>
    bool next_of_all(const Trail& trail, const MyPlaces& mine, std::uint64_t now, std::uint64_t gap,
                     std::uint32_t level, Line line) noexcept {
        const auto size = trail.size();
        const auto last = trail[size - 1];
        if (last.when <= told_.when) {
            behind_ = false;
            return false;
        }
        const auto& known = live_.when > told_.when ? live_ : told_;
        const auto since = now - fresh_at_;
        const bool newer = last.when > known.when;
        const bool due =
            newer &&
            (!fresh_at_ || since >= std::max(still_ms, gap) ||
             (since >= gap && (!known.at.valid() || places::metres(last.at, known.at) >= moved_m)));
        if (!behind_ && !due && !fails_) return false;
        Piece p{};
        const auto take = [&](const places::PathPoint& from, Kind kind) noexcept {
            p = {};
            if (!piece(trail, mine, from, false, level, p, line)) return false;
            p.kind = kind;
            making_ = p;
            return true;
        };
        // All that they lack fits into one line, as it does nearly always.
        if (!behind_ && !fails_) {
            if (take(told_, Kind::news) && p.all) return true;
            behind_ = p.to.when != 0;
        }
        // Where it is now comes before where it was. While nobody answers it is
        // all there is to say.
        if (newer && (due || silent())) {
            const auto before = size > 1 ? trail[size - 2].point() : told_;
            if (take(before.when > told_.when ? before : told_, Kind::live)) return true;
        }
        if (take(told_, Kind::answer)) return true;
        behind_ = false;
        next_ = now + retry_ms / 3;  // near the home there is nothing to say
        return false;
    }
    void answered_all(const Piece& was, bool ok, std::uint64_t now, bool near) noexcept {
        if (!ok) {
            constexpr std::uint16_t pauses[] = {10, 30, 60, 120, 180, 300};
            next_ = now + pauses[std::min<std::size_t>(fails_, std::size(pauses) - 1)] * 1000ull;
            ++fails_;
            return;
        }
        fails_ = 0;
        next_ = now + (near ? near_ms : far_ms);
        if (was.to.when > live_.when) live_ = was.to;
        if (was.kind == Kind::live && was.from > told_.when) {
            behind_ = true;
            return;
        }
        if (was.to.when > told_.when) told_ = was.to;
        fresh_ = false;
        behind_ = !was.all;
    }
    // What comes behind `from`, as much as one line holds. False: nothing.
    template <class Trail>
    bool piece(const Trail& trail, const MyPlaces& mine, const places::PathPoint& from, bool end,
               std::uint32_t level, Piece& out, Line line) const noexcept {
        const auto size = trail.size();
        // The first one that came later.
        std::size_t i = 0;
        for (std::size_t n = size; n;) {
            const auto half = n / 2;
            if (trail[i + half].when <= from.when) {
                i += half + 1;
                n -= half + 1;
            } else {
                n = half;
            }
        }
        // Nothing within the home zone, whoever it is for.
        bool gap = from.when && !i;
        const auto hidden = [&](std::size_t k) noexcept { return mine.told(trail[k].at, 32) < 32; };
        for (; i < size && hidden(i); ++i)
            gap = true;
        if (i == size) {
            if (!end || !from.when || !from.at.valid()) return false;
            // They have it all, and learn that it was all.
            places::PathWriter w(id_, from.when, false, level);
            (void)w.add(from);
            w.end();
            out = {Kind::none, from, true};
            base::copy_text(line, w.line());
            return true;
        }
        const auto after = fresh_ && from.when == told_.when ? 0 : from.when;
        places::PathWriter w(id_, after, after && (gap || trail[i].gap), level);
        const auto add = [&](std::size_t k) noexcept {
            const auto s = trail[k];
            if (!w.add(s.point())) return false;
            out.to = s.point();
            return true;
        };
        (void)add(i);
        // The longer it is, the less exactly.
        float left = 0;
        for (auto k = i + 1; k < size && left <= 10000; ++k)
            left += places::metres(trail[k - 1].at, trail[k].at);
        const float off = left <= 3000 ? 6.0f : left <= 10000 ? 12.0f : 25.0f;
        const auto stops = [&](std::size_t k) noexcept {
            return k == size || trail[k].gap || hidden(k);
        };
        // From each place to the farthest one a straight line leads to.
        while (!stops(i + 1)) {
            auto to = i + 1;
            float far = places::metres(trail[i].at, trail[to].at);
            while (!stops(to + 1) && to - i < 48) {
                far += places::metres(trail[to].at, trail[to + 1].at);
                if (far > 1500 || !straight(trail, i, to + 1, off)) break;
                ++to;
            }
            if (!add(to)) break;
            i = to;
        }
        out.all = i + 1 == size;
        out.from = from.when;
        if (end && out.all) w.end();
        base::copy_text(line, w.line());
        return true;
    }
    template <class Trail>
    static bool straight(const Trail& t, std::size_t from, std::size_t to, float off) noexcept {
        const auto a = t[from].at, b = t[to].at;
        for (auto i = from + 1; i < to; ++i)
            if (places::beside(t[i].at, a, b) > off) return false;
        return true;
    }
    std::uint32_t id_{};
    bool once_{}, ended_{}, answering_{};
    places::PathPoint told_{}, answer_{};  // up to where they were told
    Piece making_{}, sent_{};
    std::uint64_t since_{}, next_{}, fresh_at_{};
    unsigned tries_{}, far_{};
    bool near_failed_{};
    // For those who get everything.
    static constexpr unsigned silent_after = 2;
    places::PathPoint live_{};  // the newest place they have
    unsigned fails_{};          // one after the other
    bool all_{}, behind_{}, fresh_{};
};

// ---- being told -------------------------------------------------------------------------
struct TheirPath {
    static constexpr std::size_t capacity = 512;
    struct Step {
        places::Point at{};
        map::Spot spot{};
        std::uint32_t when{};
        bool gap{};
    };
    DeviceId who{};
    std::uint32_t id{};  // 0: made of the places they told, one by one
    // All of it is here up to this moment; behind it something is missing if there
    // is something newer (v0.1.264).
    std::uint32_t complete{}, newest{};
    std::uint32_t level{};  // of their battery: percent and one
    std::size_t size{};
    bool ended{};
    std::uint64_t asked{};   // when they were asked for what is missing
    unsigned asks{};         // so often since something came of it
    float length{};          // metres
    std::uint64_t heard{};   // when the last piece came, by this device's counter
    std::uint32_t number{};  // changes with everything one could see
    std::array<Step, capacity> steps{};

    bool used() const noexcept { return size != 0; }
    bool lacks() const noexcept { return used() && complete < newest; }
    std::uint32_t since() const noexcept {
        for (std::size_t i = 0; i < size; ++i)
            if (steps[i].when) return steps[i].when;
        return 0;
    }
    // How they move, from the last places: metres a second and which way.
    // False: they stand, or that is not known.
    bool moving(float& speed, unsigned& to) const noexcept {
        if (size < 2 || ended) return false;
        const auto& last = steps[size - 1];
        std::size_t i = size - 1;
        while (i && !steps[i].gap && last.when - steps[i - 1].when <= 180 && size - i < 6)
            --i;
        if (i == size - 1 && !last.gap) --i;
        const auto& from = steps[i];
        if (!from.when || last.when <= from.when) return false;
        const float far = places::metres(from.at, last.at);
        speed = far / static_cast<float>(last.when - from.when);
        to = places::bearing(from.at, last.at);
        return far >= 15 && speed >= 0.2f && speed < 340;
    }
};

class PeoplePaths {
public:
    static constexpr std::size_t capacity = 4;
    static constexpr std::uint64_t keep_ms = 24ull * 3600 * 1000;
    enum class News : std::uint8_t { none, more, begun };

    // Pauses between questions for what is missing; the first one comes at once.
    static constexpr std::uint64_t ask_again_ms = 90000, silent_ms = 100000;

    // A piece they sent.
    News put(const DeviceId& who, const places::PathNote& n, std::uint64_t now) noexcept {
        auto& p = of(who);
        const bool fresh = !p.used() || p.id != n.id || !(p.who == who);
        if (fresh) {
            begin(p, who, n.id);
            if (wanted_.who == who) p.complete = wanted_.since;
            wanted_ = {};
        }
        const auto last = n.points[n.size - 1].when;
        p.heard = now;
        p.level = n.level;
        if (n.last) p.ended = true;
        if (!fresh && last <= p.complete) {
            ++p.number;
            return News::none;  // an old one, or the same again
        }
        const bool joins = n.after <= p.complete;
        put_in(p, n, joins);
        if (joins) {
            p.complete = last;
            p.asks = 0;
            // The answer is on its way.
            if (p.asked) p.asked = now;
        }
        if (last > p.newest) p.newest = last;
        measure(p);
        ++p.number;
        return fresh ? News::begun : News::more;
    }
    // Is it time to ask them for what is missing? `looking`: their path is being
    // looked at; without that they are asked a few times only.
    bool ask_due(const TheirPath& p, bool looking, std::uint64_t now) const noexcept {
        if (!p.lacks() || !p.id || (!looking && p.asks >= 3)) return false;
        return !p.asked || now - p.asked >= ask_again_ms * (p.asks < 5 ? p.asks + 1 : 6);
    }
    // Somebody opens their path: what is new since it was closed? False: they told
    // something just now, or there is nothing to come.
    bool ask_on_open(const TheirPath& p, std::uint64_t now) const noexcept {
        return p.used() && p.id && !p.ended && now - p.heard >= silent_ms &&
               (!p.asked || now - p.asked >= silent_ms);
    }
    // `since`: older things are not wanted, and so they are not missing.
    void asked(const DeviceId& who, std::uint32_t since, std::uint64_t now) noexcept {
        for (auto& p : paths_)
            if (p.used() && p.who == who) {
                p.asked = now ? now : 1;
                ++p.asks;
                if (!p.complete) p.complete = since;
                return;
            }
        wanted_ = {who, since};
    }
    // A place somebody told in the usual way: a path comes of it, too.
    void put(const DeviceId& who, places::Point at, std::uint32_t when,
             std::uint64_t now) noexcept {
        const auto* known = find(who);
        if (!at.valid() || (known && known->id && !known->ended && now - known->heard < 1800000))
            return;
        auto& p = of(who);
        if (!p.used() || !(p.who == who) || p.id) begin(p, who, 0);
        if (p.size) {
            const auto& last = p.steps[p.size - 1];
            if (last.when && when && when < last.when) return;
            if (places::metres(last.at, at) < 30) {
                p.heard = now;
                return;
            }
        }
        push(p, at, when, p.size && now - p.heard > 3600000);
        p.heard = now;
        ++p.number;
    }
    const TheirPath* find(const DeviceId& who) const noexcept {
        for (const auto& p : paths_)
            if (p.used() && p.who == who) return &p;
        return nullptr;
    }
    const TheirPath& operator[](std::size_t i) const noexcept { return paths_[i]; }
    // The one heard of last; null: there is none to be seen.
    const TheirPath* latest() const noexcept {
        const TheirPath* to = nullptr;
        for (const auto& p : paths_)
            if (p.size >= 2 && (!to || p.heard > to->heard)) to = &p;
        return to;
    }
    void forget(const DeviceId& who) noexcept {
        for (auto& p : paths_)
            if (p.who == who) p.size = 0;
    }
    void service(std::uint64_t now) noexcept {
        for (auto& p : paths_)
            if (p.used() && now - p.heard > keep_ms) p.size = 0;
    }

private:
    // Theirs, a free one, or the one not heard of for the longest time.
    TheirPath& of(const DeviceId& who) noexcept {
        TheirPath* to = &paths_[0];
        for (auto& p : paths_) {
            if (p.used() && p.who == who) return p;
            if (to->used() && (!p.used() || p.heard < to->heard)) to = &p;
        }
        return *to;
    }
    static void begin(TheirPath& p, const DeviceId& who, std::uint32_t id) noexcept {
        p.who = who;
        p.id = id;
        p.complete = p.newest = p.level = 0;
        p.asked = p.asks = 0;
        p.size = 0;
        p.ended = false;
        p.length = 0;
        ++p.number;
    }
    static void push(TheirPath& p, places::Point at, std::uint32_t when, bool gap) noexcept {
        if (p.size == p.steps.size()) thin(p);
        if (p.size) p.length += places::metres(p.steps[p.size - 1].at, at);
        p.steps[p.size++] = {at, map::spot_of(at), when, gap && p.size};
    }
    // What was there behind the moment it goes on from, up to its last place, is
    // told anew; what is newer than that stays behind it.
    static void put_in(TheirPath& p, const places::PathNote& n, bool joins) noexcept {
        while (p.size + n.size > p.steps.size())
            thin(p);
        const auto last = n.points[n.size - 1].when;
        std::size_t from = p.size;
        while (from && p.steps[from - 1].when > n.after)
            --from;
        std::size_t to = from;
        while (to < p.size && p.steps[to].when <= last)
            ++to;
        const auto rest = p.size - to;
        auto* s = p.steps.data();  // both may be the very end
        std::memmove(s + from + n.size, s + to, rest * sizeof *s);
        for (std::size_t i = 0; i < n.size; ++i)
            p.steps[from + i] = {
                n.points[i].at, map::spot_of(n.points[i].at), n.points[i].when,
                !i && from && (n.gap || !joins) && (n.gap || p.steps[from - 1].when != n.after)};
        if (rest) p.steps[from + n.size].gap = true;
        p.size = from + n.size + rest;
    }
    static void measure(TheirPath& p) noexcept {
        p.length = 0;
        for (std::size_t i = 1; i < p.size; ++i)
            p.length += places::metres(p.steps[i - 1].at, p.steps[i].at);
    }
    // Every second place of the older half goes; the length stays as walked.
    static void thin(TheirPath& p) noexcept {
        const auto size = p.size;
        std::size_t to = 1;
        for (std::size_t i = 1; i < p.size; ++i) {
            const bool out = i % 2 && i < p.size / 2 && !p.steps[i].gap && !p.steps[i + 1].gap;
            if (!out) p.steps[to++] = p.steps[i];
        }
        p.size = to;
        if (to < size) return;
        // Nothing but gaps: then the oldest go.
        const auto out = size / 4;
        std::memmove(&p.steps[0], &p.steps[out], (size - out) * sizeof p.steps[0]);
        p.size = size - out;
        p.steps[0].gap = false;
    }
    std::array<TheirPath, capacity> paths_{};
    struct {
        DeviceId who{};
        std::uint32_t since{};
    } wanted_{};
};

}  // namespace meshable::contacts
