#pragma once
#include "idf_sealed_crypto.hpp"
#include <algorithm>
namespace meshable::native_crypto {
// An external, serialized board entropy owner must establish and retain a
// qualified source for the entire lease. Merely having an RNG API or an
// external LoRa radio is not proof. No ADC/RF enablement is performed here.
class RecordEntropySource {
public:
    virtual ~RecordEntropySource() = default;
    virtual bool acquire_qualified() noexcept = 0;
    virtual bool read(std::uint8_t*, std::size_t) noexcept = 0;
    virtual bool release_checked() noexcept = 0;
};
// Scoped adapter exclusively for the v1 record salt+IV. Failed reads or
// uncertain release permanently retire this instance; no retry or fallback.
// The caller serializes all operations and owns source lifetime. This is not
// a hardware RNG or a production key-provisioning interface.
class RecordEntropy final : public Entropy {
public:
    explicit RecordEntropy(RecordEntropySource& source) noexcept : source_(source) {}
    RecordEntropy(const RecordEntropy&) = delete;
    RecordEntropy& operator=(const RecordEntropy&) = delete;
    bool fill(std::uint8_t* out, std::size_t n) const noexcept override {
        if (!out || n != 44 || retired_) return false;
        std::array<std::uint8_t, 44> scratch{};
        if (!source_.acquire_qualified()) return false;
        const bool read = source_.read(scratch.data(), scratch.size());
        const bool released = source_.release_checked();
        // Repetition of the complete previous sample is a fault signal, not
        // a statistical entropy qualification or a persistent nonce ledger.
        const bool ok =
            read && released &&
            std::any_of(scratch.begin(), scratch.end(), [](auto b) { return b != 0; }) &&
            (!have_previous_ || scratch != previous_);
        if (ok) {
            std::copy(scratch.begin(), scratch.end(), out);
            previous_ = scratch;
            have_previous_ = true;
        } else
            retired_ = true;
        mbedtls_platform_zeroize(scratch.data(), scratch.size());
        return ok;
    }
    bool retired() const noexcept { return retired_; }
    void retire() noexcept {
        retired_ = true;
        mbedtls_platform_zeroize(previous_.data(), previous_.size());
    }
    ~RecordEntropy() override { retire(); }

private:
    RecordEntropySource& source_;
    mutable bool retired_{}, have_previous_{};
    mutable std::array<std::uint8_t, 44> previous_{};
};
}  // namespace meshable::native_crypto
