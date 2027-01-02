#pragma once
// Where people are, and with whom this device shares its own place (v0.1.255).
//
// Both lists live in memory only: a restart, a change of identity or a removed
// contact ends every sharing and forgets every place. A sharing always has an
// end; there is none "until I say so", because that is the one people forget. The
// one exception is a device that its owner uses as a tracker (v0.1.268): that is
// switched on by itself, for one person, and is shown wherever places are.
#include "../place/finder.hpp"
#include "card.hpp"
#include "my_places.hpp"
#include "paths.hpp"
#include <algorithm>
#include <array>

namespace meshable::contacts {

struct Seen {
    DeviceId who{};
    places::Point at{};
    std::uint32_t about_m{};  // how far off it may be; 0: they did not say
    std::uint64_t when{};     // when they were there, by this device's counter
    bool told{};              // or when the message came that says so: it may have waited
    bool used() const noexcept { return at.valid(); }
};

class PeoplePlaces {
public:
    static constexpr std::size_t capacity = 16;  // as many as there are contacts
    static constexpr std::uint64_t keep_ms = 24ull * 3600 * 1000;

    // `age`: how long ago they were there. An older one never replaces a newer.
    bool put(const DeviceId& who, places::Point at, std::uint32_t about_m, std::uint64_t age,
             std::uint64_t now, bool told = false) noexcept {
        if (!at.valid() || age > keep_ms) return false;
        const std::uint64_t when = now > age ? now - age : 0;
        Seen* to = &seen_[0];
        for (auto& s : seen_) {
            if (s.used() && s.who == who) {
                if (when < s.when) return false;
                to = &s;
                break;
            }
            if (to->used() && (!s.used() || s.when < to->when)) to = &s;
        }
        *to = {who, at, about_m, when, told};
        return true;
    }
    const Seen* find(const DeviceId& who) const noexcept {
        for (const auto& s : seen_)
            if (s.used() && s.who == who) return &s;
        return nullptr;
    }
    void forget(const DeviceId& who) noexcept {
        for (auto& s : seen_)
            if (s.who == who) s = {};
    }
    void clear() noexcept { seen_ = {}; }
    void service(std::uint64_t now) noexcept {
        for (auto& s : seen_)
            if (s.used() && now - s.when > keep_ms) s = {};
    }

private:
    std::array<Seen, capacity> seen_{};
};

// One person, or everyone on a private network, who gets this device's place.
struct Share {
    enum class State : std::uint8_t {
        waiting,    // for satellites
        sent,       // on its way
        delivered,  // their device has it
        failed      // it did not answer; tried again at the next move
    };
    DeviceId who{};
    std::uint8_t bits{};  // how exact; 0: no such sharing
    std::uint8_t told{};  // how exact it was the last time; less in the home zone
    bool once{}, group{};
    State state{State::waiting};
    std::uint64_t until{};  // its end
    std::uint64_t sent_at{}, retry{};
    places::Point sent{};
    std::uint32_t token{};
    // With the way they walk (v0.1.263).
    bool path{};
    bool lent{};  // for good: this device is their tracker
    PathTelling telling{};
    bool used() const noexcept { return bits != 0; }
};

class Shares {
public:
    static constexpr std::size_t capacity = 4;
    // Moved this far, or this long without moving. A person's own network is
    // spared more than a line to one of them.
    static constexpr double moved_m = 100;
    static constexpr std::uint64_t gap_ms = 60000, group_gap_ms = 120000,
                                   still_ms = 15ull * 60 * 1000, retry_ms = 30000,
                                   once_ms = 10ull * 60 * 1000, done_ms = 60000, fresh_ms = 60000;
    // Beyond the numbers of messages, below the node's own (trace_token).
    static constexpr std::uint32_t first_token = 0xffff0000u, last_token = 0xfffffeffu;

