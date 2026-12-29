#pragma once
#include "meshable/base/bytes.hpp"
#include <array>
namespace meshable::native_sd {
// Whether a card's number, just read as bytes, is the one the SDK took apart
// when it started the card. Field by field: the SDK's struct has gaps.
template <class SdkId>  // sdmmc_cid_t
bool same_card(const SdkId& id, const std::array<std::uint8_t, 16>& c) noexcept {
    if (id.mfg_id != c[0] || id.oem_id != base::big<std::uint16_t>(&c[1]) || id.revision != c[8] ||
        static_cast<std::uint32_t>(id.serial) != base::big<std::uint32_t>(&c[9]) ||
        id.date != (base::big<std::uint16_t>(&c[13]) & 0xfff))
        return false;
    for (unsigned i = 0; i < 5; ++i)
        if (static_cast<std::uint8_t>(id.name[i]) != c[3 + i]) return false;
    return true;
}
}  // namespace meshable::native_sd
