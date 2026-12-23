#pragma once
#include "idf_vault_custody.hpp"
#include "esp_hmac.h"
namespace meshable::native_crypto {
// Optional device-bound custody candidate, not a selected provisioning policy.
// Authority must attest a dedicated, high-entropy, read-protected upstream
// HMAC key, its independently reviewed vault commitment, and serialized
// access for the entire nonzero lease epoch. Transient loss must be latched.
class HmacVaultAuthority {
public:
    virtual ~HmacVaultAuthority() = default;
    virtual bool permitted(const VaultId&, hmac_key_id_t, const Digest&) const noexcept = 0;
    virtual bool acquire(const VaultId&, hmac_key_id_t, const Digest&, std::uint64_t&) noexcept = 0;
    virtual bool qualified(std::uint64_t) const noexcept = 0;
    virtual bool release_checked(std::uint64_t) noexcept = 0;
    virtual void latch_uncertain() noexcept = 0;
};
class IdfHmacVault final : public VaultDerivationSource {
public:
    IdfHmacVault() = default;
    IdfHmacVault(HmacVaultAuthority& authority, const VaultId& id, hmac_key_id_t slot,
                 const Digest& commitment) noexcept
        : authority_(&authority), id_(id), slot_(slot), commitment_(commitment) {}
    IdfHmacVault(const IdfHmacVault&) = delete;
    IdfHmacVault& operator=(const IdfHmacVault&) = delete;
    ~IdfHmacVault() override {
        if (held_) fail();
    }
    bool qualified(const VaultId& id) const noexcept override {
        return authority_ && !retired_ && id == id_ && checkpoint_record::nonzero(id_) &&
               checkpoint_record::nonzero(commitment_) && slot_ >= HMAC_KEY0 &&
               slot_ <= HMAC_KEY5 && authority_->permitted(id_, slot_, commitment_) &&
               (!held_ || fresh());
    }
    bool acquire(const VaultId& id) noexcept override {
        if (held_ || !qualified(id)) return false;
        if (!authority_->acquire(id_, slot_, commitment_, epoch_)) return false;
        held_ = true;
        used_ = false;
        success_ = false;
        if (!fresh()) {
            fail();
            return false;
        }
        return true;
    }
    bool derive_record(const VaultId& id, const std::uint8_t* salt, const std::uint8_t* info,
                       std::size_t n, Key& out) noexcept override {
        if (!held_ || retired_) return false;
        if (used_) {
            fail();
            return false;
        }
        used_ = true;
        if (!qualified(id) || !salt || !valid_record_scope(id, info, n)) {
            fail();
            return false;
        }
        constexpr char domain[] = "Meshable vault master HMAC v1";
        std::array<std::uint8_t, sizeof(domain) - 1 + VaultId{}.size()> message{};
        std::copy_n(domain, sizeof(domain) - 1, message.begin());
        std::copy(id_.begin(), id_.end(), message.begin() + sizeof(domain) - 1);
        Key root{}, derived{};
        Digest actual{};
        MbedTls provider;
        // The eFuse root never enters CPU memory. Its per-vault HMAC result
        // DOES, briefly; wipe it on every branch. No claim of nonexportable
        // derived keys, runtime isolation, freshness or backup portability.
        const bool ok =
            esp_hmac_calculate(slot_, message.data(), message.size(), root.data()) == ESP_OK &&
            fresh() && checkpoint_record::nonzero(root) &&
            mbedtls_sha256(root.data(), root.size(), actual.data(), 0) == 0 &&
            actual == commitment_ && fresh() && provider.derive(root, salt, info, n, derived) &&
            checkpoint_record::nonzero(derived) && fresh();
        if (ok) {
            out = derived;
            success_ = true;
        } else
            fail();
        provider.wipe(root.data(), root.size());
        provider.wipe(derived.data(), derived.size());
        provider.wipe(actual.data(), actual.size());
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
        if (!success_ || !qualified(id_)) {
            fail();
            return false;
        }
        return true;
    }
    bool retired() const noexcept { return retired_; }

private:
    bool fresh() const noexcept {
        return authority_ && held_ && epoch_ && authority_->qualified(epoch_) &&
               authority_->permitted(id_, slot_, commitment_);
    }
    void fail() noexcept {
        if (!retired_) {
            retired_ = true;
            authority_->latch_uncertain();
        }
    }
    HmacVaultAuthority* authority_{};
    const VaultId id_{};
    const hmac_key_id_t slot_{HMAC_KEY0};
    const Digest commitment_{};
    std::uint64_t epoch_{};
    bool held_{}, used_{}, success_{}, retired_{};
};
}  // namespace meshable::native_crypto
