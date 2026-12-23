#pragma once
#include "driver/sdspi_host.h"
#include "idf_raw_sd.hpp"
#include "bus/pager_pins.hpp"
#include <array>
namespace meshable::native_sd {
class IdfMountedFat;
struct RawIdentity {
    std::uint64_t generation{};
    std::array<std::uint8_t, 16> cid{};
    bool usable() const noexcept {
        if (!generation || !(cid.back() & 1u)) return false;
        bool nonzero = false, not_ff = false;
        for (auto b : cid) {
            nonzero |= b != 0;
            not_ff |= b != 0xff;
        }
        return nonzero && not_ff;
    }
    bool same(const RawIdentity& other) const noexcept {
        return usable() && other.usable() && generation == other.generation && cid == other.cid;
    }
};
// A future verified board owner must reserve all SPI clients, prepare SPI2 and
// SDSPI, confirm G1/authorization, rails and CS, and provide fresh expander presence
// and insertion-generation evidence. The session issues fresh CMD10 itself.
// Single dispatcher only. No automatic retry, power cycle, or destructive calls.
class OfflineSdBoard {
public:
    virtual ~OfflineSdBoard() = default;
    virtual bool reserve(
        std::uint64_t generation) noexcept = 0;  // false leaves no reservation; true retains it
                                                 // even on preparation failure
    // Fresh board evidence; must not issue SPI traffic.
    virtual bool exclusive(std::uint64_t generation) noexcept = 0;
    // Stronger explicit permission for a prepared PUBLIC fixture FAT namespace.
    // Must cover all VFS/diskio clients and continuous physical ownership.
    virtual bool public_fat_window(std::uint64_t, const char*) noexcept { return false; }
    // Non-I/O, continuous custody evidence covering the exact FAT namespace.
    virtual std::uint64_t publication_epoch(std::uint64_t, const char*) const noexcept { return 0; }
    virtual std::uint64_t monotonic_us() noexcept = 0;
    // SDK removal changes CS to input. Restore safe CS/rail state before release.
    virtual bool relinquish(std::uint64_t generation) noexcept = 0;
    // Must inhibit further bus use until recovery, even if relinquish already
    // succeeded but the final gate release failed. No client resumes between
    // relinquish and gate release in this serialized dispatcher.
    virtual void recovery_required() noexcept = 0;
};
// One-shot SDK device session. The board owner, not a destructor, owns fault
// recovery. Keep this instance alive until verified recovery or clean close.
class IdfSdSession final : public pager_storage::MediaAccess, public RawReadAuthority {
public:
    enum class State { idle, held, closed, fault };
    // Last attempted stage remains available on fault. It does not authorize
    // cleanup or establish that an SDK operation completed.
    enum class Stage {
        none,
        board_reserve,
        attach,
        card_init,
        identity,
        held,
        inspect,
        detach,
        board_release,
        gate_release,
        closed
    };
    Stage stage() const noexcept { return stage_; }
    IdfSdSession() = default;
    IdfSdSession(OfflineSdBoard& board, pager_bus::SpiGate& gate) noexcept
        : board_(&board), gate_(&gate) {}
    IdfSdSession(const IdfSdSession&) = delete;
    IdfSdSession& operator=(const IdfSdSession&) = delete;
    ~IdfSdSession() {
        if (state_ == State::held) fail();
    }  // no physical calls
    State state() const noexcept { return state_; }
    bool acquire(std::uint64_t lease) noexcept override {
        if (state_ != State::idle || !board_ || !gate_->reserve_sd(lease)) return false;
        lease_ = lease;
        stage_ = Stage::board_reserve;
        if (!board_->reserve(lease)) {
            if (!gate_->release_sd(lease)) return fail();
            lease_ = 0;
            stage_ = Stage::none;
            return false;
        }
        if (!safe()) return fail();
        sdspi_device_config_t config = SDSPI_DEVICE_CONFIG_DEFAULT();
        config.host_id = SPI2_HOST;
        config.gpio_cs = static_cast<gpio_num_t>(pager_board::sd_cs);
        // Card detect is on the expander, not a direct SDK GPIO.
        config.gpio_cd = SDSPI_SLOT_NO_CD;
        config.gpio_wp = SDSPI_SLOT_NO_WP;
        config.gpio_int = SDSPI_SLOT_NO_INT;
        stage_ = Stage::attach;
        if (sdspi_host_init_device(&config, &handle_) != ESP_OK || !safe()) return fail();
        sdmmc_host_t host = SDSPI_HOST_DEFAULT();
        host.slot = handle_;
        host.max_freq_khz = 10000;
        host.command_timeout_ms = 500;
        host.unaligned_multi_block_rw_max_chunk_size = 1;
        stage_ = Stage::card_init;
        if (sdmmc_card_init(&host, &card_) != ESP_OK || !safe() || !card_.is_mem || card_.is_sdio ||
            card_.is_mmc || card_.csd.capacity <= 0 || card_.csd.sector_size != 512)
            return fail();
        stage_ = Stage::identity;
        if (!read_identity(identity_) || !matches_init(identity_.cid)) return fail();
        stage_ = Stage::held;
        state_ = State::held;
        return true;
    }
    bool valid(std::uint64_t lease) noexcept override {
        if (state_ != State::held || lease != lease_) return false;
        const auto previous = stage_;
        stage_ = Stage::identity;
        RawIdentity now{};
        if (!read_identity(now) || !identity_.same(now)) return fail();
        stage_ = previous;
        return true;
    }
    bool release(std::uint64_t lease) noexcept override {
        if (fat_owned_ || !valid(lease)) return false;
        stage_ = Stage::detach;
        if (sdspi_host_remove_device(handle_) != ESP_OK || !safe()) return fail();
        stage_ = Stage::board_release;
        if (!board_->relinquish(lease_)) return fail();
        stage_ = Stage::gate_release;
        if (!gate_->release_sd(lease_)) return fail();
        stage_ = Stage::closed;
        state_ = State::closed;
        return true;
    }
    bool missing_verified(const char*) noexcept override { return false; }
    bool offline_exclusive(std::uint64_t lease) noexcept override {
        return !fat_owned_ && state_ == State::held && lease == lease_ && safe();
    }
    std::uint64_t monotonic_us() noexcept override {
        return board_ ? board_->monotonic_us() : UINT64_MAX;
    }
    pager_storage::LayoutInspection inspect(std::uint64_t lease) noexcept {
        if (fat_owned_ || !valid(lease)) return {pager_storage::LayoutResult::unavailable, {}};
        stage_ = Stage::inspect;
        IdfRawReader reader(card_, *this, *gate_, *this, lease, 1000000);
        auto result = pager_storage::inspect_card_layout(
            reader, *this, lease, static_cast<std::uint64_t>(card_.csd.capacity));
        if (reader.faulted() || !valid(lease) ||
            result.result == pager_storage::LayoutResult::unavailable) {
            fail();
            return {pager_storage::LayoutResult::unavailable, {}};
        }
        stage_ = Stage::held;
        return result;
    }

private:
    friend class IdfMountedFat;
    bool fat_owned_{};
    // Pinned SDK's SDSPI CMD10 transfers the 16-byte register as data (not
    // the native SD-mode R2 response). Check R1 separately: idle is not ready.
    bool read_identity(RawIdentity& out) noexcept {
        if (!safe()) return false;
        alignas(alignof(RawIdentity) > 4 ? alignof(RawIdentity) : 4) RawIdentity fresh{};
        fresh.generation = lease_;
        sdmmc_command_t command{};
        command.opcode = 10;
        command.arg = 0;
        command.flags = SCF_CMD_ADTC | SCF_CMD_READ;
        command.data = fresh.cid.data();
        command.datalen = fresh.cid.size();
        command.buflen = fresh.cid.size();
        command.blklen = fresh.cid.size();
        command.timeout_ms = 500;
        auto grant =
            gate_->begin(pager_bus::SpiClient::sd, 16, 16, monotonic_us(), 1000000, lease_);
        if (!grant.id) return false;
        auto result = sdspi_host_do_transaction(handle_, &command);
        const bool complete =
            gate_->complete(grant, result == ESP_OK && command.error == ESP_OK, monotonic_us());
        if (!complete || command.response[0] != 0 || !safe() || !fresh.usable()) return false;
        out = fresh;
        return true;
    }
    // Compare the raw CID against the SDK-decoded CID from card_init. Use
    // field comparisons, not struct padding or the decoded union's raw alias.
    bool matches_init(const std::array<std::uint8_t, 16>& c) const noexcept {
        const auto serial = (std::uint32_t(c[9]) << 24) | (std::uint32_t(c[10]) << 16) |
                            (std::uint32_t(c[11]) << 8) | c[12];
        if (card_.cid.mfg_id != c[0] || card_.cid.oem_id != (int(c[1]) << 8 | c[2]) ||
            card_.cid.revision != c[8] || static_cast<std::uint32_t>(card_.cid.serial) != serial ||
            card_.cid.date != (int(c[13] & 0xf) << 8 | c[14]))
            return false;
        for (unsigned i = 0; i < 5; ++i)
            if (static_cast<std::uint8_t>(card_.cid.name[i]) != c[i + 3]) return false;
        return true;
    }
    bool safe() noexcept {
        return gate_->sd_idle(lease_) && board_->exclusive(lease_) &&
               gate_->observe(monotonic_us()) && gate_->sd_idle(lease_);
    }
    bool fat_window(std::uint64_t lease, const char* path) noexcept {
        if (state_ != State::held || lease != lease_) return false;
        if (!safe()) return fail();
        const bool permitted = board_->public_fat_window(lease, path);
        if (!safe()) return fail();
        return permitted;
    }
    bool fail() noexcept {
        if (state_ != State::fault) {
            state_ = State::fault;
            gate_->inhibit();
            board_->recovery_required();
        }
        return false;
    }
    OfflineSdBoard* board_{};
    pager_bus::SpiGate* gate_{};
    State state_{State::idle};
    Stage stage_{Stage::none};
    std::uint64_t lease_{};
    RawIdentity identity_{};
    sdspi_dev_handle_t handle_{};
    sdmmc_card_t card_{};
};
}  // namespace meshable::native_sd
