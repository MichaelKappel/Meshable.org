#pragma once
#include <array>
#include <cstdint>
#include <string_view>
namespace meshable::simulator::vault {
// Offline public profile fixture only. Never an identity key or production vault format.
constexpr std::string_view fixture_phrase = "PUBLIC FIXTURE";
constexpr std::size_t record_size = 140;
using Record = std::array<unsigned char, record_size>;
struct Profile {
    std::uint32_t mt{1}, mc{1};
    bool valid() const noexcept { return mt >= 1 && mt <= 9999 && mc >= 1 && mc <= 9999; }
    bool operator==(const Profile& o) const noexcept { return mt == o.mt && mc == o.mc; }
};
using VaultId = std::array<unsigned char, 16>;
struct Decoded {
    std::uint64_t generation{};
    Profile profile{};
    VaultId id{};
};
bool new_id(VaultId&) noexcept;
bool seal(const Decoded&, std::string_view, Record&) noexcept;
bool open(const Record&, std::string_view, Decoded&) noexcept;
}  // namespace meshable::simulator::vault
