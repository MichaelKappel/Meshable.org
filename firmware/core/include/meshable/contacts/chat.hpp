#pragma once
// Conversation history and delivery policy for messages on every network.
//
// The log is in RAM. With an SD card identity it is also kept on the card
// (v0.1.252, chat_file.hpp), so conversations are there again after a restart;
// without a card a restart clears it: messages are not put into the device's
// own flash memory.
#include "link.hpp"
#include <algorithm>

namespace meshable::contacts {

enum class Direction : std::uint8_t { incoming, outgoing };
enum class Status : std::uint8_t {
    received,
    sending,    // queued or on its way
    sent,       // to a channel: on the air, nobody confirms those
    delivered,  // the contact's device accepted it
    waiting,    // not delivered yet; will retry
    failed,     // gave up
};

struct Entry {
    DeviceId peer{};
    Direction direction{};
    Status status{};
    Failure failure{};  // last failure for outgoing messages
    bool unread{};
    // Delivered, and the receipt can only come from the contact: over the
    // paired Bluetooth link, or made with a key only the two devices have. A
    // Meshtastic receipt without that proof could be anyone's on the channel.
    bool proven{};
    // Another device was heard passing it on (v0.1.248).
    bool passed_on{};
    std::uint8_t attempts{};
    std::uint32_t token{};
    // Its number on the other network, where a copy can still come from: over
    // Bluetooth a message has two while LoRa runs MeshCore. 0: none.
    std::uint32_t also{};
    std::uint64_t id{}, created{}, due{};
    // When it was written or came, in Unix seconds (v0.1.253); 0: not known.
    // Of this run, stamp() keeps it in step with the device's clock; `earlier`:
    // read from a card, which says when.
    std::uint32_t when{};
    bool earlier{};
    MessageText text{};
};

class Chat {
public:
    static constexpr std::size_t capacity = 48, seen_capacity = 64;
    // Retry an out-of-range contact for this long before giving up.
    static constexpr std::uint64_t give_up_ms = 15 * 60 * 1000;
    // A message on its way is left alone this long. Its result comes sooner;
    // this is for a result that was lost, such as by switching networks.
    static constexpr std::uint64_t flight_ms = 2 * 60 * 1000;

    std::size_t size() const noexcept { return size_; }
    // Changes whenever what a card keeps of the log changes. Tries and pauses
    // of a message on its way are not part of that.
    std::uint32_t epoch() const noexcept { return epoch_; }
    // Changes when messages were deleted on purpose.
    std::uint32_t erasures() const noexcept { return erasures_; }
    // Oldest first.
    const Entry* at(std::size_t i) const noexcept {
        return i < size_ ? &items_[(head_ + i) % capacity] : nullptr;
    }

    // False when the log is full of undelivered messages. The message id may
    // be 0 when no random source is available yet; assign() sets it before the
    // first attempt, and it then stays fixed across retries.
    std::optional<std::uint32_t> queue(const DeviceId& peer, const MessageText& text,
                                       std::uint64_t id, std::uint64_t now) noexcept {
        if (text.empty()) return std::nullopt;
        Entry* e = make_room();
        if (!e) return std::nullopt;
        e->peer = peer;
        e->direction = Direction::outgoing;
        e->status = Status::sending;
        e->token = ++token_;
        if (!e->token) e->token = ++token_;
        e->id = id;
        e->created = e->due = now;
        e->text = text;
        ++epoch_;
        return e->token;
    }
    // A message a card kept, oldest first. One that was still on its way comes
    // back as not sent: nothing is ever sent again by itself after a restart
    // (owner's rule), the user can do it with one press.
    bool restore(const Entry& kept, std::uint64_t now) noexcept {
        if (size_ == capacity || kept.text.empty()) return false;
        Entry& e = *make_room();
        e = kept;
        e.created = e.due = now;
        e.earlier = true;
        if (e.direction == Direction::incoming) {
            remember(e);
            return true;
        }
        e.token = ++token_;
        if (!finished(e)) e.status = Status::failed;
        return true;
    }

