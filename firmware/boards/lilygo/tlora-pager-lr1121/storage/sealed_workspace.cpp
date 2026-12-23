#include "sealed_workspace.hpp"
#include <algorithm>
namespace meshable::pager_storage::sealed_workspace {
namespace {
constexpr std::array<std::uint8_t, 8> magic{{'M', 'S', 'W', 'S', 'E', 'A', 'L', 1}};
constexpr std::size_t salt_pos = 32;
constexpr char domain[] = "Meshable sealed workspace v1";
template <class A>
bool nonzero(const A& a) noexcept {
    return std::any_of(a.begin(), a.end(), [](auto b) { return b != 0; });
}
void put32(std::uint8_t* p, std::uint32_t n) noexcept {
    for (unsigned i = 0; i < 4; ++i)
        p[i] = static_cast<std::uint8_t>(n >> (8 * i));
}
std::uint32_t get32(const std::uint8_t* p) noexcept {
    std::uint32_t n = 0;
    for (unsigned i = 0; i < 4; ++i)
        n |= std::uint32_t(p[i]) << (8 * i);
    return n;
}
bool valid_plain(unsigned slot, const WorkspaceRecord& plain) noexcept {
    return slot < 2 && validate_record(plain) && ((workspace_word(plain, 8) - 1u) & 1u) == slot;
}
struct ScratchWipe {
    const Provider& provider;
    void* p;
    std::size_t n;
    ~ScratchWipe() { provider.wipe(p, n); }
};
}  // namespace
bool Cipher::derive_record(const SealedRecord& r, Key& key) const noexcept {
    std::array<std::uint8_t, sizeof(domain) - 1 + 32> info{};
    std::copy_n(domain, sizeof(domain) - 1, info.begin());
    std::copy_n(r.begin(), 32, info.begin() + sizeof(domain) - 1);
    return owner_ ? owner_->derive(id_, r.data() + salt_pos, info.data(), info.size(), key)
                  : provider_.derive(key_, r.data() + salt_pos, info.data(), info.size(), key);
}
Cipher::Cipher(const Key& key, const VaultId& id, const Provider& provider) noexcept
    : provider_(provider), key_(key), id_(id), ready_(nonzero(key) && nonzero(id)) {
    if (!ready_) retire();
}
Cipher::Cipher(VaultKeyOwner& owner, const VaultId& id, const Provider& provider) noexcept
    : provider_(provider), key_{}, id_(id), owner_(&owner), ready_(nonzero(id) && owner.ready(id)) {
    if (!ready_) retire();
}
Cipher::~Cipher() {
    retire();
}
void Cipher::retire() noexcept {
    ready_ = false;
    provider_.wipe(key_.data(), key_.size());
    provider_.wipe(plain_.data(), plain_.size());
    provider_.wipe(staged_.data(), staged_.size());
}
bool Cipher::seal(unsigned slot, const WorkspaceRecord& plain, SealedRecord& out) const noexcept {
    if (!ready() || !valid_plain(slot, plain)) return false;
    auto& r = staged_;
    r.fill(0);
    ScratchWipe clear{provider_, r.data(), r.size()};
    std::copy(magic.begin(), magic.end(), r.begin());
    r[8] = static_cast<std::uint8_t>(slot);
    put32(r.data() + 12, workspace_word(plain, 8));
    std::copy(id_.begin(), id_.end(), r.begin() + 16);
    if (!provider_.random(r.data() + salt_pos, 44)) return false;
    Key key{};
    ScratchWipe wipe{provider_, key.data(), key.size()};
    if (!derive_record(r, key) || !provider_.encrypt(key, plain, r)) return false;
    if (!ready()) return false;
    out = r;
    return true;
}
bool Cipher::open(unsigned slot, const SealedRecord& r, WorkspaceRecord& out) const noexcept {
    if (!ready() || slot > 1 || !std::equal(magic.begin(), magic.end(), r.begin()) ||
        r[8] != slot || r[9] || r[10] || r[11] || !get32(r.data() + 12) ||
        !std::equal(id_.begin(), id_.end(), r.begin() + 16))
        return false;
    Key key{};
    ScratchWipe wipe{provider_, key.data(), key.size()};
    auto& plain = plain_;
    ScratchWipe clear{provider_, plain.data(), plain.size()};
    if (!derive_record(r, key) || !provider_.decrypt(key, r, plain) || !valid_plain(slot, plain) ||
        workspace_word(plain, 8) != get32(r.data() + 12))
        return false;
    if (!ready()) return false;
    out = plain;
    return true;
}
bool Cipher::fingerprint(const SealedRecord& r, Digest& out) const noexcept {
    Digest value{};
    if (!ready() || !provider_.fingerprint(r, value) || !nonzero(value)) return false;
    if (!ready()) return false;
    out = value;
    return true;
}
bool Slots::checkpoint(Checkpoint& out) const noexcept {
    Checkpoint value{};
    for (unsigned i = 0; i < 2; ++i) {
        const auto& entry = current_[i];
        if (entry.state == SlotState::missing) continue;
        if (entry.state != SlotState::ok || !cipher_.fingerprint(entry.bytes, value.slots[i]))
            return false;
        value.generation = std::max(value.generation, entry.generation);
    }
    out = value;
    return true;
}
bool Slots::checkpoint_matches() const noexcept {
    if (!owner_) return true;
    Checkpoint observed{};
    return owner_->read(cipher_.vault_id(), observed) && observed == anchor_;
}
bool Slots::begin() noexcept {
    if (held_ || retired_ || !cipher_.ready() || !io_.begin()) return false;
    current_ = {};
    written_slot_ = -1;
    fault_ = false;
    held_ = true;
    prepared_ = false;
    if (owner_ && !owner_->read(cipher_.vault_id(), anchor_)) {
        (void)io_.end();
        held_ = false;
        retired_ = true;
        forget_observation();
        return false;
    }
    return true;
}
bool Slots::end() noexcept {
    if (!held_) return false;
    const bool released = io_.end();
    held_ = false;
    if (!released || fault_ || !cipher_.ready() || !checkpoint_matches()) {
        retired_ = true;
        forget_observation();
        return false;
    }
    // Never advance for a tentative read or a no-op. The complete readback
    // must have been accepted by the journal and media release must succeed.
    if (owner_ && written_slot_ >= 0) {
        Checkpoint verified{};
        if (!prepared_ || !known_ || !owner_->advance(cipher_.vault_id(), anchor_, next_) ||
            !owner_->read(cipher_.vault_id(), verified) || verified != next_) {
            retired_ = true;
            forget_observation();
            return false;
        }
        anchor_ = next_;
    }
    return true;
}
SlotState Slots::read(unsigned slot, WorkspaceRecord& out) noexcept {
    if (!held_ || fault_ || slot > 1) return SlotState::unavailable;
    auto& entry = current_[slot];
    entry = {};
    const auto state = io_.read(slot, entry.bytes);
    if (static_cast<int>(slot) == written_slot_ &&
        (state != SlotState::ok || entry.bytes != written_)) {
        commit_uncertain();
        return SlotState::unavailable;
    }
    if (state == SlotState::missing) {
        entry.state = state;
        return state;
    }
    // Authentication failure is uncertainty, not permission to publish an older
    // peer, overwrite the slot or treat the medium as uninitialized.
    if (state != SlotState::ok || !cipher_.open(slot, entry.bytes, out))
        return SlotState::unavailable;
    entry.state = SlotState::ok;
    entry.generation = workspace_word(out, 8);
    return entry.state;
}
bool Slots::pair_valid() const noexcept {
    const auto& a = current_[0];
    const auto& b = current_[1];
    bool valid = false;
    if (a.state == SlotState::missing && b.state == SlotState::missing)
        valid = creating_;
    else if (!creating_ && a.state == SlotState::ok) {
        if (b.state == SlotState::missing)
            valid = a.generation == 1;
        else if (b.state == SlotState::ok)
            valid = a.generation > b.generation ? a.generation - b.generation == 1
                                                : b.generation - a.generation == 1;
    }
    if (!valid || !owner_) return valid;
    Checkpoint value{};
    if (!checkpoint_matches() || !checkpoint(value)) return false;
    if (written_slot_ < 0 || !held_) return value == anchor_;
    const auto other = 1u - static_cast<unsigned>(written_slot_);
    return anchor_.generation != UINT32_MAX && value.generation == anchor_.generation + 1u &&
           value.slots[other] == anchor_.slots[other];
}
bool Slots::same_observation(unsigned slot) const noexcept {
    return known_ && slot < 2 && baseline_[slot].state == current_[slot].state &&
           (current_[slot].state == SlotState::missing ||
            (current_[slot].state == SlotState::ok &&
             baseline_[slot].bytes == current_[slot].bytes));
}
void Slots::remember_observation() noexcept {
    known_ = cipher_.ready() && pair_valid() && !fault_ && !retired_;
    if (known_ && owner_ && held_ && written_slot_ >= 0) {
        prepared_ = checkpoint(next_);
        known_ = prepared_;
    }
    if (known_) baseline_ = current_;
}
void Slots::forget_observation() noexcept {
    known_ = false;
    baseline_ = {};
}
void Slots::commit_uncertain() noexcept {
    if (held_ && !fault_) io_.commit_uncertain();
    fault_ = retired_ = true;
    forget_observation();
}
bool Slots::replace(unsigned slot, const WorkspaceRecord& plain) noexcept {
    if (!held_ || fault_ || slot > 1 || written_slot_ >= 0 || !pair_valid() ||
        !same_observation(0) || !same_observation(1))
        return false;
    const auto latest = std::max(current_[0].generation, current_[1].generation);
    if (latest == UINT32_MAX || workspace_word(plain, 8) != latest + 1u ||
        !cipher_.seal(slot, plain, written_))
        return false;
    creating_ = false;
    written_slot_ = static_cast<int>(slot);
    if (!io_.replace(slot, written_)) {
        commit_uncertain();
        return false;
    }
    return true;
}
}  // namespace meshable::pager_storage::sealed_workspace
