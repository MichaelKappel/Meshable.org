#pragma once
// SD-card identities (v0.1.236, owner direction 2026-12-22).
//
// An SD card holds one complete identity: the contacts record (device ID,
// name, contacts, Meshtastic and MeshCore settings, channel, flags), the key
// secret (Meshtastic key, from which the MeshCore identity is derived) and
// the records the networks learn (Meshtastic peer keys, MeshCore peers and
// paths, hashtag channels). Swap cards to switch identities. With no card the
// device's own (base) identity in internal storage is used.
//
// The owner chose portable cards: the key secret is kept on the card as it
// is, so a card works in any Meshable device, and anyone holding the card can
// read it.
//
// IdentityStore is the app's Store. It keeps the identity in use in RAM: the
// app reads and writes it there without waiting for the card, and the card
// service copies it to the card on its own task. With no card it passes every
// call to the base store unchanged.
#include "link.hpp"
#include "records.hpp"
#include <array>
#include <cstring>
#include <string>

namespace meshable::contacts {

namespace identity_file {
// File (two copies, /card/MESHABLE/IDENT0.DAT and IDENT1.DAT; generation N
// is written to copy N % 2 and the newest valid copy is read):
//   "MSID" | version 1 | 3 zero bytes | generation u32 LE | payload length
//   u32 LE | payload | CRC-32 of everything before it.
// Payload: records, each name length u8 | name | data length u16 LE | data.
// Records carry the store's names and formats (records.hpp).
inline constexpr std::size_t header = 16, trailer = 4, name_room = 15;
// Room for one record of at most `data_max` bytes.
constexpr std::size_t record_room(const char* name, std::size_t data_max) noexcept {
    return 3 + std::char_traits<char>::length(name) + data_max;
}
// Every record at its largest, and 256 bytes for records a later version adds.
inline constexpr std::size_t payload_max =
    record_room(records::contacts, saved_max) + record_room(records::secret, records::secret_size) +
    record_room(records::mesh_peers, records::mesh_peers_max) +
    record_room(records::mesh_names, records::mesh_names_max) +
    record_room(records::core_peers, records::core_peers_max) +
    record_room(records::core_places, records::core_places_max) +
    record_room(records::channels, records::channels_max) +
    record_room(records::channel_keys, records::channel_keys_max) + 256;
static_assert(saved_max <= 0xffff && records::mesh_peers_max <= 0xffff &&
                  records::core_peers_max <= 0xffff,
              "a record's length is 16 bits");
inline constexpr std::size_t file_max = header + payload_max + trailer;

inline std::uint32_t get32(const std::uint8_t* p) noexcept {
    return std::uint32_t(p[0]) | std::uint32_t(p[1]) << 8 | std::uint32_t(p[2]) << 16 |
           std::uint32_t(p[3]) << 24;
}
inline void put32(std::uint8_t* p, std::uint32_t v) noexcept {
    for (int i = 0; i < 4; ++i)
        p[i] = static_cast<std::uint8_t>(v >> (8 * i));
}
// True when the payload is a clean run of records.
inline bool well_formed(const std::uint8_t* p, std::size_t n) noexcept {
    std::size_t i = 0;
    while (i < n) {
        const std::size_t name = p[i];
        if (!name || name > name_room || i + 1 + name + 2 > n) return false;
        const std::size_t len = p[i + 1 + name] | std::size_t(p[i + 2 + name]) << 8;
        i += 3 + name;
        if (i + len > n) return false;
        i += len;
    }
    return true;
}
// Checks a whole file. On success `payload` points into `f`.
inline bool check(const std::uint8_t* f, std::size_t n, std::uint32_t& generation,
                  const std::uint8_t*& payload, std::size_t& length) noexcept {
    if (!f || n < header + trailer || std::memcmp(f, "MSID", 4) != 0) return false;
    const auto len = get32(f + 12);
    if (len > payload_max || header + len + trailer != n) return false;
    if (crc32(f, header + len) != get32(f + header + len)) return false;
    if (f[4] != 1) return false;  // a newer format: left alone
    if (!well_formed(f + header, len)) return false;
    generation = get32(f + 8);
    payload = f + header;
    length = len;
    return true;
}
// Builds a whole file into `out`; returns its length, or 0.
inline std::size_t build(std::uint8_t* out, std::size_t capacity, std::uint32_t generation,
                         const std::uint8_t* payload, std::size_t length) noexcept {
    if (!out || length > payload_max || capacity < header + length + trailer) return 0;
    std::memset(out, 0, header);
    std::memcpy(out, "MSID", 4);
    out[4] = 1;
    put32(out + 8, generation);
    put32(out + 12, static_cast<std::uint32_t>(length));
    if (length) std::memcpy(out + header, payload, length);
    put32(out + header + length, crc32(out, header + length));
    return header + length + trailer;
}
}  // namespace identity_file

class IdentityStore final : public Store {
public:
    enum class CardRead : std::uint8_t {
        ok,          // an identity was read
        empty,       // no identity on the card: a new one starts there
        unreadable,  // files there, none valid: the card is left untouched
    };
    explicit IdentityStore(Store& base) noexcept : base_(&base) {}
    IdentityStore(const IdentityStore&) = delete;
    IdentityStore& operator=(const IdentityStore&) = delete;