    enum class Arrival : std::uint8_t { added, duplicate, full };
    Arrival receive(const DeviceId& peer, const Frame& f, std::uint64_t now,
                    std::uint32_t also = 0) noexcept {
        if (known(peer, f.id) || (also && known(peer, also))) return Arrival::duplicate;
        Entry* e = make_room();
        if (!e) return Arrival::full;
        e->peer = peer;
        e->direction = Direction::incoming;
        e->status = Status::received;
        e->unread = true;
        e->id = f.id;
        e->created = now;
        e->text = f.text;
        e->also = also;
        remember(*e);
        ++epoch_;
        return Arrival::added;
    }
    // The same message can come over Bluetooth and over LoRa. The lower half of
    // its ID is the same on both: the Meshtastic packet ID, or on MeshCore the
    // time in it. Until v0.1.250 the words decided, within two minutes: a copy
    // that came later was shown again, and "ok" written twice arrived once.
    bool known(const DeviceId& peer, std::uint64_t id) const noexcept {
        for (std::size_t i = 0; i < seen_size_; ++i)
            if (seen_[i].peer == peer && seen_[i].id == static_cast<std::uint32_t>(id)) return true;
        return false;
    }

    // Nothing more happens to it by itself.
    static bool finished(const Entry& e) noexcept {
        return e.status == Status::sent || e.status == Status::delivered ||
               e.status == Status::failed;
    }
    // An outgoing message to send now.
    static bool is_due(const Entry& e, std::uint64_t now) noexcept {
        return e.direction == Direction::outgoing && !finished(e) && now >= e.due;
    }
    // The oldest of them.
    const Entry* due(std::uint64_t now) const noexcept {
        for (std::size_t i = 0; i < size_; ++i)
            if (is_due(*at(i), now)) return at(i);
        return nullptr;
    }

    bool assign(std::uint32_t token, std::uint64_t id) noexcept {
        auto* e = find(token);
        if (!e || e->id || !id) return false;
        e->id = id;
        ++epoch_;
        return true;
    }

    void attempt(std::uint32_t token, std::uint64_t now) noexcept {
        if (auto* e = find(token)) {
            if (e->attempts < 255) ++e->attempts;
            e->status = Status::sending;
            e->due = now + flight_ms;
        }
    }

    // A second receipt, from the other network, can still add the proof.
    bool delivered(std::uint32_t token, bool proven) noexcept {
        auto* e = find(token);
        if (!e) return false;
        const bool news = e->status != Status::delivered || (proven && !e->proven);
        e->status = Status::delivered;
        e->failure = Failure::none;
        e->proven = e->proven || proven;
        epoch_ += news;
        return news;
    }
    // A message to a channel went on the air.
    bool sent(std::uint32_t token) noexcept {
        auto* e = find(token);
        if (!e || e->status == Status::sent) return false;
        e->status = Status::sent;
        e->failure = Failure::none;
        ++epoch_;
        return true;
    }

    // Another device passes it on. Says nothing about who has received it.
    bool passed_on(std::uint32_t token) noexcept {
        auto* e = find(token);
        if (!e || e->passed_on) return false;
        ++epoch_;
        return e->passed_on = true;
    }

    // Out of range or interrupted: retry with backoff until give_up_ms.
    // Refused or a broken bond: stop at once, retrying cannot help.
    // Over LoRa a try is several packets that others pass on as well, so the
    // pauses are longer (v0.1.251); hearing from the contact ends them early.
    bool not_delivered(std::uint32_t token, Failure why, std::uint64_t now,
                       bool on_air = false) noexcept {
        auto* e = find(token);
        if (!e || finished(*e)) return false;
        e->failure = why;
        if (why == Failure::rejected || why == Failure::security || why == Failure::invalid ||
            why == Failure::too_long || now - e->created >= give_up_ms) {
            e->status = Status::failed;
            ++epoch_;
            return true;
        }
        e->status = Status::waiting;
        const auto pause = why == Failure::busy ? 2000
                           : on_air             ? air_pause(e->attempts)
                                                : backoff(e->attempts);
        // The last try comes when it is time to give up, not after it.
        e->due = std::min(now + pause, e->created + give_up_ms);
        return true;
    }

