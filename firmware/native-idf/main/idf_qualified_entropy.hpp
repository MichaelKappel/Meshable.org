#pragma once
#include "idf_record_entropy.hpp"
#include "esp_random.h"
namespace meshable::native_crypto {
// A separate board entropy owner must prove the active ESP32-S3 internal
// entropy source (not the external LoRa radio), safe ADC/RF ownership and
// uninterrupted qualification for the whole lease. Epochs must change on
// any lost qualification; false acquisition means no lease was obtained.
// Release success attests the full lease and checked relinquishment.
class IdfEntropyAuthority {
public:
    virtual ~IdfEntropyAuthority() = default;
    virtual bool acquire(std::uint64_t& epoch) noexcept = 0;
    virtual bool qualified(std::uint64_t epoch) const noexcept = 0;
    virtual bool release_checked(std::uint64_t epoch) noexcept = 0;
    virtual void latch_uncertain() noexcept = 0;
};
// SDK binding only. Does not start ADC/Wi-Fi/BLE, provision keys or infer
// entropy health from successful sampling. No automatic physical cleanup.
class IdfQualifiedEntropy final : public RecordEntropySource {
public:
    IdfQualifiedEntropy() = default;
    explicit IdfQualifiedEntropy(IdfEntropyAuthority& authority) noexcept
        : authority_(&authority) {}
    IdfQualifiedEntropy(const IdfQualifiedEntropy&) = delete;
    IdfQualifiedEntropy& operator=(const IdfQualifiedEntropy&) = delete;
    ~IdfQualifiedEntropy() override {
        if (held_) fail();
    }
    bool acquire_qualified() noexcept override {
        if (!authority_ || retired_ || held_) return false;
        std::uint64_t epoch{};
        if (!authority_->acquire(epoch)) return false;
        held_ = true;
        epoch_ = epoch;
        read_ = false;
        if (!fresh()) {
            fail();
            return false;
        }
        return true;
    }
    bool read(std::uint8_t* out, std::size_t n) noexcept override {
        if (!held_ || retired_ || read_ || !out || n != 44) return false;
        if (!fresh()) {
            fail();
            return false;
        }
        std::array<std::uint8_t, 44> scratch{};
        // The SDK call is void; success cannot be inferred from return alone.
        esp_fill_random(scratch.data(), scratch.size());
        read_ = true;
        const bool ok = fresh();
        if (ok)
            std::copy(scratch.begin(), scratch.end(), out);
        else
            fail();
        mbedtls_platform_zeroize(scratch.data(), scratch.size());
        return ok;
    }
    bool release_checked() noexcept override {
        if (!held_ || retired_) return false;
        if (!fresh() || !authority_->release_checked(epoch_)) {
            fail();
            return false;
        }
        held_ = false;
        epoch_ = 0;
        return true;
    }
    bool retired() const noexcept { return retired_; }

private:
    bool fresh() const noexcept {
        return authority_ && held_ && epoch_ && authority_->qualified(epoch_);
    }
    void fail() noexcept {
        if (!retired_) {
            retired_ = true;
            authority_->latch_uncertain();
        }
    }
    IdfEntropyAuthority* authority_{};
    std::uint64_t epoch_{};
    bool held_{}, read_{}, retired_{};
};
}  // namespace meshable::native_crypto
