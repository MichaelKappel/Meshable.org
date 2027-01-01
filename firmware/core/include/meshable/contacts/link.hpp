#pragma once
// Boundaries the contacts app depends on: the Bluetooth link to nearby
// Meshable devices and the record store. Board adapters implement these
// (NimBLE and NVS on ESP32-S3); host tests use simulated versions.
#include "book.hpp"
#include "../map/lanes.hpp"

namespace meshable::contacts {

enum class EventKind : std::uint8_t {
    started,        // stack ready; peer = this device's own address
    start_failed,   // stack could not start; stays off
    found,          // pairing: a device in pairing mode is nearby (peer, name)
    code,           // pairing: compare this 6-digit code (peer, value)
    paired,         // pairing done; card is the peer's verified card
    pair_failed,    // pairing ended without a contact (peer, failure)
    received,       // a message from a trusted contact (peer, frame)
    delivered,      // the contact's device accepted the message (value = token)
    not_delivered,  // the message did not get through (value = token, failure)
};

enum class Failure : std::uint8_t {
    none,
    out_of_range,  // could not connect
    rejected,      // the other side declined (pairing) or refused us (message)
    timeout,
    link_lost,
    security,  // encryption or bond failed: pair again
    busy,      // the link is doing something else; try again shortly
    invalid,   // malformed data from the other side
    too_long,  // more than the network running now carries in one message
};

struct Event {
    EventKind kind{};
    Address peer{};
    std::uint32_t value{};  // pairing code or message token
    Failure failure{};
    Name name{};
    Card card{};
    Frame frame{};
};

// All calls come from the one UI task. Results arrive later through poll().
// Every command returns false when it cannot even be started; nothing is
// queued silently in that case.
class Link {
public:
    virtual bool start() noexcept = 0;  // -> started | start_failed
    virtual void stop() noexcept = 0;   // synchronous and idempotent
    // The card served to a device during pairing. Required before discover().
    virtual bool publish(const Card& self) noexcept = 0;
    // Only these addresses may connect outside pairing or deliver messages.
    virtual bool trust(const Address* peers, std::size_t count) noexcept = 0;
    // Pairing mode: become visible to other pairing devices and look for them.
    virtual bool discover(bool on) noexcept = 0;
    virtual bool pair(const Address& peer) noexcept = 0;                  // -> code | pair_failed
    virtual bool confirm(const Address& peer, bool accept) noexcept = 0;  // -> paired | pair_failed
    // One message at a time. -> delivered | not_delivered with the same token.
    virtual bool send(const Address& peer, const Frame& frame, std::uint32_t token) noexcept = 0;
    virtual bool forget(const Address& peer) noexcept = 0;  // delete the bond
    virtual bool poll(Event& out) noexcept = 0;
    // Random bytes for keys and message numbers, with Bluetooth on or off.
    // False when the device has no randomness yet: some sources need the radio.
    virtual bool random(std::uint8_t* out, std::size_t size) noexcept = 0;
    // How strongly this contact's device is heard now, in dBm; 0: not at all
    // (v0.1.265). It is listened for as long as somebody goes on asking.
    virtual int nearness(const Address& peer) noexcept {
        (void)peer;
        return 0;
    }
    // A stream to one contact, for maps (v0.1.258): `give` waits for them to
    // come, otherwise this device goes to them. One at a time, for the card's
    // task. Null: this link has none, or the contact is not one of its own.
    virtual bool has_lanes() const noexcept { return false; }
    virtual map::Lanes* lanes(const Address& peer, bool give) noexcept {
        (void)peer;
        (void)give;
        return nullptr;
    }
    virtual void end_lanes() noexcept {}

protected:
    ~Link() = default;
};

// newer: saved data is there and whole, but this firmware cannot read it. It
// must stay as it is until the user decides (v0.1.249).
enum class StoreRead : std::uint8_t { empty, ok, corrupt, error, newer };
// What a decoded record means for the store that held it.
constexpr StoreRead store_read(Load load) noexcept {
    return load == Load::ok      ? StoreRead::ok
           : load == Load::newer ? StoreRead::newer
                                 : StoreRead::corrupt;
}
// device: the base identity in internal storage. card: the identity on the
// SD card. card_unreadable: a card is in but its identity could not be read,
// so the base identity is used and the card is left untouched.
enum class Identity : std::uint8_t { device, card, card_unreadable };

class Chat;

class Store {
public:
    virtual StoreRead load(Saved& out) noexcept = 0;
    virtual bool save(const Saved& state) noexcept = 0;
    // The user chose to give up what is stored here: contacts, keys, settings.
    // Afterwards the store reads as empty and can be saved to.
    virtual bool start_over() noexcept { return false; }
    // The Meshtastic private key (v0.1.222), kept apart from the contacts
    // record so firmware that reads only the record is unaffected. Hosts with
    // nowhere to keep it return false: the app then uses the key for this run
    // only.
    virtual bool load_secret(std::array<std::uint8_t, 32>& out) noexcept {
        (void)out;
        return false;
    }
    virtual bool save_secret(const std::array<std::uint8_t, 32>& key) noexcept {
        (void)key;
        return false;
    }
    // Small named records beside the contacts record (v0.1.223: "meshpeers",
    // the Meshtastic keys learned from other nodes). `size` is the capacity
    // on input and the length read on output. Default: nowhere to keep them.
    virtual bool load_blob(const char* name, std::uint8_t* out, std::size_t& size) noexcept {
        (void)name;
        (void)out;
        (void)size;
        return false;
    }
    virtual bool save_blob(const char* name, const std::uint8_t* data, std::size_t size) noexcept {
        (void)name;
        (void)data;
        (void)size;
        return false;
    }
    // Where the identity in use lives (v0.1.236). An SD card holds a whole
    // identity: contacts, keys, both networks' settings and what they learned.
    // Without a card the device's own (base) identity is used.
    virtual Identity identity() const noexcept { return Identity::device; }
    // True when another identity is waiting (a card went in or came out).
    // The app then saves what it still holds, stops its radios, calls
    // switch_identity() and starts again from load().
    virtual bool identity_waiting() const noexcept { return false; }
    // Something saved is still on its way to the card (v0.1.267).
    virtual bool writing() const noexcept { return false; }
    virtual void switch_identity() noexcept {}
    // Conversations (v0.1.252), kept only where the identity is on an SD card.
    virtual bool keeps_chats() const noexcept { return false; }
    // Fills an empty log with the messages kept for `owner`; false when what is
    // there has to be written anew, such as after starting over.
    virtual bool load_chats(const DeviceId& owner, Chat& out, std::uint64_t now) noexcept {
        (void)owner;
        (void)out;
        (void)now;
        return true;
    }
    // The log changed. It is read when the card is free, so it has to stay
    // where it is until the identity changes. `everywhere`: messages were
    // deleted and must not stay in an older copy either.
    virtual void keep_chats(const DeviceId& owner, const Chat& log, bool everywhere) noexcept {
        (void)owner;
        (void)log;
        (void)everywhere;
    }

protected:
    ~Store() = default;
};

}  // namespace meshable::contacts
