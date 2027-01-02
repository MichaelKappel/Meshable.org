#pragma once
// The trackers this device is an owner of (v0.1.264): what they last said of
// themselves, and what is on its way to them. They have no screen; everything
// about them is seen and set here (tracker/talk.hpp has the words).
#include "../tracker/talk.hpp"
#include "book.hpp"

namespace meshable::contacts {

struct TrackerView {
    DeviceId who{};
    tracker::State state{};
    std::uint64_t heard{};  // when it said so; 0: never since this device is on
    tracker::Routes routes{};
    bool listed{};
    // What it was asked, until it answers.
    tracker::Line order{};
    bool waiting{}, failed{};
    unsigned tries{};
    std::uint32_t token{};
    std::uint64_t next{};
    std::uint32_t giving{};  // a route that is to come over Bluetooth now
    bool used() const noexcept { return !is_zero(who); }
    // What it was asked for last and cannot do.
    tracker::Kind sorry{};
    // It saves its battery and is deaf now: it gets this at its next word.
    bool held{};
    std::uint32_t news{};  // the number of the last one that was told
    std::uint64_t word{};  // when anything was heard of it; 0: not since this device is on
    bool lost{};           // its owner was told that it is out of reach
    unsigned called{};     // so often since then, to see whether it is back
    std::uint64_t call_at{};

    // Its alarm (v0.1.268). It waits beside the other orders until it is heard.
    enum class Alarm : std::uint8_t { none, wanted, rings, stopping, old };
    Alarm alarm{};
    unsigned alarm_tries{};
    std::uint32_t alarm_token{};
    std::uint64_t alarm_next{}, alarm_since{}, alarm_until{};
    // One without a screen, or a device that is used as one now.
    bool tracks() const noexcept { return heard && (!state.lent || state.profile.track); }
};

class Trackers {
public:
    static constexpr std::size_t capacity = 4;
    static constexpr std::uint64_t answer_ms = 25000, busy_ms = 1000,
                                   nap_ms = 45ull * 60 * 1000;  // it wakes every half hour
    static constexpr unsigned tries_max = 4;
    // An alarm: how long it rings at a time, how often and for how long one tries.
    static constexpr std::uint32_t alarm_s = 300;
    static constexpr std::uint64_t alarm_again_ms = 120000, alarm_for_ms = 12ull * 3600 * 1000;

