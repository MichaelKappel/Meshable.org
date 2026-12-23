#pragma once
#include "idf_offline_sd_board.hpp"
#include "idf_sd_detect.hpp"
namespace meshable::native_sd {
// Electrical owner supplies continuously monitored evidence, not a static
// permission flag. No implementation may fabricate continuity from polling.
// All methods run in the same serialized dispatcher as SpiGate. An ISR/edge
// producer must be safely synchronized by the external owner before snapshot.
struct PreparedSdConditions {
    std::uint64_t generation{}, edge_epoch{}, now_us{};
    bool authorized{}, continuity{}, sole_i2c{}, all_clients_quiescent{}, rails_verified{},
        cs_safe{}, sdk_exclusive{};
    bool valid(std::uint64_t expected) const noexcept {
        return expected && generation == expected && edge_epoch && now_us != UINT64_MAX &&
               authorized && continuity && sole_i2c && all_clients_quiescent && rails_verified &&
               cs_safe && sdk_exclusive;
    }
};
class PreparedSdOwner {
public:
    virtual ~PreparedSdOwner() = default;
    // Claim an already prepared, electrically verified offline window. False
    // guarantees no side effect; true retains ownership until clean finish.
    virtual bool claim_prepared(std::uint64_t generation) noexcept = 0;
    virtual PreparedSdConditions snapshot() noexcept = 0;
    // Explicitly authorize the public fixture card and sole FAT/VFS namespace.
    virtual bool public_fat_window(std::uint64_t, const char*) noexcept { return false; }
    // Independently latched full custody, not merely the sampled card edge.
    // Must cover exact namespace, I2C preparation, clock/reset and every
    // electrical/authorization loss. No bus reads, waits or recovery here.
    virtual std::uint64_t publication_epoch(std::uint64_t, const char*) const noexcept { return 0; }
    // Must atomically recheck generation, edge epoch and electrical isolation
    // and release the external reservation only on success. No auto power cut.
    virtual bool finish_prepared(std::uint64_t generation, std::uint64_t epoch) noexcept = 0;
    // Must inhibit all external clients even after finish_prepared succeeded.
    // The dispatcher must not resume clients before the session commits release.
    virtual void latch_recovery() noexcept = 0;
};
// Concrete logical OfflineSdPlatform: binds the guarded XL9555 detector to
// a prepared electrical owner, brackets every read with continuity evidence,
// and never releases a faulted reservation. No rail/CS writes or ISR binding.
class IdfPreparedSdPlatform final : public OfflineSdPlatform {
public:
    enum class State { idle, held, closed, fault };
    IdfPreparedSdPlatform() = default;
    IdfPreparedSdPlatform(PreparedSdOwner& owner, IdfSdDetect& detector) noexcept
        : owner_(&owner), detector_(&detector) {}
    IdfPreparedSdPlatform(const IdfPreparedSdPlatform&) = delete;
    IdfPreparedSdPlatform& operator=(const IdfPreparedSdPlatform&) = delete;
    ~IdfPreparedSdPlatform() {
        if (state_ == State::held) latch_recovery();
    }
    State state() const noexcept { return state_; }
    bool claim(std::uint64_t generation) noexcept override {
        if (!owner_ || !detector_ || state_ != State::idle || !generation ||
            !owner_->claim_prepared(generation))
            return false;
        generation_ = generation;
        state_ = State::held;
        const auto initial = owner_->snapshot();
        if (!initial.valid(generation_)) {
            latch_recovery();
            return true;
        }
        epoch_ = initial.edge_epoch;
        last_ = initial.now_us;
        (void)observe();  // true retains the claim even when validation faults
        return true;
    }
    OfflineSdEvidence observe() noexcept override {
        if (state_ != State::held) return {};
        const auto before = owner_->snapshot();
        if (!accept(before)) {
            latch_recovery();
            return {};
        }
        const auto present =
            detector_->sample_checked([&]() noexcept { return accept(owner_->snapshot()); });
        const auto after = owner_->snapshot();
        if (present != IdfSdDetect::Presence::present || !accept(after)) {
            latch_recovery();
            return {};
        }
        return {generation_, true, true, true, true, true, true};
    }
    bool public_fat_window(std::uint64_t generation, const char* path) noexcept override {
        if (generation != generation_ || !observe().valid(generation_)) return false;
        const bool permitted = owner_->public_fat_window(generation, path);
        return observe().valid(generation_) && permitted;
    }
    std::uint64_t publication_epoch(std::uint64_t generation,
                                    const char* path) const noexcept override {
        return state_ == State::held && generation == generation_
                   ? owner_->publication_epoch(generation, path)
                   : 0;
    }
    std::uint64_t monotonic_us() noexcept override {
        if (state_ != State::held) return UINT64_MAX;
        const auto evidence = owner_->snapshot();
        if (!accept(evidence) || !detector_->prepared_current()) {
            latch_recovery();
            return UINT64_MAX;
        }
        return last_;
    }
    bool finish(std::uint64_t generation) noexcept override {
        if (state_ != State::held || generation != generation_ || !observe().valid(generation_) ||
            !owner_->finish_prepared(generation_, epoch_)) {
            if (state_ == State::held) latch_recovery();
            return false;
        }
        state_ = State::closed;
        return true;
    }
    void latch_recovery() noexcept override {
        if (state_ == State::held || state_ == State::closed) {
            state_ = State::fault;
            owner_->latch_recovery();
        }
    }

private:
    bool accept(const PreparedSdConditions& c) noexcept {
        if (!c.valid(generation_) || c.edge_epoch != epoch_ || c.now_us < last_) return false;
        last_ = c.now_us;
        return true;
    }
    PreparedSdOwner* owner_{};
    IdfSdDetect* detector_{};
    State state_{State::idle};
    std::uint64_t generation_{}, epoch_{}, last_{};
};
}  // namespace meshable::native_sd
