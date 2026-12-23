#pragma once
// Shared research candidate. No device key provisioning, plaintext
// migration, production data or target linkage. Externally supplied high entropy
// key + independently retained vault identity; never use a password as the key.
#include "sd_workspace.hpp"
namespace meshable::pager_storage::sealed_workspace {
using namespace pager_storage;
using Key = std::array<std::uint8_t, 32>;
using Digest = std::array<std::uint8_t, 32>;
using VaultId = std::array<std::uint8_t, 16>;
constexpr std::size_t header_size = 76, tag_size = 16;
using SealedRecord = std::array<std::uint8_t, header_size + workspace_size + tag_size>;
// All operations are serialized by the caller. The provider must outlive the
// cipher; it may write partial scratch on failure, never caller output.
class Provider {
public:
    virtual ~Provider() = default;
    virtual bool random(std::uint8_t* out, std::size_t n) const noexcept = 0;
    virtual bool derive(const Key&, const std::uint8_t* salt, const std::uint8_t* info,
                        std::size_t info_size, Key&) const noexcept = 0;
    virtual bool encrypt(const Key&, const WorkspaceRecord&, SealedRecord&) const noexcept = 0;
    virtual bool decrypt(const Key&, const SealedRecord&, WorkspaceRecord&) const noexcept = 0;
    virtual bool fingerprint(const SealedRecord&, Digest&) const noexcept = 0;
    virtual void wipe(void*, std::size_t) const noexcept = 0;
};
// External custody boundary: a serialized owner derives a record key for
// the exact vault; the cipher never retains a master key in this mode.
// Qualification, lifetime and rollback protection belong to the owner.
class VaultKeyOwner {
public:
    virtual ~VaultKeyOwner() = default;
    virtual bool ready(const VaultId&) const noexcept = 0;
    virtual bool derive(const VaultId&, const std::uint8_t* salt, const std::uint8_t* info,
                        std::size_t info_size, Key&) noexcept = 0;
};
class Cipher {
public:
    Cipher(const Key& key, const VaultId& id, const Provider&) noexcept;
    Cipher(VaultKeyOwner&, const VaultId& id, const Provider&) noexcept;
    ~Cipher();
    // Call only after all storage operations and tentative publications are drained.
    void retire() noexcept;
    Cipher(const Cipher&) = delete;
    Cipher& operator=(const Cipher&) = delete;
    bool ready() const noexcept { return ready_ && (!owner_ || owner_->ready(id_)); }
    const VaultId& vault_id() const noexcept { return id_; }
    bool fingerprint(const SealedRecord& r, Digest& out) const noexcept;
    bool seal(unsigned slot, const WorkspaceRecord&, SealedRecord&) const noexcept;
    bool open(unsigned slot, const SealedRecord&, WorkspaceRecord&) const noexcept;

private:
    bool derive_record(const SealedRecord&, Key&) const noexcept;
    const Provider& provider_;
    Key key_;
    const VaultId id_;
    VaultKeyOwner* const owner_{nullptr};
    bool ready_;
    // Fixed owned scratch avoids nested 5 KiB temporary records on target stacks.
    mutable WorkspaceRecord plain_{};
    mutable SealedRecord staged_{};
};
class SealedSlots : public JournalAccess {
public:
    virtual SlotState read(unsigned, SealedRecord&) noexcept = 0;
    virtual bool replace(unsigned, const SealedRecord&) noexcept = 0;
};
// A separately trusted owner retains this exact per-vault checkpoint outside
// the removable medium. Generation zero is an explicitly provisioned empty
// vault, not an absent record. Digest fields are over complete ciphertext slots.
struct Checkpoint {
    std::uint32_t generation{};
    std::array<Digest, 2> slots{};
    bool operator==(const Checkpoint& b) const noexcept {
        return generation == b.generation && slots == b.slots;
    }
    bool operator!=(const Checkpoint& b) const noexcept { return !(*this == b); }
};
// Contract: serialized, independently durable and rollback-resistant. The
// owner must never auto-create a missing vault or report uncertain persistence
// as success. An advance is an atomic exact compare-and-set, not a reset API.
// The owner and media claim must share exclusive lifetime/authorization.
class CheckpointOwner {
public:
    virtual ~CheckpointOwner() = default;
    virtual bool read(const VaultId&, Checkpoint&) noexcept = 0;
    virtual bool advance(const VaultId&, const Checkpoint& expected,
                         const Checkpoint& next) noexcept = 0;
};
// Adapt only to the existing serialized workspace journal. Preserve exact
// authenticated physical bytes as well as canonical plaintext slot identity.
class Slots final : public WorkspaceSlots {
public:
    enum class Provision { open_existing, create_new };
    Slots(SealedSlots& io, const Cipher& cipher, Provision provision) noexcept
        : io_(io), cipher_(cipher), creating_(provision == Provision::create_new) {}
    // Existing research fixture mode is deliberately separate from anchored mode.
    Slots(SealedSlots& io, const Cipher& cipher, Provision provision,
          CheckpointOwner& owner) noexcept
        : io_(io), cipher_(cipher), owner_(&owner), creating_(provision == Provision::create_new) {}
    Slots(const Slots&) = delete;
    Slots& operator=(const Slots&) = delete;
    ~Slots() override {
        if (held_) io_.commit_uncertain();
    }
    bool begin() noexcept override;
    bool end() noexcept override;
    SlotState read(unsigned, WorkspaceRecord&) noexcept override;
    bool replace(unsigned, const WorkspaceRecord&) noexcept override;
    bool pair_valid() const noexcept override;
    bool same_observation(unsigned) const noexcept override;
    void remember_observation() noexcept override;
    void forget_observation() noexcept override;
    void commit_uncertain() noexcept override;

private:
    struct Observation {
        SlotState state{SlotState::unavailable};
        SealedRecord bytes{};
        std::uint32_t generation{};
    };
    using Pair = std::array<Observation, 2>;
    bool checkpoint(Checkpoint&) const noexcept;
    bool checkpoint_matches() const noexcept;
    SealedSlots& io_;
    const Cipher& cipher_;
    CheckpointOwner* const owner_{nullptr};
    Pair current_{}, baseline_{};
    Checkpoint anchor_{}, next_{};
    bool prepared_{};
    SealedRecord written_{};
    int written_slot_{-1};
    bool creating_{}, known_{}, held_{}, fault_{}, retired_{};
};
}  // namespace meshable::pager_storage::sealed_workspace