    const TrackerView* find(const DeviceId& who) const noexcept {
        for (const auto& t : all_)
            if (t.used() && t.who == who) return &t;
        return nullptr;
    }
    TrackerView& of(const DeviceId& who) noexcept {
        for (auto& t : all_)
            if (t.used() && t.who == who) return t;
        TrackerView* to = &all_[0];
        for (auto& t : all_)
            if (!t.used() || (to->used() && t.heard < to->heard)) to = &t;
        *to = {};
        to->who = who;
        return *to;
    }
    void forget(const DeviceId& who) noexcept {
        for (auto& t : all_)
            if (t.used() && t.who == who) t = {};
    }
    // `not_before`: it is not ready for more yet.
    void order(const DeviceId& who, const tracker::Line& l, std::uint64_t not_before = 0) noexcept {
        auto& t = of(who);
        t.order = l;
        t.waiting = true;
        t.failed = t.held = false;
        t.sorry = {};
        t.tries = 0;
        t.next = not_before;
        t.token = 0;
    }
    // It rings as soon as it hears this, or is quiet again.
    void ring(const DeviceId& who, bool on, std::uint64_t now) noexcept {
        auto& t = of(who);
        using A = TrackerView::Alarm;
        const bool never = t.alarm == A::wanted && !t.alarm_tries;
        t.alarm = on ? A::wanted : never ? A::none : A::stopping;
        t.alarm_tries = 0;
        t.alarm_token = 0;
        t.alarm_next = now;
        t.alarm_since = now;
    }
    // Anything of it was heard.
    void word(const DeviceId& who, std::uint64_t now) noexcept {
        auto& t = of(who);
        t.word = now ? now : 1;
        t.called = 0;
        t.call_at = 0;
        // Now it can hear, too.
        if (t.alarm_tries >= tries_max) {
            t.alarm_tries = tries_max - 1;
            t.alarm_next = now + 300;
        }
    }
    // `send(who, line, tries)` returns a token, or 0 when it is not possible now.
    template <class Send>
    void service(std::uint64_t now, Send&& send) noexcept {
        for (auto& t : all_)
            if (t.used()) ring(t, now, send);
        for (auto& t : all_) {
            if (!t.used() || !t.waiting || now < t.next) continue;
            if (t.tries == tries_max) {
                if (t.state.profile.saver && !t.held) {
                    t.held = true;
                    t.next = now + nap_ms;
                    continue;
                }
                t.waiting = t.held = false;
                t.failed = true;
                continue;
            }
            tracker::LineText text;
            t.token = tracker::write(t.order, text) ? send(t.who, text, t.tries) : 0;
            t.next = now + (t.token ? answer_ms : busy_ms);
            // While nothing can be sent at all, it gives up later.
            busy_ = t.token ? 0 : busy_ + 1;
            if (t.token || busy_ % 15 == 0) ++t.tries;
        }
    }
    // It did not arrive: the other way at once.
    void answered(std::uint32_t token, bool ok, std::uint64_t now) noexcept {
        for (auto& t : all_) {
            if (t.used() && token && t.alarm_token == token) {
                t.alarm_token = 0;
                // It says what it does; that comes in a moment.
                if (!ok && t.alarm_tries < tries_max) t.alarm_next = now + 500;
            }
            if (!t.used() || !t.waiting || !token || t.token != token) continue;
            if (!ok) t.next = now + 500;
            // It says nothing more after that.
            if (ok && t.order.kind == tracker::Kind::leave) t.waiting = false;
        }
    }
    // One that was told that this device leaves it, or cannot be told.
    const TrackerView* left() const noexcept {
        for (const auto& t : all_)
            if (t.used() && t.order.kind == tracker::Kind::leave && !t.waiting) return &t;
        return nullptr;
    }
    // A line from one of them. True: something to be seen has changed.
    bool said(const DeviceId& who, const tracker::Line& l, std::uint64_t now) noexcept {
        using tracker::Kind;
        auto& t = of(who);
        if (t.waiting && t.held) {  // it is awake
            t.held = false;
            t.tries = 0;
            t.next = now + 300;
        }
        tracker::State s{};
        tracker::Routes r{};
        const auto over = [&](std::initializer_list<Kind> kinds) noexcept {
            for (const auto k : kinds)
                if (t.waiting && t.order.kind == k) t.waiting = t.failed = false;
        };
        if (tracker::take(l, s)) {
            using A = TrackerView::Alarm;
            t.state = s;
            t.heard = now ? now : 1;
            if (s.rings && t.alarm != A::stopping) {
                if (t.alarm != A::rings) t.alarm_until = now + alarm_s * 1000ull;
                t.alarm = A::rings;
            } else if (!s.rings && t.alarm != A::wanted) {
                t.alarm = A::none;
            }
            over({Kind::look, Kind::set, Kind::name, Kind::fence});
        } else if (tracker::take(l, r)) {
            // The rows behind the ones that are there, or all of them anew.
            if (!r.from || r.from > t.routes.size) {
                t.routes = r;
            } else {
                t.routes.all = r.all;
                t.routes.size = r.from;
                for (std::size_t i = 0; i < r.size && t.routes.size < tracker::Routes::most; ++i)
                    t.routes.at[t.routes.size++] = r.at[i];
            }
            t.listed = true;
            over({Kind::list});
        } else if (l.kind == Kind::giving) {
            t.giving = l.at(0);
            over({Kind::give});
        } else if (l.kind == Kind::done || l.kind == Kind::sorry) {
            const auto what = static_cast<Kind>(l.at(0));
            if (what == Kind::alarm) {  // its program is from before v0.1.268
                t.alarm = TrackerView::Alarm::old;
                return true;
            }
            if (l.kind == Kind::sorry) t.sorry = what;
            over({what});
            if (what == Kind::clear) {
                t.listed = false;
                t.routes = {};
            }
        } else {
            return false;
        }
        return true;
    }

private:
    template <class Send>
    void ring(TrackerView& t, std::uint64_t now, Send&& send) noexcept {
        using A = TrackerView::Alarm;
        if (t.alarm == A::rings && now >= t.alarm_until) t.alarm = A::none;
        const bool on = t.alarm == A::wanted;
        if (!on && t.alarm != A::stopping) return;
        // An alarm that nobody could stop has ended by itself meanwhile.
        if (now - t.alarm_since > (on ? alarm_for_ms : alarm_s * 1000ull)) {
            t.alarm = A::none;
            return;
        }
        if (now < t.alarm_next) return;
        auto l = tracker::line(tracker::Kind::alarm);
        (void)l.add(on ? alarm_s : 0);
        tracker::LineText text;
        t.alarm_token = tracker::write(l, text) ? send(t.who, text, t.alarm_tries) : 0;
        if (!t.alarm_token) {
            t.alarm_next = now + busy_ms;
            return;
        }
        ++t.alarm_tries;
        t.alarm_next = now + (t.alarm_tries < tries_max ? answer_ms : alarm_again_ms);
    }
    std::array<TrackerView, capacity> all_{};
    unsigned busy_{};
};

}  // namespace meshable::contacts