    // ---- card events (UI task, from the card service) ----------------------
    // A card went in. For `ok`, `payload` is the checked payload of its file.
    void card_in(CardRead read, const std::uint8_t* payload, std::size_t length,
                 std::uint32_t generation) noexcept {
        ++serial_;
        if (read == CardRead::ok &&
            (!payload || length > image_.size() || !identity_file::well_formed(payload, length)))
            read = CardRead::unreadable;
        if (read == CardRead::unreadable) {
            unreadable_ = true;
            image_serial_ = 0;
            dirty_ = false;
            waiting_ = 0;
            return;
        }
        unreadable_ = false;
        image_serial_ = serial_;
        len_ = read == CardRead::ok ? length : 0;
        if (len_) std::memcpy(image_.data(), payload, len_);
        gen_ = read == CardRead::ok ? generation : 0;
        dirty_ = false;
        waiting_ = serial_;
    }
    // The card came out (or stopped answering). What the app saves before
    // it switches goes nowhere: the card is gone.
    void card_out() noexcept {
        unreadable_ = false;
        image_serial_ = 0;
        dirty_ = false;
        waiting_ = 0;
    }
    // The identity file to write when the card's identity changed. `serial`
    // and `generation` go back to written(). Generation N goes to copy N % 2.
    bool take_write(std::uint8_t* out, std::size_t capacity, std::size_t& size,
                    std::uint32_t& serial, std::uint32_t& generation) noexcept {
        if (!dirty()) return false;
        const auto next = gen_ + 1;
        size = identity_file::build(out, capacity, next, image_.data(), len_);
        if (!size) return false;
        dirty_ = false;
        serial = image_serial_;
        generation = next;
        return true;
    }
    // A failed write is tried again with the same generation (same copy),
    // so the other copy stays the last good one.
    void written(std::uint32_t serial, std::uint32_t generation, bool ok) noexcept {
        if (serial != image_serial_ || !serial) return;
        if (ok) {
            if (generation > gen_) gen_ = generation;
        } else {
            dirty_ = true;
        }
    }
    bool dirty() const noexcept { return dirty_ && image_serial_ && image_serial_ == current_; }
    std::size_t size() const noexcept { return len_; }

    // ---- Store -------------------------------------------------------------
    Identity identity() const noexcept override {
        if (current_) return Identity::card;
        return unreadable_ ? Identity::card_unreadable : Identity::device;
    }
    bool identity_waiting() const noexcept override { return waiting_ != current_; }
    void switch_identity() noexcept override { current_ = waiting_; }