    // The contact was just heard from: it is in range, so retry now.
    void reachable(const DeviceId& peer, std::uint64_t now) noexcept {
        for (std::size_t i = 0; i < size_; ++i) {
            auto& e = items_[(head_ + i) % capacity];
            if (e.peer == peer && e.status == Status::waiting) e.due = now;
        }
    }

    // Retry a failed message (the user asked to).
    bool retry(std::uint32_t token, std::uint64_t now) noexcept {
        auto* e = find(token);
        if (!e || e->status != Status::failed) return false;
        e->status = Status::sending;
        e->failure = Failure::none;
        e->attempts = 0;
        e->created = e->due = now;
        e->when = 0;
        e->earlier = false;
        ++epoch_;
        return true;
    }

    std::size_t unread(const DeviceId& peer) const noexcept {
        std::size_t n = 0;
        for (std::size_t i = 0; i < size_; ++i) {
            const auto& e = items_[(head_ + i) % capacity];
            n += e.peer == peer && e.unread;
        }
        return n;
    }
    std::size_t unread() const noexcept {
        std::size_t n = 0;
        for (std::size_t i = 0; i < size_; ++i)
            n += items_[(head_ + i) % capacity].unread;
        return n;
    }
    // Of everybody: the one that came last.
    const Entry* newest_unread() const noexcept {
        for (std::size_t i = size_; i-- > 0;)
            if (const auto& e = items_[(head_ + i) % capacity]; e.unread) return &e;
        return nullptr;
    }
    // A place that came as a message: it is news on the map, not one to read here.
    void read_one(const DeviceId& peer, std::uint64_t id) noexcept {
        for (auto& e : items_)
            if (e.unread && e.peer == peer && e.id == id) {
                e.unread = false;
                ++epoch_;
            }
    }
    void read(const DeviceId& peer) noexcept {
        for (auto& e : items_)
            if (e.peer == peer && e.unread) {
                e.unread = false;
                ++epoch_;
            }
    }
    std::size_t count(const DeviceId& peer) const noexcept {
        std::size_t n = 0;
        for (std::size_t i = 0; i < size_; ++i)
            n += items_[(head_ + i) % capacity].peer == peer;
        return n;
    }

    // The conversation and all memory of it: the contact or channel is gone.
    void erase(const DeviceId& peer) noexcept {
        clear(peer);
        for (std::size_t i = 0; i < seen_size_; ++i)
            if (seen_[i].peer == peer) seen_[i] = Seen{};
    }
    // Only the messages, of one conversation or of all. What arrived stays
    // known: a late copy of a deleted message is not a new one.
    void clear(const DeviceId& peer) noexcept {
        keep_only([&peer](const DeviceId& id) { return id != peer; });
    }
    void clear() noexcept {
        keep_only([](const DeviceId&) { return false; });
    }
    template <class Wanted>
    void keep_only(Wanted wanted) noexcept {
        remove([&wanted](const Entry& e) { return !wanted(e.peer); });
    }
    // In place: a copy of the whole log (about 12 KB) would overflow the
    // 8 KB device task stack.
    template <class Unwanted>
    void remove(Unwanted unwanted) noexcept {
        std::rotate(items_.begin(), items_.begin() + static_cast<std::ptrdiff_t>(head_),
                    items_.end());
        head_ = 0;
        std::size_t n = 0;
        for (std::size_t i = 0; i < size_; ++i)
            if (!unwanted(items_[i])) {
                if (n != i) items_[n] = items_[i];
                ++n;
            }
        if (n == size_) return;
        for (std::size_t i = n; i < size_; ++i)
            items_[i] = Entry{};
        size_ = n;
        ++epoch_;
        ++erasures_;
    }

