#pragma once
// Paired contacts and this device's own identity and settings, plus the
// integrity-checked record they are saved in.
#include "card.hpp"

namespace meshable::contacts {

struct Contact {
    Address address{};
    Card card{};          // the contact's card, refreshed by every message they send
    std::uint8_t heard{};  // bit per Network: a message from them arrived on it

    bool heard_on(Network n) const noexcept { return heard & (1u << static_cast<unsigned>(n)); }
};

class ContactBook {
public:
    static constexpr std::size_t capacity = 16;
    enum class Put : std::uint8_t { added, updated, full, invalid };

    std::size_t size() const noexcept { return size_; }
    bool full() const noexcept { return size_ == capacity; }
    const Contact* at(std::size_t i) const noexcept { return i < size_ ? &items_[i] : nullptr; }
    Contact* at(std::size_t i) noexcept { return i < size_ ? &items_[i] : nullptr; }

    Contact* find(const Address& a) noexcept {
        for (std::size_t i = 0; i < size_; ++i)
            if (items_[i].address == a) return &items_[i];
        return nullptr;
    }
    const Contact* find(const DeviceId& id) const noexcept {
        for (std::size_t i = 0; i < size_; ++i)
            if (items_[i].card.id == id) return &items_[i];
        return nullptr;
    }
    std::optional<std::size_t> index_of(const DeviceId& id) const noexcept {
        for (std::size_t i = 0; i < size_; ++i)
            if (items_[i].card.id == id) return i;
        return std::nullopt;
    }

    // One entry per device and per address. Pairing again with a known device
    // refreshes its card and address; a known address that now belongs to a
    // different device (it was reset) replaces the stale entry.
    Put put(const Address& address, const Card& card) noexcept {
        if (address.empty() || is_zero(card.id) || card.name.empty()) return Put::invalid;
        for (std::size_t i = 0; i < size_; ++i) {
            if (items_[i].card.id != card.id) continue;
            for (std::size_t j = 0; j < size_; ++j)
                if (j != i && items_[j].address == address) {
                    remove(j);
                    if (j < i) --i;
                    break;
                }
            if (items_[i].card.settings != card.settings) items_[i].heard = 0;
            items_[i].address = address;
            items_[i].card = card;
            return Put::updated;
        }
        for (std::size_t i = 0; i < size_; ++i)
            if (items_[i].address == address) {
                items_[i] = Contact{address, card, 0};
                return Put::updated;
            }
        if (full()) return Put::full;
        items_[size_++] = Contact{address, card, 0};
        return Put::added;
    }

    bool remove(std::size_t i) noexcept {
        if (i >= size_) return false;
        for (std::size_t j = i + 1; j < size_; ++j) items_[j - 1] = items_[j];
        items_[--size_] = Contact{};
        return true;
    }

    // Records the contact's latest settings. Returns true when they changed.
    bool refresh(Contact& c, const RadioSettings& theirs) noexcept {
        if (c.card.settings == theirs) return false;
        c.card.settings = theirs;
        c.heard = 0;  // proof of working networks no longer applies
        return true;
    }