    StoreRead load(Saved& out) noexcept override {
        const auto r = route();
        if (r == Route::base) return base_->load(out);
        if (r == Route::gone) return StoreRead::error;
        std::size_t n = 0;
        const auto* d = find(records::contacts, n);
        if (!d) return StoreRead::empty;
        return store_read(decode(d, n, out));
    }
    bool save(const Saved& state) noexcept override {
        const auto r = route();
        if (r == Route::base) return base_->save(state);
        if (r == Route::gone) return false;
        const auto n = encode(state, scratch_.data(), scratch_.size());
        return n && put(records::contacts, scratch_.data(), n);
    }
    // On a card the new identity goes to the other of its two copies.
    bool start_over() noexcept override {
        const auto r = route();
        if (r == Route::base) return base_->start_over();
        if (r == Route::gone) return false;
        len_ = 0;
        return dirty_ = true;
    }
    bool load_secret(std::array<std::uint8_t, 32>& out) noexcept override {
        const auto r = route();
        if (r == Route::base) return base_->load_secret(out);
        std::size_t n = 0;
        const auto* d = r == Route::card ? find(records::secret, n) : nullptr;
        if (!d || n != out.size()) return false;
        std::memcpy(out.data(), d, n);
        return true;
    }
    bool save_secret(const std::array<std::uint8_t, 32>& key) noexcept override {
        const auto r = route();
        if (r == Route::base) return base_->save_secret(key);
        return r == Route::card && put(records::secret, key.data(), key.size());
    }
    bool load_blob(const char* name, std::uint8_t* out, std::size_t& size) noexcept override {
        const auto r = route();
        if (r == Route::base) return base_->load_blob(name, out, size);
        std::size_t n = 0;
        const auto* d = r == Route::card && name ? find(name, n) : nullptr;
        if (!d || !out || n > size) return false;
        std::memcpy(out, d, n);
        size = n;
        return true;
    }
    bool save_blob(const char* name, const std::uint8_t* data, std::size_t size) noexcept override {
        const auto r = route();
        if (r == Route::base) return base_->save_blob(name, data, size);
        return r == Route::card && name && data && put(name, data, size);
    }

private:
    enum class Route : std::uint8_t { base, card, gone };
    Route route() const noexcept {
        if (!current_) return Route::base;
        return current_ == image_serial_ ? Route::card : Route::gone;
    }
    // Finds a record: its data and length, and where the whole record sits.
    const std::uint8_t* find(const char* name, std::size_t& length, std::size_t* at = nullptr,
                             std::size_t* total = nullptr) const noexcept {
        const auto want = std::strlen(name);
        std::size_t i = 0;
        while (i + 3 <= len_) {
            const std::size_t nl = image_[i];
            const std::size_t dl = image_[i + 1 + nl] | std::size_t(image_[i + 2 + nl]) << 8;
            if (nl == want && std::memcmp(image_.data() + i + 1, name, nl) == 0) {
                length = dl;
                if (at) *at = i;
                if (total) *total = 3 + nl + dl;
                return image_.data() + i + 3 + nl;
            }
            i += 3 + nl + dl;
        }
        return nullptr;
    }
    bool put(const char* name, const std::uint8_t* data, std::size_t size) noexcept {
        const auto nl = std::strlen(name);
        if (!nl || nl > identity_file::name_room || size > 0xffff) return false;
        std::size_t old = 0, at = 0, total = 0;
        const auto* d = find(name, old, &at, &total);
        if (d && old == size && (size == 0 || std::memcmp(d, data, size) == 0))
            return true;  // unchanged
        const std::size_t rest = len_ - (d ? total : 0);
        if (rest + 3 + nl + size > image_.size()) return false;
        if (d) {
            std::memmove(image_.data() + at, image_.data() + at + total, len_ - at - total);
            len_ -= total;
        }
        image_[len_] = static_cast<std::uint8_t>(nl);
        std::memcpy(image_.data() + len_ + 1, name, nl);
        image_[len_ + 1 + nl] = static_cast<std::uint8_t>(size);
        image_[len_ + 2 + nl] = static_cast<std::uint8_t>(size >> 8);
        if (size) std::memcpy(image_.data() + len_ + 3 + nl, data, size);
        len_ += 3 + nl + size;
        dirty_ = true;
        return true;
    }

    Store* base_;
    std::uint32_t serial_{}, current_{}, waiting_{}, image_serial_{}, gen_{};
    bool unreadable_{}, dirty_{};
    std::size_t len_{};
    std::array<std::uint8_t, identity_file::payload_max> image_{};
    std::array<std::uint8_t, saved_max> scratch_{};
};

}  // namespace meshable::contacts
