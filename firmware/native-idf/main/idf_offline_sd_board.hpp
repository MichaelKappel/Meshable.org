#pragma once
#include "idf_sd_session.hpp"
#include "driver/spi_master.h"
namespace meshable::native_sd {
// Fresh evidence from the future authorized physical board controller, not
// inferred from a successful SDK call. It must track removal edges (including
// remove/reinsert between samples), authorization revocation, and all clients
// including expansion. No physical implementation is attached in app_main.
struct OfflineSdEvidence {
    std::uint64_t generation{};
    bool authorized{}, present{}, all_clients_quiescent{}, rails_verified{}, cs_safe{},
        sdk_exclusive{};
    bool valid(std::uint64_t expected) const noexcept {
        return expected && generation == expected && authorized && present &&
               all_clients_quiescent && rails_verified && cs_safe && sdk_exclusive;
    }
};
class OfflineSdPlatform {
public:
    virtual ~OfflineSdPlatform() = default;
    // False guarantees no reservation or physical changes. True retains the
    // reservation even if subsequent evidence or preparation fails.
    virtual bool claim(std::uint64_t generation) noexcept = 0;
    virtual OfflineSdEvidence observe() noexcept = 0;
    virtual bool public_fat_window(std::uint64_t, const char*) noexcept { return false; }
    virtual std::uint64_t publication_epoch(std::uint64_t, const char*) const noexcept { return 0; }
    virtual std::uint64_t monotonic_us() noexcept = 0;
    // Called only after SDK device removal, host deinit and SPI bus free.
    // Must prove electrical idle/isolation, and release atomically on success.
    virtual bool finish(std::uint64_t generation) noexcept = 0;
    // Logical latch only, including after finish succeeds: inhibit all clients.
    // No implicit physical cleanup or automatic power cycle.
    virtual void latch_recovery() noexcept = 0;
};
// Owns the SDK SPI2 and SDSPI host lifecycle for an exclusive offline session.
// External platform must establish G0/G1, exact pin/polarity, safe rail/CS,
// quiescence and exclusive SDK ownership before claim. Not a live bus owner.
class IdfOfflineSdBoard final : public OfflineSdBoard {
public:
    enum class State { idle, reserved, ready, closed, fault };
    // Last attempted stage, not a claim that an SDK operation succeeded.
    enum class Stage {
        none,
        claimed,
        spi_start,
        host_start,
        ready,
        host_stop,
        spi_free,
        platform_finish,
        closed
    };
    Stage stage() const noexcept { return stage_; }
    IdfOfflineSdBoard() = default;
    explicit IdfOfflineSdBoard(OfflineSdPlatform& platform) noexcept : platform_(&platform) {}
    IdfOfflineSdBoard(const IdfOfflineSdBoard&) = delete;
    IdfOfflineSdBoard& operator=(const IdfOfflineSdBoard&) = delete;
    ~IdfOfflineSdBoard() {
        if (state_ == State::reserved || state_ == State::ready) recovery_required();
    }
    State state() const noexcept { return state_; }
    bool reserve(std::uint64_t generation) noexcept override {
        if (!platform_ || state_ != State::idle || !generation || !platform_->claim(generation))
            return false;
        generation_ = generation;
        state_ = State::reserved;
        stage_ = Stage::claimed;
        if (!fresh()) {
            recovery_required();
            return true;
        }
        spi_bus_config_t cfg{};
        cfg.mosi_io_num = pager_board::spi_mosi;
        cfg.miso_io_num = pager_board::spi_miso;
        cfg.sclk_io_num = pager_board::spi_sck;
        cfg.quadwp_io_num = -1;
        cfg.quadhd_io_num = -1;
        cfg.data4_io_num = -1;
        cfg.data5_io_num = -1;
        cfg.data6_io_num = -1;
        cfg.data7_io_num = -1;
        // Raw single-sector traffic plus SDK command overhead; explicit finite
        // candidate transfer ceiling. Actual DMA allocation/fit not verified.
        cfg.max_transfer_sz = 1024;
        stage_ = Stage::spi_start;
        if (spi_bus_initialize(SPI2_HOST, &cfg, SPI_DMA_CH_AUTO) != ESP_OK || !fresh()) {
            recovery_required();
            return true;
        }
        stage_ = Stage::host_start;
        if (sdspi_host_init() != ESP_OK || !fresh()) {
            recovery_required();
            return true;
        }
        stage_ = Stage::ready;
        state_ = State::ready;
        return true;
    }
    bool exclusive(std::uint64_t generation) noexcept override {
        if (state_ != State::ready || generation != generation_) return false;
        if (!fresh()) {
            recovery_required();
            return false;
        }
        return true;
    }
    bool public_fat_window(std::uint64_t generation, const char* path) noexcept override {
        if (!exclusive(generation)) return false;
        const bool permitted = platform_->public_fat_window(generation, path);
        return exclusive(generation) && permitted;
    }
    std::uint64_t publication_epoch(std::uint64_t generation,
                                    const char* path) const noexcept override {
        return state_ == State::ready && generation == generation_
                   ? platform_->publication_epoch(generation, path)
                   : 0;
    }
    std::uint64_t monotonic_us() noexcept override {
        if (!platform_ || (state_ != State::reserved && state_ != State::ready)) return UINT64_MAX;
        const auto now = platform_->monotonic_us();
        if (now == UINT64_MAX || now < last_) {
            recovery_required();
            return UINT64_MAX;
        }
        last_ = now;
        return now;
    }
    bool relinquish(std::uint64_t generation) noexcept override {
        if (!exclusive(generation)) return false;
        // Device removal happened in the session. Never free a live bus or
        // attempt further cleanup after an uncertain SDK result.
        stage_ = Stage::host_stop;
        if (sdspi_host_deinit() != ESP_OK || !fresh()) {
            recovery_required();
            return false;
        }
        stage_ = Stage::spi_free;
        if (spi_bus_free(SPI2_HOST) != ESP_OK || !fresh()) {
            recovery_required();
            return false;
        }
        stage_ = Stage::platform_finish;
        if (!platform_->finish(generation_)) {
            recovery_required();
            return false;
        }
        stage_ = Stage::closed;
        state_ = State::closed;
        return true;
    }
    void recovery_required() noexcept override {
        if (state_ != State::fault) {
            state_ = State::fault;
            if (platform_) platform_->latch_recovery();
        }
    }

private:
    bool fresh() noexcept {
        return platform_->observe().valid(generation_) && monotonic_us() != UINT64_MAX;
    }
    OfflineSdPlatform* platform_{};
    State state_{State::idle};
    Stage stage_{Stage::none};
    std::uint64_t generation_{}, last_{};
};
}  // namespace meshable::native_sd
