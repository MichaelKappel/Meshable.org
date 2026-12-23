#pragma once
#include "fat32_inspect.hpp"
namespace meshable::pager_storage {
// Read-only candidate discovery. Never converts a result into format consent.
// One raw-reader owner, current exclusive lease, 512-byte logical sectors.
enum class LayoutResult { unknown, unavailable, other_layout, exfat_candidate, fat32_candidate };
struct LayoutInspection {
    LayoutResult result{LayoutResult::unknown};
    VolumeExtent extent{};
    std::uint64_t fat32_volume_sectors{};
};
inline LayoutInspection inspect_card_layout(SectorReader& reader, MediaAccess& owner,
                                            std::uint64_t lease, std::uint64_t capacity) noexcept {
    using exfat_detail::le;
    if (!lease || !owner.valid(lease)) return {LayoutResult::unavailable, {}};
    if (capacity < 24) return {};
    Sector512 first{};
    if (!reader.read_sector(0, first) || !owner.valid(lease))
        return {LayoutResult::unavailable, {}};
    auto verify_exfat = [&](VolumeExtent extent) noexcept -> LayoutInspection {
        const auto r = inspect_exfat(reader, owner, lease, extent);
        if (r == ExfatResult::unavailable) return {LayoutResult::unavailable, {}};
        if (r == ExfatResult::boot_regions_valid) return {LayoutResult::exfat_candidate, extent};
        return {};
    };
    // A volume boot signature is not evidence that an MBR is present.
    constexpr std::uint8_t magic[] = {0xeb, 0x76, 0x90, 'E', 'X', 'F', 'A', 'T', ' ', ' ', ' '};
    bool direct = true;
    for (unsigned i = 0; i < sizeof magic; ++i)
        if (first[i] != magic[i]) direct = false;
    if (direct) return verify_exfat({0, capacity, capacity});
    auto verify_fat32 = [&](VolumeExtent extent,
                            const Sector512& boot) noexcept -> LayoutInspection {
        const auto r = inspect_fat32(reader, owner, lease, extent, boot);
        if (r == Fat32Result::unavailable) return {LayoutResult::unavailable, {}};
        if (r == Fat32Result::boot_geometry_candidate)
            return {LayoutResult::fat32_candidate, extent, le(boot, 32, 4)};
        return {};
    };
    if (fat32_detail::volume_hint(first)) return verify_fat32({0, capacity, capacity}, first);
    if (le(first, 510, 2) != 0xaa55) return {};
    // Only a single nonempty primary 07h/0Bh/0Ch extent is eligible. Other partition
    // types, GPT/extended/hybrid/multiple partitions are not erase candidates.
    unsigned count = 0;
    VolumeExtent extent{};
    std::uint8_t partition_type = 0;
    for (unsigned i = 0; i < 4; ++i) {
        const unsigned offset = 446 + 16 * i;
        bool empty = true;
        for (unsigned j = 0; j < 16; ++j)
            if (first[offset + j]) empty = false;
        if (empty) continue;
        ++count;
        const auto status = first[offset], type = first[offset + 4];
        const auto start = le(first, offset + 8, 4), length = le(first, offset + 12, 4);
        if ((status != 0 && status != 0x80) || !type || !start || !length || start >= capacity ||
            length > capacity - start)
            return {};
        partition_type = type;
        extent = {start, length, capacity};
    }
    if (count != 1)
        return count ? LayoutInspection{LayoutResult::other_layout, {}} : LayoutInspection{};
    if (partition_type == 0x07) return verify_exfat(extent);
    if (partition_type != 0x0b && partition_type != 0x0c) return {LayoutResult::other_layout, {}};
    if (!owner.valid(lease) || !reader.read_sector(extent.start, first) || !owner.valid(lease))
        return {LayoutResult::unavailable, {}};
    return verify_fat32(extent, first);
}
}  // namespace meshable::pager_storage
