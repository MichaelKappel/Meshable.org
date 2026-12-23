#include "idf_sealed_probe.hpp"
#include "idf_record_entropy.hpp"
#include "idf_vault_custody.hpp"
#include <algorithm>
namespace meshable::native_crypto {
namespace {
class VectorSource final : public RecordEntropySource {
public:
    bool acquire_qualified() noexcept override {
        if (held_ || used_ >= 2) return false;
        held_ = true;
        return true;
    }
    bool read(std::uint8_t* out, std::size_t n) noexcept override {
        if (!held_ || n != 44) return false;
        ++used_;
        std::fill_n(out, 32, used_);
        std::fill_n(out + 32, 12, used_ + 2);
        return true;
    }
    bool release_checked() noexcept override {
        if (!held_) return false;
        held_ = false;
        return true;
    }

private:
    unsigned used_{};
    bool held_{};
};
// Public vector-only derivation backend. No real key store or hardware use.
class VectorKeySource final : public VaultDerivationSource {
public:
    explicit VectorKeySource(const Provider& p) : provider_(p) {}
    bool qualified(const VaultId& id) const noexcept override { return id == VaultId{4, 5, 6}; }
    bool acquire(const VaultId& id) noexcept override {
        if (held_ || !qualified(id)) return false;
        held_ = true;
        return true;
    }
    bool derive_record(const VaultId& id, const std::uint8_t* salt, const std::uint8_t* info,
                       std::size_t n, Key& out) noexcept override {
        return held_ && qualified(id) && provider_.derive(Key{1, 2, 3}, salt, info, n, out);
    }
    bool release_checked() noexcept override {
        if (!held_) return false;
        held_ = false;
        return true;
    }

private:
    const Provider& provider_;
    bool held_{};
};
// Large public test scratch is static, not nested in the 8 KiB entry stack.
// Single serialized one-shot diagnostic; no filesystem, RNG or provisioning.
struct Probe {
    VectorSource source;
    RecordEntropy entropy{source};
    MbedTls provider{&entropy};
    VectorKeySource keys{provider};
    ScopedVaultKey custody{keys, VaultId{4, 5, 6}};
    Cipher cipher{custody, VaultId{4, 5, 6}, provider};
    pager_storage::Workspace workspace;
    pager_storage::WorkspaceRecord plain{}, out{};
    SealedRecord wire{};
};
}  // namespace
bool public_vector_probe() noexcept {
    static Probe p;
    // Independent Python HKDF-SHA256/AESGCM vectors for empty v1 workspace,
    // generation 1/2, slots 0/1, distinct public salts and IVs.
    constexpr std::array<Digest, 2> expected{
        {Digest{0xcd, 0x5f, 0xcc, 0xb8, 0x2e, 0x65, 0xac, 0xf2, 0xd1, 0xf4, 0xb1,
                0x2d, 0xef, 0x9f, 0x63, 0x1e, 0xfb, 0xc6, 0x05, 0x65, 0x61, 0x15,
                0xad, 0x60, 0x88, 0x66, 0x3f, 0x95, 0xfb, 0x5d, 0x8c, 0x45},
         Digest{0x4f, 0x0d, 0xae, 0xc4, 0x38, 0x1f, 0x68, 0x9d, 0x22, 0xa2, 0x8d,
                0x48, 0xa9, 0x79, 0xa6, 0xca, 0x8e, 0xac, 0x92, 0x33, 0x11, 0x13,
                0x45, 0x10, 0xa1, 0x6a, 0x80, 0xec, 0xff, 0x80, 0xa0, 0xb4}}};
    bool ok = true;
    for (unsigned slot = 0; slot < 2 && ok; ++slot) {
        Digest actual{};
        ok = pager_storage::encode_workspace(p.workspace, slot + 1, p.plain) &&
             p.cipher.seal(slot, p.plain, p.wire) && p.cipher.fingerprint(p.wire, actual) &&
             actual == expected[slot] && p.cipher.open(slot, p.wire, p.out) && p.out == p.plain;
        // The caller output must remain unchanged on wrong slot or tamper,
        // including authenticated salt, IV, ciphertext and tag boundaries.
        if (ok) ok = !p.cipher.open(1u - slot, p.wire, p.out) && p.out == p.plain;
        for (auto pos :
             {std::size_t{0}, std::size_t{12}, std::size_t{16}, std::size_t{32}, std::size_t{64},
              header_size, header_size + pager_storage::workspace_size - 1, p.wire.size() - 1}) {
            if (!ok) break;
            p.wire[pos] ^= 1;
            ok = !p.cipher.open(slot, p.wire, p.out) && p.out == p.plain;
            p.wire[pos] ^= 1;
        }
    }
    // Source is exhausted. Failed seal must preserve the previously checked
    // wire, and the existing record remains readable until explicit retirement.
    Digest after{};
    ok = ok && !p.cipher.seal(1, p.plain, p.wire) && p.cipher.fingerprint(p.wire, after) &&
         after == expected[1] && p.cipher.open(1, p.wire, p.out) && p.out == p.plain;
    p.cipher.retire();
    p.custody.retire();
    p.entropy.retire();
    return ok && !p.cipher.ready() && !p.cipher.open(1, p.wire, p.out) && p.out == p.plain;
}
}  // namespace meshable::native_crypto
