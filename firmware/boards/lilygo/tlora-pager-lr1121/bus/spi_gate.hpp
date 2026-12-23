#pragma once
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
namespace meshable::pager_bus {
// All SPI clients share a clock domain; the all-ones value is reserved
// for unknown time, including legacy integer-valued SD clock ports.
inline constexpr bool known_spi_time(std::uint64_t now) noexcept {
    return now != std::numeric_limits<std::uint64_t>::max();
}
inline constexpr bool representable_spi_deadline(std::uint64_t now, std::uint64_t budget) noexcept {
    return known_spi_time(now) && budget &&
           budget < std::numeric_limits<std::uint64_t>::max() - now;
}
class SpiClock {
public:
    virtual ~SpiClock() = default;
    virtual std::optional<std::uint64_t> micros() noexcept = 0;
};
enum class SpiClient { radio, display, sd, nfc, expansion };
struct SpiGrant {
    std::uint64_t id{};
    SpiClient client{};
};
// Serialized dispatcher-owned admission state; not a mutex, ISR API, scheduler,
// or electrical CS guarantee. One outstanding physical transaction or chunk.
// A fault locks further grants; only reconstruct after verified board recovery.
class SpiGate {
public:
    SpiGate() = default;
    SpiGate(const SpiGate&) = delete;
    SpiGate& operator=(const SpiGate&) = delete;
    void radio_pending(bool pending) noexcept {
        radio_pending_ = pending;
        if (pending && offline_lease_) fault_ = true;
    }
    bool faulted() const noexcept { return fault_; }
    bool busy() const noexcept { return active_.id != 0; }
    SpiGrant active_grant(SpiClient client) const noexcept {
        return !fault_ && active_.client == client ? active_ : SpiGrant{};
    }
    bool current(SpiGrant grant, std::uint64_t now) noexcept {
        if (!observe(now) || !grant.id || grant.id != active_.id ||
            grant.client != active_.client) {
            inhibit();
            return false;
        }
        return true;
    }
    bool may_suspend() const noexcept {
        return !offline_lease_ && !radio_lease_ && !fault_ && !busy() && !radio_pending_;
    }
    // An offline reservation is dispatcher-owned. It excludes every ordinary
    // client (including SD) until a clean release. No automatic fault recovery.
    bool reserve_sd(std::uint64_t lease) noexcept {
        if (!lease || !may_suspend()) return false;
        offline_lease_ = lease;
        return true;
    }
    bool sd_idle(std::uint64_t lease) const noexcept {
        return lease && lease == offline_lease_ && !fault_ && !busy() && !radio_pending_;
    }
    bool release_sd(std::uint64_t lease) noexcept {
        if (!sd_idle(lease)) {
            fault_ = true;
            return false;
        }
        offline_lease_ = 0;
        return true;
    }
    // A logical multi-phase radio operation reserves admission across BUSY waits.
    // The token is minted here, never supplied/reused by the caller.
    std::uint64_t reserve_radio() noexcept {
        if (fault_ || busy() || offline_lease_ || radio_lease_) return 0;
        if (sequence_ == std::numeric_limits<std::uint64_t>::max()) {
            inhibit();
            return 0;
        }
        radio_lease_ = ++sequence_;
        return radio_lease_;
    }
    bool radio_current(std::uint64_t lease, std::uint64_t now) noexcept {
        if (!lease || lease != radio_lease_ || !observe(now)) {
            inhibit();
            return false;
        }
        return true;
    }
    bool release_radio(std::uint64_t lease) noexcept {
        if (!lease || lease != radio_lease_ || busy() || fault_) {
            inhibit();
            return false;
        }
        radio_lease_ = 0;
        return true;
    }
    void inhibit() noexcept { fault_ = true; }
    SpiGrant begin(SpiClient client, std::size_t bytes, std::size_t max_bytes, std::uint64_t now,
                   std::uint64_t budget_us, std::uint64_t lease = 0) noexcept {
        if (!clock(now) || fault_ || busy() || !bytes || bytes > max_bytes ||
            !representable_spi_deadline(now, budget_us))
            return {};
        if (radio_lease_) {
            if (client != SpiClient::radio || lease != radio_lease_) return {};
        } else if (lease != offline_lease_ || (offline_lease_ && client != SpiClient::sd))
            return {};
        if (radio_pending_ && client != SpiClient::radio) return {};
        if (sequence_ == std::numeric_limits<std::uint64_t>::max()) {
            fault_ = true;
            return {};
        }
        active_ = {++sequence_, client};
        deadline_ = now + budget_us;
        return active_;
    }
    bool observe(std::uint64_t now) noexcept {
        if (!clock(now)) return false;
        if (busy() && now > deadline_) fault_ = true;  // no forced revocation of in-flight DMA
        return !fault_;
    }
    bool complete(SpiGrant grant, bool driver_released, std::optional<std::uint64_t> now) noexcept {
        if (now)
            observe(*now);
        else
            inhibit();
        if (!busy() || !grant.id || grant.id != active_.id || grant.client != active_.client ||
            !driver_released) {
            fault_ = true;
            return false;
        }
        active_ = {};
        return !fault_;
    }

private:
    bool clock(std::uint64_t now) noexcept {
        if (!known_spi_time(now) || now < last_) {
            fault_ = true;
            return false;
        }
        last_ = now;
        return true;
    }
    SpiGrant active_{};
    std::uint64_t sequence_{}, last_{}, deadline_{}, offline_lease_{}, radio_lease_{};
    bool radio_pending_{}, fault_{};
};
}  // namespace meshable::pager_bus
