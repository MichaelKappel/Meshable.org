#pragma once
// What the device knows about the time (v0.1.253).
//
// The device counts milliseconds since its start; this adds the date to them.
// Several sources can give it, and a better one is never replaced by a worse
// one, except by the user. Nothing here is invented: without a source the time
// is not known, and the screens then say how long ago something was instead.
//
// The time is for reading and for MeshCore's time stamps. Nothing about keys,
// permission to send or deliveries depends on it: the devices nearby that may
// have given it can be wrong or lie.
#include "zones.hpp"
#include <optional>

namespace meshable::clocks {

enum class Source : std::uint8_t {
    none,
    nearby,      // a device in the mesh said so
    typed,       // the user typed it
    computer,    // the installer page over USB
    satellites,  // GPS
};
inline constexpr auto last_source = Source::satellites;

// What a time must look like to be believed at all. Clocks that were never
// set say 1970, 2000 or the day their firmware was made.
inline constexpr std::uint32_t earliest = 1796083200u;  // 2026-12-01
inline constexpr std::uint32_t latest = 2208988800u;    // 2040-01-01
constexpr bool plausible(std::int64_t utc) noexcept {
    return utc >= earliest && utc < latest;
}

// How the user wants to see it. Kept with the device, not with an identity.
// Distances (v0.1.255): as usual where the radio is used, until chosen.
enum class Units : std::uint8_t { unset, metric, miles };

struct Look {
    Zone zone{};
    bool zone_known{}, zone_picked{};  // picked: by the user, a computer leaves it alone
    bool hours24{};
    Units units{};
    constexpr bool operator==(const Look& l) const noexcept {
        return zone == l.zone && zone_known == l.zone_known && zone_picked == l.zone_picked &&
               hours24 == l.hours24 && units == l.units;
    }
};

class Clock {
public:
    // Two reports are the same time when they are this close.
    static constexpr std::uint32_t agree_s = 120;

    bool known() const noexcept { return source_ != Source::none; }
    Source source() const noexcept { return source_; }
    // Changes whenever the time was set, so a clock chip can be set as well.
    std::uint32_t epoch() const noexcept { return epoch_; }
    // Unix seconds at `now` (milliseconds since the start), 0 while unknown.
    std::uint32_t at(std::uint64_t now) const noexcept {
        if (!known()) return 0;
        const auto utc = base_ + static_cast<std::int64_t>(now / 1000);
        return plausible(utc) ? static_cast<std::uint32_t>(utc) : 0;
    }

    // A source says it is `utc` now. False when that is not used: it cannot be
    // right, or a better source spoke before.
    bool set(Source source, std::uint32_t utc, std::uint64_t now) noexcept {
        if (source == Source::none || source > last_source || !plausible(utc)) return false;
        if (source < source_ && source != Source::typed) return false;
        base_ = static_cast<std::int64_t>(utc) - static_cast<std::int64_t>(now / 1000);
        source_ = source;
        witness_ = {};
        ++epoch_;
        return true;
    }
    // Device `who` in the mesh gave a time. The first one is believed; after
    // that only two different devices together change it.
    bool heard(std::uint32_t who, std::uint32_t utc, std::uint64_t now) noexcept {
        if (source_ > Source::nearby || !plausible(utc)) return false;
        if (!known()) return set(Source::nearby, utc, now);
        const auto base = static_cast<std::int64_t>(utc) - static_cast<std::int64_t>(now / 1000);
        if (close(base, base_)) {
            witness_ = {};
            return false;
        }
        if (witness_.who && witness_.who != who && close(base, witness_.base))
            return set(Source::nearby, utc, now);
        witness_ = {who, base};
        return false;
    }

    const Look& look() const noexcept { return look_; }
    // Changes whenever the look has to be saved.
    std::uint32_t look_epoch() const noexcept { return look_epoch_; }
    // As saved before; does not count as a change.
    void restore(const Look& look) noexcept {
        if (look.zone.valid()) look_ = look;
    }
    void change(const Look& look) noexcept {
        if (!look.zone.valid() || look == look_) return;
        look_ = look;
        ++look_epoch_;
    }
    // Local time at `now`, when both the time and the zone are known.
    std::optional<Moment> here(std::uint64_t now) const noexcept { return here_at(at(now)); }
    std::optional<Moment> here_at(std::uint32_t utc) const noexcept {
        if (!utc || !look_.zone_known) return {};
        return local(look_.zone, utc);
    }

private:
    struct Witness {
        std::uint32_t who{};
        std::int64_t base{};
    };
    static constexpr bool close(std::int64_t a, std::int64_t b) noexcept {
        return (a > b ? a - b : b - a) <= agree_s;
    }

    std::int64_t base_{};  // the time at the start of the device
    Source source_{};
    Witness witness_{};
    Look look_{};
    std::uint32_t epoch_{}, look_epoch_{};
};

}  // namespace meshable::clocks