    // Replaces what was shared with them before. False: four others already.
    bool start(const DeviceId& who, bool group, unsigned bits, std::uint64_t for_ms,
               std::uint64_t now) noexcept {
        auto* s = find(who);
        if (!s) s = find_free();
        if (!s || !bits) return false;
        *s = {};
        s->who = who;
        s->group = group;
        s->bits = static_cast<std::uint8_t>(bits > 32 ? 32 : bits);
        s->once = !for_ms;
        s->until = now + (for_ms ? for_ms : once_ms);
        return true;
    }
    void stop(const DeviceId& who) noexcept {
        for (auto& s : shares_)
            if (s.used() && s.who == who) s = {};
    }
    void clear() noexcept { shares_ = {}; }
    const Share* at(std::size_t i) const noexcept {
        for (const auto& s : shares_)
            if (s.used() && i-- == 0) return &s;
        return nullptr;
    }
    const Share* of(const DeviceId& who) const noexcept {
        for (const auto& s : shares_)
            if (s.used() && s.who == who) return &s;
        return nullptr;
    }
    std::size_t size() const noexcept {
        std::size_t n = 0;
        for (const auto& s : shares_)
            n += s.used();
        return n;
    }
    // The place is needed for one of them.
    bool running() const noexcept {
        // A way that was walked is known without the receiver.
        for (const auto& s : shares_)
            if (s.used() && !(s.once && (s.sent_at || s.path))) return true;
        return false;
    }
    void service(std::uint64_t now) noexcept {
        for (auto& s : shares_)
            if (s.used() && now >= s.until) s = {};
    }
    // The next one to tell about this place, or null. Afterwards call told().
    Share* due(places::Point here, std::uint64_t now, const MyPlaces& mine) noexcept {
        for (auto& s : shares_) {
            if (!s.used() || s.path || now < s.retry) continue;
            if (!s.sent_at) return &s;
            if (s.once || now - s.sent_at < (s.group ? group_gap_ms : gap_ms)) continue;
            const auto next = places::coarse(here, mine.told(here, s.bits));
            if (now - s.sent_at >= still_ms ||
                (next != s.sent && places::distance(next, s.sent) >= moved_m))
                return &s;
        }
        return nullptr;
    }
    std::uint32_t next_token() noexcept {
        token_ = token_ >= last_token || token_ < first_token ? first_token : token_ + 1;
        return token_;
    }
    static bool ours(std::uint32_t token) noexcept {
        return token >= first_token && token <= last_token;
    }
    void told(Share& s, places::Point here, std::uint32_t token, std::uint64_t now,
              const MyPlaces& mine) noexcept {
        s.told = static_cast<std::uint8_t>(mine.told(here, s.bits));
        s.sent = places::coarse(here, s.told);
        s.sent_at = now ? now : 1;
        s.token = token;
        s.state = Share::State::sent;
        s.retry = 0;
        // What was sent once only stays to show what became of it.
        if (s.once) s.until = now + done_ms;
    }
    void not_now(Share& s, std::uint64_t now) noexcept { s.retry = now + retry_ms; }
    void answered(std::uint32_t token, bool ok, std::uint64_t now, bool near = false) noexcept {
        for (auto& s : shares_)
            if (s.used() && s.token == token && s.state == Share::State::sent) {
                s.state = ok ? Share::State::delivered : Share::State::failed;
                if (!s.path) continue;
                s.telling.answered(ok, now, near);
                if (s.telling.over()) s.until = now + done_ms;
            }
    }

    // ---- the way they walk (v0.1.263) ----------------------------------------------
    static constexpr std::uint64_t path_once_ms = 2ull * 3600 * 1000;
    // `id`: a number for the path, anything but 0.
    void with_path(const DeviceId& who, std::uint32_t id) noexcept {
        auto* s = find(who);
        if (!s) return;
        s->path = true;
        s->telling.begin(id, s->once);
        if (s->once) s->until += path_once_ms;
    }
    // This device is used as a tracker by them (v0.1.268): until that is switched off
    // they get everything since `from`, whatever was out of reach in between.
    static constexpr std::uint64_t for_good_ms = 10ull * 365 * 24 * 3600 * 1000;
    bool lend(const DeviceId& who, std::uint32_t id, std::uint32_t from, bool fresh,
              std::uint64_t now) noexcept {
        if (!start(who, false, 32, for_good_ms, now)) return false;
        with_path(who, id);
        auto* s = find(who);
        s->lent = true;
        s->telling.begin_all(id, from, fresh);
        return true;
    }
    Share* lent(const DeviceId& who) noexcept {
        auto* s = find(who);
        return s && s->lent ? s : nullptr;
    }
    // Everybody who may be told of the path; `tell` finds out whether now.
    template <class Tell>
    void paths(Tell&& tell) noexcept {
        for (auto& s : shares_)
            if (s.used() && s.path) tell(s);
    }
    // They ask for what they lack. Only who gets the path anyway has an answer.
    void path_asked(const DeviceId& who, const places::PathAsk& a) noexcept {
        auto* s = find(who);
        if (s && s->path) s->telling.asked(a);
    }
    void path_sent(Share& s, std::uint32_t token, std::uint64_t now) noexcept {
        s.telling.sent(now);
        s.sent_at = now ? now : 1;
        s.token = token;
        s.state = Share::State::sent;
        s.told = 32;
    }

private:
    Share* find(const DeviceId& who) noexcept {
        for (auto& s : shares_)
            if (s.used() && s.who == who) return &s;
        return nullptr;
    }
    Share* find_free() noexcept {
        for (auto& s : shares_)
            if (!s.used() || (s.once && s.sent_at && (!s.path || s.telling.over()))) return &s;
        return nullptr;
    }
    std::array<Share, capacity> shares_{};
    std::uint32_t token_{};
};

}  // namespace meshable::contacts
