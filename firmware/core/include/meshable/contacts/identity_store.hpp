#pragma once
// SD-card identities (v0.1.236, owner direction 2026-12-22).
//
// An SD card holds one complete identity: the contacts record (device ID,
// name, contacts, Meshtastic and MeshCore settings, channel, flags), the key
// secret (Meshtastic key, from which the MeshCore identity is derived) and
// the records the networks learn (Meshtastic peer keys, MeshCore peers and
// paths, hashtag channels). Swap cards to switch identities. With no card the
// device's own (base) identity in internal storage is used. From v0.1.252 the
// conversations are on the card too, in files of their own (chat_file.hpp).
//
// The owner chose portable cards: the key secret is kept on the card as it
// is, so a card works in any Meshable device, and anyone holding the card can
// read it.
//
// IdentityStore is the app's Store. It keeps the identity in use in RAM: the
// app reads and writes it there without waiting for the card, and the card
// service copies it to the card on its own task. With no card it passes every
// call to the base store unchanged.
#include "card_file.hpp"
#include "chat_file.hpp"
#include "link.hpp"
#include "records.hpp"
#include <array>
#include <cstring>
#include <string>

namespace meshable::contacts {

namespace identity_file {
// Files /card/MESHABLE/IDENT0.DAT and IDENT1.DAT (card_file.hpp), magic "MSID".
// Payload: records, each name length u8 | name | data length u16 LE | data.
// Records carry the store's names and formats (records.hpp).
inline constexpr std::size_t header = card_file::header, trailer = card_file::trailer,
                             name_room = 15;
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
    record_room(records::channel_keys, records::channel_keys_max) +
    record_room(records::my_places, records::my_places_max) +
    record_room(records::place_news, records::place_news_max) + 256;
static_assert(saved_max <= 0xffff && records::mesh_peers_max <= 0xffff &&
                  records::core_peers_max <= 0xffff,
              "a record's length is 16 bits");
inline constexpr std::size_t file_max = header + payload_max + trailer;
inline constexpr card_file::Kind kind{"MSID", payload_max, 1};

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
    const auto file = card_file::read(kind, f, n);
    if (file.state != card_file::Check::ok || !well_formed(file.payload, file.length)) return false;
    generation = file.generation;
    payload = file.payload;
    length = file.length;
    return true;
}
// Builds a whole file into `out`; returns its length, or 0.
inline std::size_t build(std::uint8_t* out, std::size_t capacity, std::uint32_t generation,
                         const std::uint8_t* payload, std::size_t length) noexcept {
    if (!out || capacity < header || length > capacity - header) return 0;
    if (length) std::memcpy(out + header, payload, length);
    return card_file::finish(kind, out, capacity, generation, length);
}
}  // namespace identity_file

// The conversations beside the identity on a card. The app has the log, the
// card service has the one buffer for the file: this says what goes where.
class CardChats {
public:
    // A card's file was read. `payload` stays in the service's buffer until the
    // app has loaded it. Not `usable`: a read error or a newer format; what is
    // there then stays as it is.
    void in(bool usable, const card_file::File& file) noexcept {
        *this = {};
        usable_ = usable;
        file_ = file;
        generation_ = file.generation;
    }
    bool load(const DeviceId& owner, Chat& out, std::uint64_t now) noexcept {
        const auto file = file_;
        file_ = {};
        if (over_) return over_ = false;
        if (!usable_ || !file.payload) return true;
        return chat_file::decode(owner, file.payload, file.length, out, now, file.version);
    }
    // The identity they belonged to is given up; they go with it.
    void start_over() noexcept {
        over_ = usable_;
        log_ = nullptr;
        writes_ = 0;
    }
    void keep(const DeviceId& owner, const Chat& log, bool everywhere) noexcept {
        if (!usable_) return;
        owner_ = owner;
        log_ = &log;
        writes_ = std::max<unsigned>(writes_, everywhere ? 2 : 1);
    }
    bool usable() const noexcept { return usable_; }
    std::uint32_t generation() const noexcept { return generation_; }
    bool waiting() const noexcept { return writes_ && log_; }
    // The whole file to write now. `generation` goes back to written().
    bool take(std::uint8_t* out, std::size_t capacity, std::size_t& size,
              std::uint32_t& generation) noexcept {
        if (!waiting() || capacity < chat_file::file_max) return false;
        const auto next = generation_ + 1;
        const auto length =
            chat_file::encode(owner_, *log_, out + card_file::header, chat_file::kind.payload_max);
        size = length ? card_file::finish(chat_file::kind, out, capacity, next, length) : 0;
        if (!size) return false;
        --writes_;
        generation = next;
        return true;
    }
    // A failed write is tried again on the same copy.
    void written(std::uint32_t generation, bool ok) noexcept {
        if (ok)
            generation_ = generation;
        else
            writes_ = std::min(writes_ + 1, 2u);
    }

private:
    bool usable_{}, over_{};
    card_file::File file_{};
    std::uint32_t generation_{};
    DeviceId owner_{};
    const Chat* log_{};
    unsigned writes_{};
};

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
    // `chats` is its conversation file, see CardChats::in().
    void card_in(CardRead read, const std::uint8_t* payload, std::size_t length,
                 std::uint32_t generation, bool chats_usable = false,
                 const card_file::File& chats = {}) noexcept {
        ++serial_;
        chats_.in(chats_usable, chats);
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
        chats_.in(false, {});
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
    // A card that was out for a moment (v0.1.258): it holds what was last read
    // from it or written to it, or has never held anything.
    bool is_as_written(std::uint32_t generation, std::uint32_t chats) const noexcept {
        return image_serial_ && generation == gen_ && chats == chats_.generation();
    }
    bool unwritten() const noexcept { return image_serial_ && !gen_; }
    bool dirty() const noexcept { return dirty_ && image_serial_ && image_serial_ == current_; }
    // The conversation file, likewise.
    bool take_chats(std::uint8_t* out, std::size_t capacity, std::size_t& size,
                    std::uint32_t& serial, std::uint32_t& generation) noexcept {
        if (!chats_dirty() || !chats_.take(out, capacity, size, generation)) return false;
        serial = image_serial_;
        return true;
    }
    void chats_written(std::uint32_t serial, std::uint32_t generation, bool ok) noexcept {
        if (serial && serial == image_serial_) chats_.written(generation, ok);
    }
    bool chats_dirty() const noexcept { return route() == Route::card && chats_.waiting(); }
    std::size_t size() const noexcept { return len_; }

    // ---- Store -------------------------------------------------------------
    Identity identity() const noexcept override {
        if (current_) return Identity::card;
        return unreadable_ ? Identity::card_unreadable : Identity::device;
    }
    bool identity_waiting() const noexcept override { return waiting_ != current_; }
    bool writing() const noexcept override { return dirty() || chats_dirty(); }
    void switch_identity() noexcept override { current_ = waiting_; }
    bool keeps_chats() const noexcept override { return route() == Route::card && chats_.usable(); }
    bool load_chats(const DeviceId& owner, Chat& out, std::uint64_t now) noexcept override {
        return route() != Route::card || chats_.load(owner, out, now);
    }
    void keep_chats(const DeviceId& owner, const Chat& log, bool everywhere) noexcept override {
        if (route() == Route::card) chats_.keep(owner, log, everywhere);
    }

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
        chats_.start_over();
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
        // A record that is there twice (only on a card something else wrote)
        // goes twice: the other one would be read in place of the new one.
        for (; d; d = find(name, old, &at, &total)) {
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
    CardChats chats_{};
};

}  // namespace meshable::contacts