    // The messages of one ID go on under another: the same person.
    void move(const DeviceId& from, const DeviceId& to) noexcept {
        for (auto& e : items_)
            if (e.peer == from) {
                e.peer = to;
                ++epoch_;
            }
        for (auto& s : seen_)
            if (s.peer == from) s.peer = to;
    }

    // The clock says it is `utc` now (0: it does not know): the messages of
    // this run get their time from how long ago they were. A card is written
    // again when one had none or the clock was really wrong, not for a second.
    void stamp(std::uint32_t utc, std::uint64_t now) noexcept {
        if (!utc) return;
        constexpr std::uint32_t small = 60;
        for (std::size_t i = 0; i < size_; ++i) {
            auto& e = items_[(head_ + i) % capacity];
            if (e.earlier) continue;
            const auto when =
                static_cast<std::uint32_t>(utc - (now > e.created ? now - e.created : 0) / 1000);
            const auto off = when > e.when ? when - e.when : e.when - when;
            if (off <= 1) continue;  // the same moment, rounded another way
            if (off > small) ++epoch_;
            e.when = when;
        }
    }

    // The outgoing message with this token, if still kept.
    const Entry* find(std::uint32_t token) const noexcept {
        if (!token) return nullptr;
        for (std::size_t i = 0; i < size_; ++i) {
            const auto& e = items_[(head_ + i) % capacity];
            if (e.direction == Direction::outgoing && e.token == token) return &e;
        }
        return nullptr;
    }

private:
    struct Seen {
        DeviceId peer{};
        std::uint32_t id{};
    };
    void remember(const Entry& e) noexcept {
        remember(e.peer, e.id);
        if (e.also) remember(e.peer, e.also);
    }
    void remember(const DeviceId& peer, std::uint64_t id) noexcept {
        seen_[seen_next_] = Seen{peer, static_cast<std::uint32_t>(id)};
        seen_next_ = (seen_next_ + 1) % seen_capacity;
        if (seen_size_ < seen_capacity) ++seen_size_;
    }
    static std::uint64_t backoff(std::uint8_t attempts) noexcept {
        constexpr std::uint64_t steps[] = {10000, 20000, 40000};
        return attempts && attempts <= 3 ? steps[attempts - 1] : 60000;
    }
    static std::uint64_t air_pause(std::uint8_t attempts) noexcept {
        constexpr std::uint64_t steps[] = {20000, 60000, 120000};
        return attempts && attempts <= 3 ? steps[attempts - 1] : 240000;
    }
    Entry* find(std::uint32_t token) noexcept {
        if (!token) return nullptr;
        for (std::size_t i = 0; i < size_; ++i) {
            auto& e = items_[(head_ + i) % capacity];
            if (e.direction == Direction::outgoing && e.token == token) return &e;
        }
        return nullptr;
    }
    // Which message goes when the log is full: the oldest of the longest
    // conversation, so that a busy channel cannot push out what a friend wrote
    // (until v0.1.251 the oldest of all went). Never an undelivered one.
    std::size_t victim() const noexcept {
        std::size_t found = capacity, longest = 0;
        for (std::size_t i = 0; i < size_; ++i) {
            const auto& e = *at(i);
            if (e.direction == Direction::outgoing && !finished(e)) continue;
            const auto length = count(e.peer);
            if (length > longest) {
                longest = length;
                found = i;
            }
        }
        return found;
    }
    Entry* make_room() noexcept {
        if (size_ == capacity) {
            const auto victim = this->victim();
            if (victim == capacity) return nullptr;
            for (std::size_t i = victim; i + 1 < size_; ++i)
                items_[(head_ + i) % capacity] = items_[(head_ + i + 1) % capacity];
            --size_;
        }
        auto& slot = items_[(head_ + size_) % capacity];
        slot = Entry{};
        ++size_;
        return &slot;
    }

    std::array<Entry, capacity> items_{};
    std::size_t head_{}, size_{};
    std::array<Seen, seen_capacity> seen_{};
    std::size_t seen_size_{}, seen_next_{};
    std::uint32_t token_{}, epoch_{}, erasures_{};
};

}  // namespace meshable::contacts