    // Our own settings for a network changed: earlier proof no longer applies.
    void forget_heard(Network n) noexcept {
        for (std::size_t i = 0; i < size_; ++i)
            items_[i].heard &= static_cast<std::uint8_t>(~(1u << static_cast<unsigned>(n)));
    }

private:
    std::array<Contact, capacity> items_{};
    std::size_t size_{};
};

// Everything this feature keeps across restarts.
struct Saved {
    bool has_identity{};
    DeviceId id{};
    Name name{};
    bool bluetooth{};
    RadioSettings settings{};
    ContactBook book{};
};

// Record: "MBK" version | flags | count | id[16] | name len | name |
// settings (14) | per contact: addr type, addr[6], heard, card len, card |
// CRC-32 of everything before it.
inline constexpr std::size_t saved_max =
    8 + 16 + 1 + name_max + 14 + ContactBook::capacity * (9 + card_max) + 4;

namespace detail {
inline void put_settings_fixed(Writer& w, const RadioSettings& s) noexcept {
    w.u8(s.meshtastic.region);
    w.u8(s.meshtastic.preset);
    w.u16(s.meshtastic.slot);
    w.u32(s.meshcore.frequency_khz);
    w.u32(s.meshcore.bandwidth_hz);
    w.u8(s.meshcore.spreading_factor);
    w.u8(s.meshcore.coding_rate);
}
inline bool get_settings_fixed(Reader& r, RadioSettings& s) noexcept {
    return r.u8(s.meshtastic.region) && r.u8(s.meshtastic.preset) && r.u16(s.meshtastic.slot) &&
           r.u32(s.meshcore.frequency_khz) && r.u32(s.meshcore.bandwidth_hz) &&
           r.u8(s.meshcore.spreading_factor) && r.u8(s.meshcore.coding_rate);
}
}  // namespace detail

inline std::size_t encode(const Saved& s, std::uint8_t* out, std::size_t capacity) noexcept {
    if (s.has_identity && (is_zero(s.id) || s.name.empty())) return 0;
    if (!valid(s.settings)) return 0;
    Writer w(out, capacity);
    w.u8('M');
    w.u8('B');
    w.u8('K');
    w.u8(1);
    w.u8(static_cast<std::uint8_t>((s.has_identity ? 1 : 0) | (s.bluetooth ? 2 : 0)));
    w.u8(static_cast<std::uint8_t>(s.book.size()));
    w.u16(0);
    w.bytes(s.id.data(), s.id.size());
    w.u8(static_cast<std::uint8_t>(s.name.size()));
    w.bytes(s.name.chars.data(), s.name.size());
    detail::put_settings_fixed(w, s.settings);
    for (std::size_t i = 0; i < s.book.size(); ++i) {
        const auto& c = *s.book.at(i);
        std::uint8_t card[card_max];
        const auto n = encode(c.card, card, sizeof card);
        if (!n) return 0;
        w.u8(c.address.type);
        w.bytes(c.address.bytes.data(), c.address.bytes.size());
        w.u8(c.heard);
        w.u8(static_cast<std::uint8_t>(n));
        w.bytes(card, n);
    }
    if (!w.ok()) return 0;
    const auto body = w.size();
    w.u32(crc32(out, body));
    return w.size();
}

enum class Load : std::uint8_t { ok, corrupt };

inline Load decode(const std::uint8_t* data, std::size_t size, Saved& out) noexcept {
    out = Saved{};
    if (!data || size < 12 || size > saved_max) return Load::corrupt;
    std::uint32_t stored = 0;
    for (unsigned i = 0; i < 4; ++i) stored |= std::uint32_t{data[size - 4 + i]} << (8 * i);
    if (crc32(data, size - 4) != stored) return Load::corrupt;
    Reader r(data, size - 4);
    std::uint8_t m{}, b{}, k{}, version{}, flags{}, count{}, len{};
    std::uint16_t reserved{};
    Saved s{};
    if (!r.u8(m) || !r.u8(b) || !r.u8(k) || m != 'M' || b != 'B' || k != 'K' || !r.u8(version) ||
        version != 1 || !r.u8(flags) || (flags & ~3u) || !r.u8(count) ||
        count > ContactBook::capacity || !r.u16(reserved) || reserved ||
        !r.bytes(s.id.data(), s.id.size()) || !r.u8(len) || len > name_max)
        return Load::corrupt;
    s.has_identity = flags & 1;
    s.bluetooth = flags & 2;
    const auto* name = r.take(len);
    if (!name || !printable(name, len)) return Load::corrupt;
    std::memcpy(s.name.chars.data(), name, len);
    if (s.has_identity != (len > 0 && !is_zero(s.id))) return Load::corrupt;
    if (!s.has_identity && !is_zero(s.id)) return Load::corrupt;
    if (!detail::get_settings_fixed(r, s.settings) || !valid(s.settings)) return Load::corrupt;
    for (unsigned i = 0; i < count; ++i) {
        Address a{};
        std::uint8_t heard{}, n{};
        if (!r.u8(a.type) || !r.bytes(a.bytes.data(), a.bytes.size()) || !r.u8(heard) ||
            (heard & ~7u) || !r.u8(n))
            return Load::corrupt;
        const auto* card = r.take(n);
        const auto decoded = card ? decode_card(card, n) : std::nullopt;
        if (!decoded || s.book.find(a) || s.book.find(decoded->id) ||
            s.book.put(a, *decoded) != ContactBook::Put::added)
            return Load::corrupt;
        s.book.at(s.book.size() - 1)->heard = heard;
    }
    if (r.remaining()) return Load::corrupt;
    out = s;
    return Load::ok;
}

}  // namespace meshable::contacts
