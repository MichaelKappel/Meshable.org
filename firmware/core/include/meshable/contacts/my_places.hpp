#pragma once
// Places the owner chose to keep (v0.1.256): up to eight points with names,
// and the home zone. They belong to the identity, like the contacts, and are
// stored with it (records.hpp). Where the device itself has been is never
// stored.
//
// Inside the home zone nobody gets more than the region, whatever was chosen
// for them. The circle is not drawn around the very spot: what is told right
// outside of it would otherwise point to its middle.
#include "../place/meeting.hpp"
#include "records.hpp"
#include "wire.hpp"
#include <array>

namespace meshable::contacts {

class MyPlaces {
public:
    static_assert(places::Meeting::name_max == 20, "records::my_places_max");
    static constexpr std::size_t capacity = records::my_points;
    static constexpr double zone_m = 600, shift_m = 200;
    static constexpr unsigned region_bits = 13;

    std::size_t size() const noexcept { return size_; }
    const places::Meeting& at(std::size_t i) const noexcept { return points_[i]; }
    // One of the same name moves. False: no room, or no place.
    bool keep(const places::Meeting& m) noexcept {
        if (!m.at.valid()) return false;
        for (std::size_t i = 0; i < size_; ++i)
            if (std::strcmp(points_[i].name, m.name) == 0) {
                points_[i] = m;
                return true;
            }
        if (size_ == capacity) return false;
        points_[size_++] = m;
        return true;
    }
    void remove(std::size_t i) noexcept {
        if (i >= size_ || i >= capacity) return;  // the second for GCC at -O3
        for (; i + 1 < size_; ++i)
            points_[i] = points_[i + 1];
        points_[--size_] = {};
    }

    bool has_home() const noexcept { return home_.valid(); }
    // About there; not valid() without one.
    places::Point home() const noexcept { return home_; }
    // Something is stored that this firmware cannot read: it may be a zone.
    bool unsure() const noexcept { return unsure_; }
    void set_home(places::Point at, std::uint32_t dice) noexcept {
        const double turn = (dice & 0xffff) / 65536.0 * 2 * places::pi,
                     far = shift_m * std::sqrt((dice >> 16) / 65536.0);
        home_ = places::moved(at, far * std::cos(turn), far * std::sin(turn));
        unsure_ = false;
    }
    void clear_home() noexcept {
        home_ = {};
        unsure_ = false;
    }
    bool at_home(places::Point here) const noexcept {
        return unsure_ || (home_.valid() && places::distance(home_, here) <= zone_m);
    }
    // How exactly this place may be told when `bits` were chosen.
    unsigned told(places::Point here, unsigned bits) const noexcept {
        return bits > region_bits && at_home(here) ? region_bits : bits;
    }

    // Record: version 1 | home zone or not | its middle | count | per point:
    // place | name length | name. Places are two int32 LE in 1e-7 degrees.
    std::size_t encode(std::uint8_t* out, std::size_t capacity_) const noexcept {
        Writer w(out, capacity_);
        w.u8(1);
        w.u8(home_.valid());
        if (home_.valid()) put(w, home_);
        w.u8(static_cast<std::uint8_t>(size_));
        for (std::size_t i = 0; i < size_; ++i) {
            const auto length = std::strlen(points_[i].name);
            put(w, points_[i].at);
            w.u8(static_cast<std::uint8_t>(length));
            w.bytes(reinterpret_cast<const std::uint8_t*>(points_[i].name), length);
        }
        return w.size();
    }
    void decode(const std::uint8_t* in, std::size_t n) noexcept {
        *this = {};
        if (!read(in, n)) {
            *this = {};
            unsure_ = true;
        }
    }

private:
    static void put(Writer& w, places::Point p) noexcept {
        w.u32(static_cast<std::uint32_t>(p.lat));
        w.u32(static_cast<std::uint32_t>(p.lon));
    }
    static bool get(Reader& r, places::Point& p) noexcept {
        std::uint32_t lat = 0, lon = 0;
        if (!r.u32(lat) || !r.u32(lon)) return false;
        p = {static_cast<std::int32_t>(lat), static_cast<std::int32_t>(lon)};
        return p.valid();
    }
    bool read(const std::uint8_t* in, std::size_t n) noexcept {
        Reader r(in, n);
        std::uint8_t version = 0, home = 0, count = 0;
        if (!r.u8(version) || version != 1 || !r.u8(home) || home > 1 || (home && !get(r, home_)) ||
            !r.u8(count) || count > capacity)
            return false;
        for (; size_ < count; ++size_) {
            std::uint8_t length = 0;
            places::Meeting m{};
            if (!get(r, m.at) || !r.u8(length) || length > places::Meeting::name_max) return false;
            const auto* name = r.take(length);
            if (length && (!name || !printable(name, length))) return false;
            m.call({reinterpret_cast<const char*>(name), length});
            points_[size_] = m;
        }
        return !r.remaining();
    }

    std::array<places::Meeting, capacity> points_{};
    std::size_t size_{};
    places::Point home_{};
    bool unsure_{};
};

}  // namespace meshable::contacts
