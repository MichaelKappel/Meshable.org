#pragma once
#include "sealed_workspace.hpp"
#include <algorithm>
namespace meshable::pager_storage::sealed_workspace::checkpoint_record {
// Byte-compatible with the existing host checkpoint fixture. The SHA-256
// trailer detects corruption; it is NOT a MAC or an anti-rollback witness.
// Authenticity and freshness belong to the independently qualified owner.
using Record = std::array<std::uint8_t, 124>;
using Hash = bool (*)(const std::uint8_t*, std::size_t, Digest&) noexcept;
inline constexpr std::array<std::uint8_t, 8> magic{'M', 'S', 'W', 'C', 'P', 1, 0, 0};
inline constexpr std::size_t digest_offset = 92;
template <class Bytes>
bool nonzero(const Bytes& bytes) noexcept {
    return std::any_of(bytes.begin(), bytes.end(), [](auto b) { return b != 0; });
}
inline bool valid(const Checkpoint& c) noexcept {
    return nonzero(c.slots[0]) == (c.generation >= 1) && nonzero(c.slots[1]) == (c.generation >= 2);
}
inline bool adjacent(const Checkpoint& old, const Checkpoint& next) noexcept {
    if (!valid(old) || !valid(next) || old.generation == UINT32_MAX ||
        next.generation != old.generation + 1u)
        return false;
    const unsigned changed = (next.generation - 1u) & 1u, peer = 1u - changed;
    return next.slots[peer] == old.slots[peer] && next.slots[changed] != old.slots[changed];
}
inline bool encode(const VaultId& id, const Checkpoint& c, Hash hash, Record& out) noexcept {
    if (!hash || !nonzero(id) || !valid(c)) return false;
    Record r{};
    std::copy(magic.begin(), magic.end(), r.begin());
    std::copy(id.begin(), id.end(), r.begin() + 8);
    for (unsigned i = 0; i < 4; ++i)
        r[24 + i] = static_cast<std::uint8_t>(c.generation >> (8 * i));
    for (unsigned i = 0; i < 2; ++i)
        std::copy(c.slots[i].begin(), c.slots[i].end(), r.begin() + 28 + 32 * i);
    Digest d{};
    if (!hash(r.data(), digest_offset, d)) return false;
    std::copy(d.begin(), d.end(), r.begin() + digest_offset);
    out = r;
    return true;
}
inline bool decode(const VaultId& id, const Record& r, Hash hash, Checkpoint& out) noexcept {
    Digest d{};
    if (!hash || !nonzero(id) || !std::equal(magic.begin(), magic.end(), r.begin()) ||
        !std::equal(id.begin(), id.end(), r.begin() + 8) || !hash(r.data(), digest_offset, d) ||
        !std::equal(d.begin(), d.end(), r.begin() + digest_offset))
        return false;
    Checkpoint c{};
    for (unsigned i = 0; i < 4; ++i)
        c.generation |= std::uint32_t(r[24 + i]) << (8 * i);
    for (unsigned i = 0; i < 2; ++i)
        std::copy_n(r.begin() + 28 + 32 * i, 32, c.slots[i].begin());
    if (!valid(c)) return false;
    out = c;
    return true;
}
}  // namespace meshable::pager_storage::sealed_workspace::checkpoint_record
