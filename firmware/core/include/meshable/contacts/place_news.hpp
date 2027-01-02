#pragma once
// When a place is news (v0.1.268; owner, 2027-01-01: "By default make a mile away from
// last viewed location as a movement worth displaying but let the distance be
// changeable"). Everything that is told goes to the map and into the path; its owner
// hears of it when somebody is that far from where they were looked at last.
//
// The distance belongs to the device that is told, and nobody else learns it. It is
// kept with the identity. Where a tracker was looked at last is kept, too; where a
// person was is not, as every place of a person is in memory only.
#include "places.hpp"
#include "records.hpp"
#include "wire.hpp"

namespace meshable::contacts {

class PlaceNews {
public:
    static constexpr std::size_t capacity = records::place_news_people;
    // 500 feet to 10 miles, or as many metres; the last one is never.
    static constexpr unsigned usual = 3, never = 6, levels = 7;
    static constexpr double metres(unsigned level, bool miles) noexcept {
        constexpr double american[] = {152.4, 304.8, 804.7, 1609.3, 4828, 16093},
                         metric[] = {150, 300, 750, 1500, 5000, 15000};
        return level < never ? (miles ? american : metric)[level] : 1e12;
    }
    static const char* words(unsigned level, bool miles) noexcept {
        constexpr const char* american[] = {"500 feet", "1,000 feet", "half a mile", "1 mile",
                                            "3 miles",  "10 miles",   "never"};
        constexpr const char* metric[] = {"150 m", "300 m", "750 m", "1.5 km",
                                          "5 km",  "15 km", "never"};
        return (miles ? american : metric)[level < levels ? level : never];
    }

    // `met`: paired with. Everybody else whose place is heard, such as the cars of
    // strangers on a busy mesh, is no news until their distance was chosen.
    unsigned level(const DeviceId& who, bool met = true) const noexcept {
        const auto* w = find(who);
        return w && w->level < levels ? w->level : met ? usual : never;
    }
    void choose(const DeviceId& who, unsigned level) noexcept {
        auto& w = of(who);
        w.level = static_cast<std::uint8_t>(level < levels ? level : usual);
        if (w.level == never) w.fresh = false;
        unsaved_ = true;
    }
    // They are at `at` now. True when that is a move worth a word; once, until somebody
    // looks. Where they are when nothing was known before is shown without one, and a
    // place somebody sent as a message (`told`) is news wherever it is.
    bool put(const DeviceId& who, places::Point at, std::uint32_t about_m, bool told, bool miles,
             bool met = true) noexcept {
        const auto apart = level(who, met);
        if (!told && apart == never) return false;
        auto& w = of(who);
        if (told) return w.fresh = true, false;
        if (w.fresh) return false;
        if (!w.looked.valid()) return w.fresh = true, false;
        const auto far = std::max(metres(apart, miles), static_cast<double>(about_m));
        return w.fresh = places::distance(at, w.looked) >= far;
    }
    // `lasting`: a tracker, whose place may be written down.
    void looked(const DeviceId& who, places::Point at, bool lasting) noexcept {
        auto& w = of(who);
        w.fresh = false;
        if (w.looked.valid() && places::distance(w.looked, at) < 20) return;
        w.looked = at;
        w.lasting = lasting;
        unsaved_ = unsaved_ || lasting;
    }
    bool fresh(const DeviceId& who) const noexcept {
        const auto* w = find(who);
        return w && w->fresh;
    }
    // The one that is newest, of those nobody has looked at yet.
    const Seen* newest(const PeoplePlaces& people) const noexcept {
        const Seen* best = nullptr;
        for (const auto& w : watched_)
            if (w.fresh)
                if (const auto* s = people.find(w.who); s && (!best || s->when > best->when))
                    best = s;
        return best;
    }
    void forget(const DeviceId& who) noexcept {
        for (auto& w : watched_)
            if (w.used && w.who == who) {
                w = {};
                unsaved_ = true;
            }
    }

    bool take_unsaved() noexcept { return std::exchange(unsaved_, false); }
    // Record: version 1 | count | per person: four bytes of their ID | distance | place.
    std::size_t encode(std::uint8_t* out, std::size_t room) const noexcept {
        Writer w(out, room);
        std::uint8_t n = 0;
        for (const auto& p : watched_)
            n = static_cast<std::uint8_t>(n + kept(p));
        w.u8(1);
        w.u8(n);
        for (const auto& p : watched_) {
            if (!kept(p)) continue;
            const auto at = p.lasting ? p.looked : places::Point{};
            w.u32(key(p.who));
            w.u8(p.level);
            w.u32(static_cast<std::uint32_t>(at.lat));
            w.u32(static_cast<std::uint32_t>(at.lon));
        }
        return w.size();
    }
    // Only who is in the contacts, and what makes sense.
    void decode(const std::uint8_t* in, std::size_t size, const ContactBook& book) noexcept {
        *this = {};
        Reader r(in, size);
        std::uint8_t version = 0, n = 0;
        if (!r.u8(version) || version != 1 || !r.u8(n)) return;
        for (; n; --n) {
            std::uint32_t who = 0, lat = 0, lon = 0;
            std::uint8_t level = 0;
            if (!r.u32(who) || !r.u8(level) || !r.u32(lat) || !r.u32(lon)) return;
            const places::Point at{static_cast<std::int32_t>(lat), static_cast<std::int32_t>(lon)};
            for (std::size_t i = 0; i < book.size() && (level < levels || level == unset); ++i)
                if (const auto& id = book.at(i)->card.id; key(id) == who) {
                    auto& w = of(id);
                    w.level = level;
                    w.lasting = at.valid();
                    if (w.lasting) w.looked = at;
                }
        }
    }

private:
    static constexpr std::uint8_t unset = 0xff;
    struct Watched {
        DeviceId who{};
        bool used{}, fresh{}, lasting{};
        std::uint8_t level{unset};
        places::Point looked{};
    };
    static std::uint32_t key(const DeviceId& who) noexcept { return crc32(who.data(), who.size()); }
    static bool kept(const Watched& w) noexcept {
        return w.used && (w.level != unset || (w.lasting && w.looked.valid()));
    }
    const Watched* find(const DeviceId& who) const noexcept {
        for (const auto& w : watched_)
            if (w.used && w.who == who) return &w;
        return nullptr;
    }
    // There are as many as contacts; one that was forgotten goes first.
    Watched& of(const DeviceId& who) noexcept {
        Watched* to = &watched_[0];
        for (auto& w : watched_) {
            if (w.used && w.who == who) return w;
            if (to->used && (!w.used || (kept(*to) && !kept(w)))) to = &w;
        }
        *to = {};
        to->used = true;
        to->who = who;
        return *to;
    }
    std::array<Watched, capacity> watched_{};
    bool unsaved_{};
};

}  // namespace meshable::contacts
