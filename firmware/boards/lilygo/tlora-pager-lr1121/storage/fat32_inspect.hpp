#pragma once
#include "exfat_inspect.hpp"
namespace meshable::pager_storage {
// Conservative FAT32 geometry candidate, not a mount, filesystem check,
// capacity/authenticity proof, repair or permission to write/format.
enum class Fat32Result { unknown, boot_geometry_candidate, unavailable };
namespace fat32_detail {
using exfat_detail::le;
inline bool jump(const Sector512& s) noexcept {
    return (s[0] == 0xeb && s[2] == 0x90) || s[0] == 0xe9;
}
// Avoid interpreting a plausible volume boot sector's executable bytes as MBR
// entries, even if the candidate geometry subsequently fails validation.
inline bool volume_hint(const Sector512& s) noexcept {
    const auto bytes = le(s, 11, 2);
    return jump(s) && (bytes == 512 || bytes == 1024 || bytes == 2048 || bytes == 4096);
}
inline bool geometry(const Sector512& s, VolumeExtent e, std::uint64_t& clusters) noexcept {
    if (!jump(s) || le(s, 510, 2) != 0xaa55 || le(s, 11, 2) != 512) return false;
    const auto spc = le(s, 13, 1), reserved = le(s, 14, 2), fats = le(s, 16, 1),
               total = le(s, 32, 4), fat = le(s, 36, 4);
    const auto flags = le(s, 40, 2), root = le(s, 44, 4), info = le(s, 48, 2),
               backup = le(s, 50, 2);
    if (!spc || spc > 64 || (spc & (spc - 1)) || reserved < 3 || (fats != 1 && fats != 2) ||
        le(s, 17, 2) || le(s, 19, 2) || le(s, 22, 2) || le(s, 42, 2) || !fat || !total ||
        total > e.sectors || le(s, 28, 4) != e.start || (flags & ~0x8full) ||
        ((flags & 0x80) && ((flags & 15) >= fats)) || !info || info >= reserved || !backup ||
        backup >= reserved || info == backup)
        return false;
    const auto first_data = reserved + fats * fat;  // bounded uint64_t from BPB widths
    if (first_data >= total) return false;
    clusters = (total - first_data) / spc;
    // FAT type comes from cluster count, not BS_FilSysType. Bound the last
    // cluster below the FAT32 reserved marker range and ensure FAT capacity.
    return clusters >= 65525 && clusters <= 0x0fffffeeull && root >= 2 && root <= clusters + 1 &&
           fat * 512 >= (clusters + 2) * 4;
}
}  // namespace fat32_detail
// The already-read primary sector belongs to the current lease. Read backup
// BPB and FSInfo under that lease; no traversal of FAT or directory contents.
// Only supports the strict subset with both reserved sectors present.
inline Fat32Result inspect_fat32(SectorReader& reader, MediaAccess& owner, std::uint64_t lease,
                                 VolumeExtent extent, const Sector512& primary) noexcept {
    using namespace fat32_detail;
    if (!lease || !owner.valid(lease)) return Fat32Result::unavailable;
    if (extent.start > extent.card_sectors || extent.sectors > extent.card_sectors - extent.start)
        return Fat32Result::unknown;
    std::uint64_t clusters = 0;
    if (!geometry(primary, extent, clusters)) return Fat32Result::unknown;
    Sector512 sector{};
    auto read = [&](std::uint64_t offset) noexcept {
        return owner.valid(lease) && reader.read_sector(extent.start + offset, sector) &&
               owner.valid(lease);
    };
    if (!read(le(primary, 50, 2))) return Fat32Result::unavailable;
    std::uint64_t backup_clusters = 0;
    if (!geometry(sector, extent, backup_clusters)) return Fat32Result::unknown;
    for (unsigned i = 11; i < 90; ++i)
        if (sector[i] != primary[i]) return Fat32Result::unknown;
    if (!read(le(primary, 48, 2))) return Fat32Result::unavailable;
    if (le(sector, 0, 4) != 0x41615252 || le(sector, 484, 4) != 0x61417272 ||
        le(sector, 508, 4) != 0xaa550000)
        return Fat32Result::unknown;
    // Free count and next-free are only hints, including the unknown sentinel.
    const auto free = le(sector, 488, 4), next = le(sector, 492, 4);
    if ((free != 0xffffffffull && free > clusters) ||
        (next != 0xffffffffull && (next < 2 || next > clusters + 1)))
        return Fat32Result::unknown;
    return owner.valid(lease) ? Fat32Result::boot_geometry_candidate : Fat32Result::unavailable;
}
}  // namespace meshable::pager_storage
