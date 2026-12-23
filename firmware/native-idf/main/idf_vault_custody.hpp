#pragma once
#include "idf_sealed_crypto.hpp"
#include "storage/checkpoint_record.hpp"
#include <algorithm>
namespace meshable::native_crypto {
// The external backend must enforce exact-vault authorization and exclusive
// qualified custody. This adapter does NOT provide a hardware key store.
// It requests only derived record keys, never an exported master key.
class VaultDerivationSource {
public:
    virtual ~VaultDerivationSource() = default;
    virtual bool qualified(const VaultId&) const noexcept = 0;
    virtual bool acquire(const VaultId&) noexcept = 0;
    virtual bool derive_record(const VaultId&, const std::uint8_t*, const std::uint8_t*,
                               std::size_t, Key&) noexcept = 0;
    virtual bool release_checked() noexcept = 0;
};
// Exact v1 derivation domain and canonical slot/generation header.
inline bool valid_record_scope(const VaultId& id, const std::uint8_t* info,
                               std::size_t n) noexcept {
    constexpr char domain[] = "Meshable sealed workspace v1";
    constexpr std::size_t prefix = sizeof(domain) - 1;
    constexpr std::array<std::uint8_t, 8> magic{{'M', 'S', 'W', 'S', 'E', 'A', 'L', 1}};
    if (!info || n != prefix + 32 || !checkpoint_record::nonzero(id) ||
        !std::equal(domain, domain + prefix, info) ||
        !std::equal(magic.begin(), magic.end(), info + prefix) ||
        !std::equal(id.begin(), id.end(), info + prefix + 16))
        return false;
    const auto* h = info + prefix;
    std::uint32_t generation = 0;
    for (unsigned i = 0; i < 4; ++i)
        generation |= std::uint32_t(h[12 + i]) << (8 * i);
    return generation && h[8] == ((generation - 1u) & 1u) && !h[9] && !h[10] && !h[11];
}
class ScopedVaultKey final : public VaultKeyOwner {
public:
    ScopedVaultKey(VaultDerivationSource& source, const VaultId& id) noexcept
        : source_(source), id_(id) {}
    ScopedVaultKey(const ScopedVaultKey&) = delete;
    ScopedVaultKey& operator=(const ScopedVaultKey&) = delete;
    bool ready(const VaultId& id) const noexcept override {
        return !retired_ && id == id_ && source_.qualified(id_);
    }
    bool derive(const VaultId& id, const std::uint8_t* salt, const std::uint8_t* info,
                std::size_t n, Key& out) noexcept override {
        if (!ready(id) || !salt || !valid_record_scope(id_, info, n)) return false;
        if (!source_.acquire(id_)) return false;
        Key scratch{};
        const bool derived = source_.derive_record(id_, salt, info, n, scratch);
        const bool released = source_.release_checked();
        const bool ok = derived && released && source_.qualified(id_) &&
                        std::any_of(scratch.begin(), scratch.end(), [](auto b) { return b != 0; });
        if (ok)
            out = scratch;
        else
            retired_ = true;
        mbedtls_platform_zeroize(scratch.data(), scratch.size());
        return ok;
    }
    void retire() noexcept { retired_ = true; }

private:
    VaultDerivationSource& source_;
    const VaultId id_;
    bool retired_{};
};
// Session-local exact continuity guard for an independently trusted durable
// CheckpointOwner. A fresh session still relies on the backend's freshness;
// this is not NVS, provisioning, repair or persistent rollback resistance.
class CheckedCheckpoint final : public CheckpointOwner {
public:
    CheckedCheckpoint(CheckpointOwner& backend, const VaultId& id) noexcept
        : backend_(backend), id_(id) {}
    CheckedCheckpoint(const CheckedCheckpoint&) = delete;
    CheckedCheckpoint& operator=(const CheckedCheckpoint&) = delete;
    bool read(const VaultId& id, Checkpoint& out) noexcept override {
        if (retired_ || id != id_) return false;
        Checkpoint value{};
        if (!backend_.read(id_, value) || !checkpoint_record::valid(value) ||
            (known_ && value != last_)) {
            retired_ = true;
            return false;
        }
        last_ = value;
        known_ = true;
        out = value;
        return true;
    }
    bool advance(const VaultId& id, const Checkpoint& expected,
                 const Checkpoint& next) noexcept override {
        if (retired_ || id != id_ || !known_ || expected != last_ ||
            !checkpoint_record::adjacent(expected, next))
            return false;
        Checkpoint observed{};
        if (!read(id_, observed) || !backend_.advance(id_, expected, next) ||
            !backend_.read(id_, observed) || observed != next) {
            retired_ = true;
            return false;
        }
        last_ = next;
        return true;
    }
    bool retired() const noexcept { return retired_; }

private:
    CheckpointOwner& backend_;
    const VaultId id_;
    Checkpoint last_{};
    bool known_{}, retired_{};
};
}  // namespace meshable::native_crypto
