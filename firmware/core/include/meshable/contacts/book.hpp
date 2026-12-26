#pragma once
// Paired contacts and this device's own identity and settings, plus the
// integrity-checked record they are saved in.
#include "card.hpp"
#include "../mesh/meshtastic.hpp"
#include "../reset.hpp"

namespace meshable::contacts {

// How messages to a contact are sent.
enum class Via : std::uint8_t { automatic = 0, bluetooth = 1, meshtastic = 2, all = 3 };
inline const char* via_name(Via v) noexcept {
    switch (v) {
        case Via::bluetooth:
            return "Bluetooth";
        case Via::meshtastic:
            return "Meshtastic";
        case Via::all:
            return "All networks";
        case Via::automatic:
            break;
    }
    return "Auto";
}

struct Contact {
    Address address{};     // empty for contacts added from a tag (not paired)
    Card card{};           // the contact's card, refreshed by every message they send
    std::uint8_t heard{};  // bit per Network: a message from them arrived on it
    Via via{};

    bool heard_on(Network n) const noexcept { return heard & (1u << static_cast<unsigned>(n)); }
    bool paired() const noexcept { return !address.empty(); }
};

// Someone known only from what LoRa heard has an ID made from their address
// there, until a card of their own says which device they are.
inline DeviceId heard_id(const std::array<std::uint8_t, 32>& meshcore_key) noexcept {
    DeviceId id{};
    id[0] = 'M';
    id[1] = 'C';
    std::memcpy(id.data() + 2, meshcore_key.data(), 14);
    return id;
}
inline DeviceId heard_id(std::uint32_t meshtastic_node) noexcept {
    DeviceId id{};
    id[0] = 'M';
    id[1] = 'T';
    mesh::meshtastic::put32(id.data() + 2, meshtastic_node);
    return id;
}

class ContactBook {
public:
    static constexpr std::size_t capacity = 16;
    enum class Put : std::uint8_t { added, updated, full, invalid };

    std::size_t size() const noexcept { return size_; }
    bool full() const noexcept { return size_ == capacity; }
    bool anyone_unpaired() const noexcept {
        for (std::size_t i = 0; i < size_; ++i)
            if (!items_[i].paired()) return true;
        return false;
    }
    const Contact* at(std::size_t i) const noexcept { return i < size_ ? &items_[i] : nullptr; }
    Contact* at(std::size_t i) noexcept { return i < size_ ? &items_[i] : nullptr; }

    Contact* find(const Address& a) noexcept {
        if (a.empty()) return nullptr;
        for (std::size_t i = 0; i < size_; ++i)
            if (items_[i].address == a) return &items_[i];
        return nullptr;
    }
    const Contact* find_meshcore(const std::array<std::uint8_t, 32>& key) const noexcept {
        for (std::size_t i = 0; i < size_; ++i)
            if (items_[i].card.has_meshcore_key() && items_[i].card.meshcore_key == key)
                return &items_[i];
        return nullptr;
    }
    const Contact* find_node(std::uint32_t node) const noexcept {
        if (!node) return nullptr;
        for (std::size_t i = 0; i < size_; ++i)
            if (items_[i].card.node == node) return &items_[i];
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

    // The entry made when LoRa heard the device of this card, before the card
    // was known: the same person under another ID.
    std::optional<std::size_t> heard_as(const Card& card) const noexcept {
        const auto other = [&](const DeviceId& id) noexcept {
            return id == card.id ? std::nullopt : index_of(id);
        };
        const auto by_node = card.node ? other(heard_id(card.node)) : std::nullopt;
        if (by_node || !card.has_meshcore_key()) return by_node;
        return other(heard_id(card.meshcore_key));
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
                items_[i] = Contact{address, card, 0, Via::automatic};
                return Put::updated;
            }
        if (full()) return Put::full;
        items_[size_++] = Contact{address, card, 0, Via::automatic};
        return Put::added;
    }

