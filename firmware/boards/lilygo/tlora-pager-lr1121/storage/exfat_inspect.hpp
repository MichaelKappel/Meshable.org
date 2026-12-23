#pragma once
#include <array>
#include <cstdint>
#include <cstddef>
#include "media_access.hpp"
namespace meshable::pager_storage {
// Read-only identification of a *previously bounded* candidate volume extent.
// Not a partition parser, FAT mount, filesystem integrity check or format grant.
// The physical owner supplies 512-byte sectors under the same exclusive lease.
using Sector512 = std::array<std::uint8_t, 512>;
class SectorReader {
public:
    virtual ~SectorReader() = default;
    virtual bool read_sector(std::uint64_t lba, Sector512& out) noexcept = 0;
};
enum class ExfatResult { unknown, boot_regions_valid, unavailable };
struct VolumeExtent {
    std::uint64_t start{}, sectors{}, card_sectors{};
};
namespace exfat_detail {
inline std::uint64_t le(const Sector512& s, unsigned offset, unsigned bytes) noexcept {
    std::uint64_t v = 0;
    for (unsigned i = 0; i < bytes; ++i)
        v |= std::uint64_t(s[offset + i]) << (8 * i);
    return v;
}
inline bool header(const Sector512& s, VolumeExtent e) noexcept {
    constexpr std::uint8_t magic[] = {0xeb, 0x76, 0x90, 'E', 'X', 'F', 'A', 'T', ' ', ' ', ' '};
    for (unsigned i = 0; i < sizeof magic; ++i)
        if (s[i] != magic[i]) return false;
    for (unsigned i = 11; i < 64; ++i)
        if (s[i]) return false;
    const auto part = le(s, 64, 8), volume = le(s, 72, 8), fat = le(s, 80, 4),
               fatlen = le(s, 84, 4), heap = le(s, 88, 4), clusters = le(s, 92, 4),
               root = le(s, 96, 4);
    const unsigned shift = s[109], fats = s[110];
    if (s[108] != 9 || shift > 16 || (fats != 1 && fats != 2) || s[105] != 1 ||
        le(s, 510, 2) != 0xaa55)
        return false;
    if ((part && part != e.start) || volume < 2048 || volume > e.sectors || fat < 24 || !fatlen ||
        !clusters || clusters > 0xfffffff5ull || root < 2 || root > clusters + 1)
        return false;
    if (fat + fatlen * fats > heap || heap > volume ||
        clusters > (volume - heap) / (std::uint64_t{1} << shift) ||
        fatlen * 512 < (clusters + 2) * 4)
        return false;
    return true;
}
inline std::uint32_t accumulate(std::uint32_t sum, const Sector512& s, unsigned sector) noexcept {
    for (unsigned i = 0; i < s.size(); ++i) {
        if (sector == 0 && (i == 106 || i == 107 || i == 112)) continue;
        sum = ((sum >> 1) | (sum << 31)) + s[i];
    }
    return sum;
}
}  // namespace exfat_detail
// Bounded 24 reads, one 512-byte scratch buffer and 120-byte header copy.
// Caller holds logical lease; validity is checked around every physical read.
// Never labels blank, damaged, ambiguous or unsupported-sector-size media as unformatted.
inline ExfatResult inspect_exfat(SectorReader& reader, MediaAccess& owner, std::uint64_t lease,
                                 VolumeExtent extent) noexcept {
    using namespace exfat_detail;
    if (!lease || !owner.valid(lease)) return ExfatResult::unavailable;
    if (extent.sectors < 24 || extent.start > extent.card_sectors ||
        extent.sectors > extent.card_sectors - extent.start)
        return ExfatResult::unknown;
    Sector512 sector{};
    std::array<std::uint8_t, 120> main{};
    for (unsigned region = 0; region < 2; ++region) {
        std::uint32_t sum = 0;
        for (unsigned index = 0; index < 12; ++index) {
            if (!owner.valid(lease) ||
                !reader.read_sector(extent.start + region * 12 + index, sector) ||
                !owner.valid(lease))
                return ExfatResult::unavailable;
            if (index == 0) {
                if (!header(sector, extent)) return ExfatResult::unknown;
                for (unsigned i = 0; i < main.size(); ++i) {
                    if (region == 0)
                        main[i] = sector[i];
                    else if (i != 106 && i != 107 && i != 112 && main[i] != sector[i])
                        return ExfatResult::unknown;
                }
            }
            if (index >= 1 && index <= 8 && le(sector, 508, 4) != 0xaa550000)
                return ExfatResult::unknown;
            if (index < 11)
                sum = accumulate(sum, sector, index);
            else
                for (unsigned i = 0; i < sector.size(); i += 4)
                    if (le(sector, i, 4) != sum) return ExfatResult::unknown;
        }
    }
    return owner.valid(lease) ? ExfatResult::boot_regions_valid : ExfatResult::unavailable;
}
}  // namespace meshable::pager_storage
