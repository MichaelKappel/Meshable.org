#pragma once
// Conversations on an SD card (v0.1.252): the files CHATS0.DAT and CHATS1.DAT
// beside the identity they belong to. They are files of their own, so firmware
// before this version still reads the identity on the card and leaves them
// alone, and a damaged log never costs the contacts and keys.
//
// Like the keys on a card they are not encrypted (the owner's choice for
// portable cards): whoever holds the card can read them.
//
// Payload: the device ID the messages belong to | per message, oldest first:
//   flags | status | failure | id u64 | also u32 | when u32 | peer ID | text
//   length | text.
// `when` is new in version 2 (v0.1.253), Unix seconds or 0. Files of version 1
// are read, and written anew with the next change; older firmware leaves a card
// with version 2 files as it is and shows no messages from it.
#include "card_file.hpp"
#include "chat.hpp"

namespace meshable::contacts::chat_file {

inline constexpr std::size_t message_max = 3 + 8 + 4 + 4 + 16 + 1 + text_max;
inline constexpr card_file::Kind kind{"MSCH", 16 + Chat::capacity* message_max, 2};
inline constexpr std::size_t file_max = card_file::header + kind.payload_max + card_file::trailer;

namespace detail {
enum Flag : std::uint8_t { outgoing = 1, unread = 2, proven = 4, passed_on = 8 };
// A message on its way is kept as one state: its tries are not worth a write.
enum class Kept : std::uint8_t { received, on_its_way, sent, delivered, failed };
inline constexpr auto last_kept = Kept::failed;
inline constexpr auto last_failure = Failure::too_long;

inline Kept kept(Status s) noexcept {
    switch (s) {
        case Status::received:
            return Kept::received;
        case Status::sent:
            return Kept::sent;
        case Status::delivered:
            return Kept::delivered;
        case Status::failed:
            return Kept::failed;
        case Status::sending:
        case Status::waiting:
            break;
    }
    return Kept::on_its_way;
}
inline Status status(Kept k) noexcept {
    switch (k) {
        case Kept::received:
            return Status::received;
        case Kept::sent:
            return Status::sent;
        case Kept::delivered:
            return Status::delivered;
        case Kept::failed:
            return Status::failed;
        case Kept::on_its_way:
            break;
    }
    return Status::sending;
}
inline bool read(Reader& r, Entry& e, std::uint8_t version) noexcept {
    std::uint8_t flags{}, state{}, failure{}, length{};
    if (!r.u8(flags) || flags > 15 || !r.u8(state) ||
        state > static_cast<std::uint8_t>(last_kept) || !r.u8(failure) ||
        failure > static_cast<std::uint8_t>(last_failure) || !r.u64(e.id) || !r.u32(e.also) ||
        (version > 1 && !r.u32(e.when)) || !r.bytes(e.peer.data(), e.peer.size()) ||
        !r.u8(length) || !length || length > text_max)
        return false;
    const auto* text = r.take(length);
    if (!text || !printable(text, length)) return false;
    std::memcpy(e.text.chars.data(), text, length);
    e.direction = flags & outgoing ? Direction::outgoing : Direction::incoming;
    e.status = status(static_cast<Kept>(state));
    if ((e.direction == Direction::incoming) != (e.status == Status::received)) return false;
    e.failure = static_cast<Failure>(failure);
    e.unread = flags & unread;
    e.proven = flags & proven;
    e.passed_on = flags & passed_on;
    return true;
}
}  // namespace detail

// The payload for this log, or 0 when it does not fit.
inline std::size_t encode(const DeviceId& owner, const Chat& chat, std::uint8_t* out,
                          std::size_t capacity) noexcept {
    Writer w(out, capacity);
    w.bytes(owner.data(), owner.size());
    for (std::size_t i = 0; i < chat.size(); ++i) {
        const Entry& e = *chat.at(i);
        w.u8(static_cast<std::uint8_t>((e.direction == Direction::outgoing ? detail::outgoing : 0) |
                                       (e.unread ? detail::unread : 0) |
                                       (e.proven ? detail::proven : 0) |
                                       (e.passed_on ? detail::passed_on : 0)));
        w.u8(static_cast<std::uint8_t>(detail::kept(e.status)));
        w.u8(static_cast<std::uint8_t>(e.status == Status::failed ? e.failure : Failure::none));
        w.u64(e.id);
        w.u32(e.also);
        w.u32(e.when);
        w.bytes(e.peer.data(), e.peer.size());
        w.u8(static_cast<std::uint8_t>(e.text.size()));
        w.bytes(e.text.chars.data(), e.text.size());
    }
    return w.size();
}

// Fills an empty log. False when these are not the messages of `owner`, or not
// messages at all; the log is then still empty.
inline bool decode(const DeviceId& owner, const std::uint8_t* payload, std::size_t length,
                   Chat& chat, std::uint64_t now, std::uint8_t version = kind.version) noexcept {
    DeviceId id{};
    Reader r(payload, length);
    if (!payload || !r.bytes(id.data(), id.size()) || id != owner) return false;
    // Checked to the end before the first one is taken over.
    for (Reader look = r; look.remaining();) {
        Entry e{};
        if (!detail::read(look, e, version)) return false;
    }
    for (Entry e{}; r.remaining() && detail::read(r, e, version); e = Entry{})
        if (!chat.restore(e, now)) break;
    return true;
}

}  // namespace meshable::contacts::chat_file
