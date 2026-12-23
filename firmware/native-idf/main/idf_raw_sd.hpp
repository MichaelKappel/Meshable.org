#pragma once
#include "sdmmc_cmd.h"
#include "bus/spi_gate.hpp"
#include "storage/card_layout.hpp"
#include <limits>
namespace meshable::native_sd {
// Authority is provided by the future physical owner. This is not a GPIO,
// card-init, mount or format API. The owner must hold an exclusive raw lease,
// stop RF and every other bus user, and configure the SDK command timeout.
class RawReadAuthority {
public:
    virtual ~RawReadAuthority() = default;
    virtual bool offline_exclusive(std::uint64_t lease) noexcept = 0;
    virtual std::uint64_t monotonic_us() noexcept = 0;
};
class IdfRawReader final : public pager_storage::SectorReader {
public:
    IdfRawReader() = default;
    IdfRawReader(sdmmc_card_t& card, pager_storage::MediaAccess& owner, pager_bus::SpiGate& gate,
                 RawReadAuthority& auth, std::uint64_t lease, std::uint64_t budget_us) noexcept
        : card_(&card),
          owner_(&owner),
          gate_(&gate),
          auth_(&auth),
          lease_(lease),
          budget_(budget_us) {}
    IdfRawReader(const IdfRawReader&) = delete;
    IdfRawReader& operator=(const IdfRawReader&) = delete;
    bool read_sector(std::uint64_t lba, pager_storage::Sector512& out) noexcept override {
        if (fault_ || !card_ || !lease_ || !budget_) return false;
        if (gate_->faulted()) return fail();
        if (!auth_->offline_exclusive(lease_) || !owner_->valid(lease_)) {
            // Before reservation this is just a denied request. Loss under the
            // exact held lease, or a fault during validation, is terminal.
            return (gate_->sd_idle(lease_) || gate_->faulted()) ? fail() : false;
        }
        if (card_->csd.sector_size != 512 || card_->csd.capacity <= 0 ||
            lba >= static_cast<std::uint64_t>(card_->csd.capacity) ||
            lba > std::numeric_limits<std::size_t>::max())
            return false;
        // Identity validation may itself service the bus; recheck the offline window.
        if (!auth_->offline_exclusive(lease_)) return fail();
        auto grant = gate_->begin(pager_bus::SpiClient::sd, 512, 512, auth_->monotonic_us(),
                                  budget_, lease_);
        if (!grant.id) return (gate_->faulted() || gate_->sd_idle(lease_)) ? fail() : false;
        // SDK call is synchronous; deadline checks only detect lateness AFTER
        // return. No real-time guarantee or cancellation. Never use for live RX.
        const auto result =
            sdmmc_read_sectors(card_, buffer_.data(), static_cast<std::size_t>(lba), 1);
        const bool completed = gate_->complete(grant, result == ESP_OK, auth_->monotonic_us());
        if (!completed || !owner_->valid(lease_) || !auth_->offline_exclusive(lease_) ||
            !gate_->sd_idle(lease_))
            return fail();
        out = buffer_;
        return true;
    }
    bool faulted() const noexcept { return fault_; }

private:
    bool fail() noexcept {
        fault_ = true;
        gate_->inhibit();
        return false;
    }
    sdmmc_card_t* card_{};
    pager_storage::MediaAccess* owner_{};
    pager_bus::SpiGate* gate_{};
    RawReadAuthority* auth_{};
    std::uint64_t lease_{}, budget_{};
    bool fault_{};
    alignas(4) pager_storage::Sector512 buffer_{};
};
}  // namespace meshable::native_sd
