#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
namespace meshable::pager_storage {
// Whether these can be a card's own number at all: not all zero, not all ones.
inline bool card_number(const std::array<std::uint8_t, 16>& cid) noexcept {
    const auto all = [&](int v) {
        return std::all_of(cid.begin(), cid.end(), [v](int b) { return b == v; });
    };
    return !all(0) && !all(0xff);
}
// Physical owner must supply verified mounted-media identity and SPI exclusion.
// Single caller; acquire must be nonblocking. A false release means results are
// uncertain. The owner must not swap or reattach a card during a journal operation.
class MediaAccess {
public:
    virtual ~MediaAccess() = default;
    virtual bool acquire(std::uint64_t lease) noexcept = 0;
    virtual bool release(std::uint64_t lease) noexcept = 0;
    // Must positively verify held ownership and current media before each file operation.
    virtual bool valid(std::uint64_t lease) noexcept = 0;
    // Positive directory observation under the same lease, not FS::exists()==false.
    virtual bool missing_verified(const char* path) noexcept = 0;
};
}  // namespace meshable::pager_storage
