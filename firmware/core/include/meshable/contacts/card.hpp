#pragma once
// Contact card (who a device is and how its radios are set) and the text
// message frame, as exchanged between Meshable devices over Bluetooth.
//
// Both formats are versioned and end in type-length-value extensions. A
// decoder skips extension types it does not know, so later releases can add
// fields (such as network keys) without breaking paired devices.
#include "radio_settings.hpp"
#include "wire.hpp"
#include <optional>

namespace meshable::contacts {

inline constexpr std::size_t name_max = 20, text_max = 200;
using Name = Text<name_max>;
using MessageText = Text<text_max>;
using DeviceId = std::array<std::uint8_t, 16>;

inline bool is_zero(const DeviceId& id) noexcept {
    for (const auto b : id)
        if (b) return false;
    return true;
}

// Bluetooth LE identity address as reported by the stack (type + 6 bytes,
// least significant byte first, as NimBLE stores it).
struct Address {
    std::uint8_t type{};
    std::array<std::uint8_t, 6> bytes{};
    bool empty() const noexcept {
        for (const auto b : bytes)
            if (b) return false;
        return true;
    }
    bool operator==(const Address& o) const noexcept { return type == o.type && bytes == o.bytes; }
    bool operator!=(const Address& o) const noexcept { return !(*this == o); }
    // Total order used for the pairing tie-break: most significant byte first.
    bool operator<(const Address& o) const noexcept {
        for (int i = 5; i >= 0; --i)
            if (bytes[static_cast<std::size_t>(i)] != o.bytes[static_cast<std::size_t>(i)])
                return bytes[static_cast<std::size_t>(i)] < o.bytes[static_cast<std::size_t>(i)];
        return type < o.type;
    }
};

enum class Model : std::uint8_t { unknown = 0, pager = 1, tdeck_plus = 2, t1000e = 3 };
inline const char* model_name(Model m) noexcept {
    // The last one is a tracker without a screen (v0.1.264).
    constexpr const char* names[] = {"Meshable device", "T-LoRa Pager", "T-Deck Plus",
                                     "SenseCAP T1000-E"};
    const auto at = static_cast<std::size_t>(m);
    return names[at < std::size(names) ? at : 0];
}

// 0.1.N. A card has one byte for each part, and versions before 0.1.256 show
// them as they are, so from 0.1.256 on the second byte counts further: 0.1.256
// is written 0, 2, 0 and read back as what it is.
struct Version {
    std::uint8_t major{}, minor{};
    std::uint16_t patch{};
    std::uint8_t minor_byte() const noexcept {
        return static_cast<std::uint8_t>(minor + (patch >> 8));
    }
    std::uint8_t patch_byte() const noexcept { return static_cast<std::uint8_t>(patch); }
    void read(std::uint8_t second, std::uint8_t third) noexcept {
        const bool further = major == 0 && second > 1;
        minor = further ? std::uint8_t{1} : second;
        patch = static_cast<std::uint16_t>(third + (further ? (second - 1) * 256 : 0));
    }
    bool operator==(const Version& o) const noexcept {
        return major == o.major && minor == o.minor && patch == o.patch;
    }
};

struct Card {
    DeviceId id{};
    Model model{};
    Version firmware{};
    Name name{};
    RadioSettings settings{};
    std::uint32_t node{};  // Meshtastic node number; 0 = unknown (older firmware)
    // MeshCore public key (Ed25519), v0.1.232; all zero = unknown. People
    // first heard on MeshCore have only this.
    std::array<std::uint8_t, 32> meshcore_key{};
    bool has_meshcore_key() const noexcept {
        for (const auto b : meshcore_key)
            if (b) return true;
        return false;
    }
    bool operator==(const Card& o) const noexcept {
        return id == o.id && model == o.model && firmware == o.firmware && name == o.name &&
               settings == o.settings && node == o.node && meshcore_key == o.meshcore_key;
    }
    bool operator!=(const Card& o) const noexcept { return !(*this == o); }
};

namespace detail {
inline constexpr std::uint8_t tag_meshtastic = 1, tag_meshcore = 2, tag_node = 3,
                              tag_meshcore_key = 4, tag_meshcore_time = 5;

inline void put_settings(Writer& w, const RadioSettings& s) noexcept {
    w.u8(tag_meshtastic);
    w.u8(4);
    w.u8(s.meshtastic.region);
    w.u8(s.meshtastic.preset);
    w.u16(s.meshtastic.slot);
    w.u8(tag_meshcore);
    w.u8(10);
    w.u32(s.meshcore.frequency_khz);
    w.u32(s.meshcore.bandwidth_hz);
    w.u8(s.meshcore.spreading_factor);
    w.u8(s.meshcore.coding_rate);
}

// Reads extensions to the end of the buffer. Unknown tags are skipped;
// a known tag with the wrong length, a repeated tag or a truncated record
// rejects the whole record. Settings values are range-checked later, so a
// peer on a newer release with unknown regions is still accepted. The node
// number extension is read only for cards (node != nullptr).
inline bool get_settings(Reader& r, RadioSettings& out, std::uint32_t* node = nullptr,
                         std::array<std::uint8_t, 32>* meshcore_key = nullptr,
                         std::uint32_t* meshcore_time = nullptr) noexcept {
    bool seen_mt = false, seen_mc = false, seen_node = false, seen_key = false, seen_time = false;
    while (r.remaining()) {
        std::uint8_t tag{}, len{};
        if (!r.u8(tag) || !r.u8(len) || len > r.remaining()) return false;
        if (tag == tag_meshtastic) {
            if (seen_mt || len != 4) return false;
            seen_mt = true;
            if (!r.u8(out.meshtastic.region) || !r.u8(out.meshtastic.preset) ||
                !r.u16(out.meshtastic.slot))
                return false;
        } else if (tag == tag_meshcore) {
            if (seen_mc || len != 10) return false;
            seen_mc = true;
            if (!r.u32(out.meshcore.frequency_khz) || !r.u32(out.meshcore.bandwidth_hz) ||
                !r.u8(out.meshcore.spreading_factor) || !r.u8(out.meshcore.coding_rate))
                return false;
        } else if (tag == tag_node && node) {
            if (seen_node || len != 4) return false;
            seen_node = true;
            if (!r.u32(*node)) return false;
        } else if (tag == tag_meshcore_key && meshcore_key) {
            if (seen_key || len != 32) return false;
            seen_key = true;
            if (!r.bytes(meshcore_key->data(), 32)) return false;
        } else if (tag == tag_meshcore_time && meshcore_time) {
            if (seen_time || len != 4) return false;
            seen_time = true;
            if (!r.u32(*meshcore_time)) return false;
        } else if (!r.take(len)) {
            return false;
        }
    }
    return true;
}
}  // namespace detail

// Card v1: 'M' 'C' version flags | id[16] | model | fw major minor patch |
// name length | name | extensions (Meshtastic settings, MeshCore settings,
// node number, MeshCore key; older firmware skips tags it does not know).
inline constexpr std::size_t card_max = 128;
inline constexpr std::uint8_t card_version = 1;

inline std::size_t encode(const Card& c, std::uint8_t* out, std::size_t capacity) noexcept {
    if (is_zero(c.id) || c.name.empty()) return 0;
    Writer w(out, capacity);
    w.u8('M');
    w.u8('C');
    w.u8(card_version);
    w.u8(0);
    w.bytes(c.id.data(), c.id.size());
    w.u8(static_cast<std::uint8_t>(c.model));
    w.u8(c.firmware.major);
    w.u8(c.firmware.minor_byte());
    w.u8(c.firmware.patch_byte());
    w.u8(static_cast<std::uint8_t>(c.name.size()));
    w.bytes(c.name.chars.data(), c.name.size());
    detail::put_settings(w, c.settings);
    if (c.node) {
        w.u8(detail::tag_node);
        w.u8(4);
        w.u32(c.node);
    }
    if (c.has_meshcore_key()) {
        w.u8(detail::tag_meshcore_key);
        w.u8(32);
        w.bytes(c.meshcore_key.data(), 32);
    }
    return w.ok() ? w.size() : 0;
}

inline std::optional<Card> decode_card(const std::uint8_t* data, std::size_t size) noexcept {
    if (!data || size > card_max) return std::nullopt;
    Reader r(data, size);
    std::uint8_t m{}, c{}, version{}, flags{}, model{}, len{}, second{}, third{};
    Card card{};
    if (!r.u8(m) || !r.u8(c) || m != 'M' || c != 'C' || !r.u8(version) || version != card_version ||
        !r.u8(flags) || !r.bytes(card.id.data(), card.id.size()) || !r.u8(model) ||
        !r.u8(card.firmware.major) || !r.u8(second) || !r.u8(third) || !r.u8(len) || len == 0 ||
        len > name_max)
        return std::nullopt;
    const auto* name = r.take(len);
    if (!name || !printable(name, len) || is_zero(card.id)) return std::nullopt;
    card.firmware.read(second, third);
    card.model = model <= static_cast<std::uint8_t>(Model::t1000e) ? static_cast<Model>(model)
                                                                   : Model::unknown;
    std::memcpy(card.name.chars.data(), name, len);
    if (!detail::get_settings(r, card.settings, &card.node, &card.meshcore_key))
        return std::nullopt;
    return card;
}

// One text message. The sender's current radio settings ride along so the
// receiver can see when a settings mismatch has been fixed.
struct Frame {
    std::uint64_t id{};
    MessageText text{};
    RadioSettings sender{};
    // The sender's MeshCore key (v0.1.251), all zeros when none came. A card
    // exchanged before they used MeshCore has none; this is how it is learned.
    std::array<std::uint8_t, 32> meshcore_key{};
    // The number this message has on MeshCore, 0 when it has none (v0.1.251):
    // a copy that comes over LoRa as well is told by it, not by its words.
    std::uint32_t meshcore_time{};
};

// Frame v1: 'M' 'M' version kind | id u64 | text length | text | extensions
// (settings; then the MeshCore number and key where they leave the message
// within frame_max, which is one Bluetooth write; older firmware skips them).
inline constexpr std::size_t frame_max = 4 + 8 + 1 + text_max + 2 * 2 + 4 + 10;
inline constexpr std::uint8_t frame_version = 1, frame_text = 1;

inline std::size_t encode(const Frame& f, std::uint8_t* out, std::size_t capacity) noexcept {
    if (!f.id || f.text.empty()) return 0;
    Writer w(out, capacity);
    w.u8('M');
    w.u8('M');
    w.u8(frame_version);
    w.u8(frame_text);
    w.u64(f.id);
    w.u8(static_cast<std::uint8_t>(f.text.size()));
    w.bytes(f.text.chars.data(), f.text.size());
    detail::put_settings(w, f.sender);
    if (!w.ok()) return 0;
    const auto room = capacity < frame_max ? capacity : frame_max;
    if (f.meshcore_time && w.size() + 6 <= room) {
        w.u8(detail::tag_meshcore_time);
        w.u8(4);
        w.u32(f.meshcore_time);
    }
    if (f.meshcore_key != decltype(f.meshcore_key){} &&
        w.size() + 2 + f.meshcore_key.size() <= room) {
        w.u8(detail::tag_meshcore_key);
        w.u8(32);
        w.bytes(f.meshcore_key.data(), 32);
    }
    return w.size();
}

inline std::optional<Frame> decode_frame(const std::uint8_t* data, std::size_t size) noexcept {
    if (!data || size > frame_max + 64) return std::nullopt;
    Reader r(data, size);
    std::uint8_t m1{}, m2{}, version{}, kind{}, len{};
    Frame f{};
    if (!r.u8(m1) || !r.u8(m2) || m1 != 'M' || m2 != 'M' || !r.u8(version) ||
        version != frame_version || !r.u8(kind) || kind != frame_text || !r.u64(f.id) || !f.id ||
        !r.u8(len) || len == 0 || len > text_max)
        return std::nullopt;
    const auto* text = r.take(len);
    if (!text || !printable(text, len)) return std::nullopt;
    std::memcpy(f.text.chars.data(), text, len);
    if (!detail::get_settings(r, f.sender, nullptr, &f.meshcore_key, &f.meshcore_time))
        return std::nullopt;
    return f;
}

}  // namespace meshable::contacts