    // A contact known without Bluetooth pairing: from a join tag or link, or
    // someone who messaged this device over Meshtastic. A paired entry for the
    // same device keeps its address; its name and node refresh.
    Put put_remote(const Card& card) noexcept {
        if (is_zero(card.id) || card.name.empty()) return Put::invalid;
        for (std::size_t i = 0; i < size_; ++i) {
            if (items_[i].card.id != card.id) continue;
            if (!items_[i].paired()) {
                if (items_[i].card.settings != card.settings) items_[i].heard = 0;
                items_[i].card = card;
            } else {
                items_[i].card.name = card.name;
                if (card.node) items_[i].card.node = card.node;
                if (card.has_meshcore_key()) items_[i].card.meshcore_key = card.meshcore_key;
            }
            return Put::updated;
        }
        if (full()) return Put::full;
        items_[size_++] = Contact{Address{}, card, 0, Via::automatic};
        return Put::added;
    }

    bool remove(std::size_t i) noexcept {
        if (i >= size_) return false;
        for (std::size_t j = i + 1; j < size_; ++j)
            items_[j - 1] = items_[j];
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
    // From record version 2.
    bool setup_done{};
    bool lora{true};  // LoRa radio allowed (it only runs once a region is set)
    // Pass on what others send, as every Meshtastic device does unless told
    // otherwise. Flag 16 of record v2: on; flag 128 (v0.1.248): the owner
    // turned it off. Neither: an older record, where off was only the default.
    bool relay{true};
    // Its tamper protection is flag 64 (v0.1.247), like the others only written
    // when on.
    mesh::meshtastic::Channel channel{};
    // v0.1.232, flag 32: the LoRa radio runs MeshCore instead of Meshtastic.
    // Off keeps the record byte-identical to earlier versions.
    bool meshcore{};
};

// Record v2: "MBK" 2 | flags | count | reserved u16 | id[16] | name len |
// name | settings (14) | channel name len, name, key len, key | per contact:
// addr type, addr[6], heard, via, card len, card | CRC-32 of all before it.
// Version 1 records (no channel, no via) still load.
inline constexpr std::size_t saved_max =
    8 + 16 + 1 + name_max + 14 + 2 + 11 + 32 + ContactBook::capacity * (10 + card_max) + 4;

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
    if (!valid(s.settings) || !s.channel.valid()) return 0;
    if (s.channel.aead && s.channel.public_key()) return 0;
    Writer w(out, capacity);
    w.u8('M');
    w.u8('B');
    w.u8('K');
    w.u8(2);
    w.u8(static_cast<std::uint8_t>((s.has_identity ? 1 : 0) | (s.bluetooth ? 2 : 0) |
                                   (s.setup_done ? 4 : 0) | (s.lora ? 8 : 0) | (s.relay ? 16 : 0) |
                                   (s.meshcore ? 32 : 0) | (s.channel.aead ? 64 : 0) |
                                   (s.relay ? 0 : 128)));
    w.u8(static_cast<std::uint8_t>(s.book.size()));
    w.u16(0);
    w.bytes(s.id.data(), s.id.size());
    w.u8(static_cast<std::uint8_t>(s.name.size()));
    w.bytes(s.name.chars.data(), s.name.size());
    detail::put_settings_fixed(w, s.settings);
    w.u8(static_cast<std::uint8_t>(s.channel.name.size()));
    w.bytes(s.channel.name.chars.data(), s.channel.name.size());
    w.u8(s.channel.key_size);
    w.bytes(s.channel.key.data(), s.channel.key_size);
    for (std::size_t i = 0; i < s.book.size(); ++i) {
        const auto& c = *s.book.at(i);
        std::uint8_t card[card_max];
        const auto n = encode(c.card, card, sizeof card);
        if (!n) return 0;
        w.u8(c.address.type);
        w.bytes(c.address.bytes.data(), c.address.bytes.size());
        w.u8(c.heard);
        w.u8(static_cast<std::uint8_t>(c.via));
        w.u8(static_cast<std::uint8_t>(n));
        w.bytes(card, n);
    }
    if (!w.ok()) return 0;
    const auto body = w.size();
    w.u32(crc32(out, body));
    return w.size();
}

// newer: an intact record in a format this firmware does not know. A change that
// older firmware must not overwrite raises the record's version number.
enum class Load : std::uint8_t { ok, corrupt, newer };

namespace detail {
// Fills `s`, which starts empty; on corrupt data it is left half filled.
inline Load read_saved(const std::uint8_t* data, std::size_t size, Saved& s) noexcept {
    if (!data || size < 12 || size > saved_max) return Load::corrupt;
    std::uint32_t stored = 0;
    for (unsigned i = 0; i < 4; ++i)
        stored |= std::uint32_t{data[size - 4 + i]} << (8 * i);
    if (crc32(data, size - 4) != stored) return Load::corrupt;
    Reader r(data, size - 4);
    std::uint8_t m{}, b{}, k{}, version{}, flags{}, count{}, len{};
    std::uint16_t reserved{};
    if (!r.u8(m) || !r.u8(b) || !r.u8(k) || m != 'M' || b != 'B' || k != 'K' || !r.u8(version))
        return Load::corrupt;
    if (version > 2) return Load::newer;
    if (!version || !r.u8(flags) || (version == 1 && (flags & ~3u)) ||
        (flags & 144) == 144 ||  // on and off at once
        !r.u8(count) || count > ContactBook::capacity || !r.u16(reserved) || reserved ||
        !r.bytes(s.id.data(), s.id.size()) || !r.u8(len) || len > name_max)
        return Load::corrupt;
    s.has_identity = flags & 1;
    s.bluetooth = flags & 2;
    s.setup_done = version >= 2 && (flags & 4);
    s.lora = version < 2 || (flags & 8);
    s.relay = version < 2 || !(flags & 128);
    s.meshcore = version >= 2 && (flags & 32);
    const auto* name = r.take(len);
    if (!name || !printable(name, len)) return Load::corrupt;
    std::memcpy(s.name.chars.data(), name, len);
    if (s.has_identity != (len > 0 && !is_zero(s.id))) return Load::corrupt;
    if (!s.has_identity && !is_zero(s.id)) return Load::corrupt;
    if (!get_settings_fixed(r, s.settings) || !valid(s.settings)) return Load::corrupt;
    if (version >= 2) {
        std::uint8_t cn{}, kn{};
        if (!r.u8(cn) || cn > mesh::meshtastic::channel_name_max) return Load::corrupt;
        const auto* cname = r.take(cn);
        if ((cn && !cname) || (cn && !printable(cname, cn))) return Load::corrupt;
        if (cn) std::memcpy(s.channel.name.chars.data(), cname, cn);
        if (!r.u8(kn) || (kn != 0 && kn != 1 && kn != 16 && kn != 32)) return Load::corrupt;
        s.channel.key = {};
        s.channel.key_size = kn;
        if (kn && !r.bytes(s.channel.key.data(), kn)) return Load::corrupt;
        s.channel.aead = flags & 64;
        if (s.channel.aead && s.channel.public_key()) return Load::corrupt;
    }
    for (unsigned i = 0; i < count; ++i) {
        Address a{};
        std::uint8_t heard{}, via{}, n{};
        if (!r.u8(a.type) || !r.bytes(a.bytes.data(), a.bytes.size()) || !r.u8(heard) ||
            (heard & ~7u) || (version >= 2 && (!r.u8(via) || via > 3)) || !r.u8(n))
            return Load::corrupt;
        const auto* card = r.take(n);
        const auto decoded = card ? decode_card(card, n) : std::nullopt;
        if (!decoded || s.book.find(a) || s.book.find(decoded->id)) return Load::corrupt;
        const auto put =
            a.empty() ? (version >= 2 ? s.book.put_remote(*decoded) : ContactBook::Put::invalid)
                      : s.book.put(a, *decoded);
        if (put != ContactBook::Put::added) return Load::corrupt;
        s.book.at(s.book.size() - 1)->heard = heard;
        s.book.at(s.book.size() - 1)->via = static_cast<Via>(via);
    }
    return r.remaining() ? Load::corrupt : Load::ok;
}
}  // namespace detail

// Reads a saved record into `out`, which is empty again if it is not valid.
inline Load decode(const std::uint8_t* data, std::size_t size, Saved& out) noexcept {
    reset(out);
    const auto result = detail::read_saved(data, size, out);
    if (result != Load::ok) reset(out);
    return result;
}

}  // namespace meshable::contacts
