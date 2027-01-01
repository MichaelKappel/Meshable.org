#pragma once
// Named records in the flash of a chip that brings no storage of its own
// (v0.1.264): the identity, keys, settings and Bluetooth bonds of a tracker.
//
// Two halves take turns. Every change is written behind the others and counts
// only when it is whole; when a half is full, what still counts goes into the
// other one, whose head is written last. So a stop at any moment leaves the
// record as it was or as it was to be.
#include "log.hpp"

namespace meshable::tracker {

class FlashRecords {
public:
    static constexpr std::size_t name_max = 24, size_max = 4000;

    bool open(Pages& pages) noexcept {
        pages_ = &pages;
        half_ = pages.count() / 2 * Pages::page;
        if (!half_) return false;
        std::uint32_t turn[2]{};
        const bool good[2] = {head(0, turn[0]), head(1, turn[1])};
        if (!good[0] && !good[1]) return begin(0, 1);
        side_ = good[0] && (!good[1] || turn[0] > turn[1]) ? 0u : 1u;
        turn_ = turn[side_];
        // The end is behind the last whole record; what is broken ends it, too.
        end_ = first;
        while (const auto n = whole(end_))
            end_ += n;
        for (std::size_t i = end_; i < half_; ++i)
            if (at(i) != 0xff) return tidy(0);  // cut off here: on in the other half
        return true;
    }
    // `size`: the room for it, then its length. False: there is none, or no room.
    bool get(const char* name, void* out, std::size_t& size) const noexcept {
        const auto found = find(name);
        if (!found) return false;
        const auto n = length(found);
        if (!n) return false;  // deleted
        if (n > size) {
            size = n;
            return false;
        }
        size = n;
        std::memcpy(out, data(found), n);
        return true;
    }
    std::size_t size(const char* name) const noexcept {
        const auto found = find(name);
        return found ? length(found) : 0;
    }
    bool set(const char* name, const void* bytes, std::size_t n) noexcept {
        if (!pages_ || !name || !*name || std::strlen(name) > name_max || !n || n > size_max)
            return false;
        // Flash wears: what is there already is not written again.
        if (const auto found = find(name);
            found && length(found) == n && std::memcmp(data(found), bytes, n) == 0)
            return true;
        return put(name, bytes, n);
    }
    bool erase(const char* name) noexcept {
        return !pages_ || !size(name) || put(name, nullptr, 0);
    }
    bool clear() noexcept { return pages_ && begin(1u - side_, turn_ + 1); }

private:
    // A record: 0xA5 | name length | data length u16 | crc32 | name | data, and
    // noughts up to a multiple of four.
    static constexpr std::size_t first = 16, before = 8;
    static constexpr std::uint32_t magic = 0x3152424du;  // "MBR1"
    static constexpr std::size_t round(std::size_t n) noexcept { return (n + 3) & ~std::size_t{3}; }
    std::uint8_t at(std::size_t i) const noexcept { return pages_->data()[side_ * half_ + i]; }
    const std::uint8_t* where(std::size_t i) const noexcept {
        return pages_->data() + side_ * half_ + i;
    }
    bool head(std::size_t side, std::uint32_t& turn) const noexcept {
        const auto* p = pages_->data() + side * half_;
        turn = base::little32(p + 4);
        return base::little32(p) == magic && base::little32(p + 8) == ~turn;
    }
    static std::uint32_t sum(const char* name, std::size_t k, const std::uint8_t* d,
                             std::size_t n) noexcept {
        return base::crc32(reinterpret_cast<const std::uint8_t*>(name), k) * 31 + base::crc32(d, n);
    }
    // The bytes of the record that begins here, or 0.
    std::size_t whole(std::size_t i) const noexcept {
        if (i + before > half_ || at(i) != 0xa5) return 0;
        const std::size_t k = at(i + 1);
        const auto n = static_cast<std::size_t>(at(i + 2) | at(i + 3) << 8);
        if (!k || k > name_max || n > size_max || i + before + k + n > half_) return 0;
        const auto* p = where(i);
        if (base::little32(p + 4) !=
            sum(reinterpret_cast<const char*>(p + before), k, p + before + k, n))
            return 0;
        return round(before + k + n);
    }
    std::size_t length(std::size_t i) const noexcept {
        return static_cast<std::size_t>(at(i + 2) | at(i + 3) << 8);
    }
    const std::uint8_t* data(std::size_t i) const noexcept { return where(i + before + at(i + 1)); }
    // The newest one of that name, or 0.
    std::size_t find(const char* name) const noexcept {
        if (!pages_) return 0;
        const auto k = std::strlen(name);
        std::size_t found = 0;
        for (std::size_t i = first; i < end_;) {
            if (at(i + 1) == k && std::memcmp(where(i + before), name, k) == 0) found = i;
            i += round(before + at(i + 1) + length(i));
        }
        return found;
    }
    bool put(const char* name, const void* bytes, std::size_t n) noexcept {
        const auto need = round(before + std::strlen(name) + n);
        if (end_ + need > half_ && !tidy(need)) return false;
        return write(side_, end_, name, std::strlen(name), static_cast<const std::uint8_t*>(bytes),
                     n);
    }
    // Writes one record in pieces of a multiple of four.
    bool write(std::size_t side, std::size_t& end, const char* name, std::size_t k,
               const std::uint8_t* d, std::size_t n) noexcept {
        std::uint8_t b[64]{};
        std::size_t used = before, to = side * half_ + end;
        b[0] = 0xa5;
        b[1] = static_cast<std::uint8_t>(k);
        b[2] = static_cast<std::uint8_t>(n);
        b[3] = static_cast<std::uint8_t>(n >> 8);
        base::put_little32(b + 4, sum(name, k, d, n));
        const auto flush = [&](bool last) noexcept {
            if (last)
                while (used % 4)
                    b[used++] = 0;
            const bool ok = !used || (pages_->write(to, b, used) &&
                                      std::memcmp(pages_->data() + to, b, used) == 0);
            to += used;
            used = 0;
            return ok;
        };
        bool ok = true;
        for (std::size_t i = 0; ok && i < k + n; ++i) {
            b[used++] = i < k ? static_cast<std::uint8_t>(name[i]) : d[i - k];
            if (used == sizeof b) ok = flush(false);
        }
        ok = ok && flush(true);
        if (ok) end += round(before + k + n);
        return ok;
    }
    // What counts goes into the other half, if `need` more has room there then.
    bool tidy(std::size_t need) noexcept {
        const auto other = 1u - side_;
        if (!wipe(other)) return false;
        std::size_t end = first;
        for (std::size_t i = first; i < end_;) {
            const auto k = at(i + 1);
            const auto n = length(i);
            char name[name_max + 1]{};
            std::memcpy(name, where(i + before), k);
            if (n && find(name) == i && !write(other, end, name, k, data(i), n)) return false;
            i += round(before + k + n);
        }
        if (end + need > half_ || !crown(other, turn_ + 1)) return false;
        side_ = other;
        ++turn_;
        end_ = end;
        return true;
    }
    bool wipe(std::size_t side) noexcept {
        for (std::size_t i = 0; i < half_ / Pages::page; ++i)
            if (!pages_->erase(side * (half_ / Pages::page) + i)) return false;
        return true;
    }
    bool crown(std::size_t side, std::uint32_t turn) noexcept {
        std::uint8_t h[12];
        base::put_little32(h, magic);
        base::put_little32(h + 4, turn);
        base::put_little32(h + 8, ~turn);
        return pages_->write(side * half_, h, sizeof h);
    }
    bool begin(std::size_t side, std::uint32_t turn) noexcept {
        if (!wipe(side) || !crown(side, turn)) return false;
        side_ = side;
        turn_ = turn;
        end_ = first;
        return true;
    }
    Pages* pages_{};
    std::size_t half_{}, side_{}, end_{};
    std::uint32_t turn_{};
};

}  // namespace meshable::tracker
