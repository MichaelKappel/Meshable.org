#include "dualmesh/inbox.hpp"

namespace dualmesh {
Error Inbox::receive(Network network, std::string_view sender, std::string_view text,
                     IngressOrigin origin) noexcept {
    IncomingMessage message{};
    message.network = network;
    message.origin = origin;
    if (!valid_ingress_origin(network, sender, origin) || !message.sender.assign(sender) ||
        !message.text.assign(text))
        return Error::invalid;
    if (count_ == inbox_capacity || !next_id_) {
        if (rejected_ != UINT32_MAX) ++rejected_;
        return count_ == inbox_capacity ? Error::full : Error::exhausted;
    }
    message.local_id = next_id_++;
    message.unread = true;
    entries_[(head_ + count_) % inbox_capacity] = message;
    ++count_;
    return Error::none;
}
bool Inbox::peek(IncomingMessage& message) const noexcept {
    return at(0, message);
}
bool Inbox::pop(IncomingMessage& message) noexcept {
    if (!peek(message)) return false;
    entries_[head_] = IncomingMessage{};
    head_ = (head_ + 1) % inbox_capacity;
    --count_;
    return true;
}
bool Inbox::at(std::size_t index, IncomingMessage& message) const noexcept {
    if (index >= count_) return false;
    message = entries_[(head_ + index) % inbox_capacity];
    return true;
}
bool Inbox::find(std::uint32_t id, IncomingMessage& message) const noexcept {
    if (!id) return false;
    for (std::size_t i = 0; i < count_; ++i) {
        const auto& entry = entries_[(head_ + i) % inbox_capacity];
        if (entry.local_id == id) {
            message = entry;
            return true;
        }
    }
    return false;
}
bool Inbox::remove(std::uint32_t id, IncomingMessage& message) noexcept {
    if (!id) return false;
    for (std::size_t i = 0; i < count_; ++i) {
        if (entries_[(head_ + i) % inbox_capacity].local_id != id) continue;
        if (!i) return pop(message);
        message = entries_[(head_ + i) % inbox_capacity];
        for (std::size_t j = i; j + 1 < count_; ++j)
            entries_[(head_ + j) % inbox_capacity] = entries_[(head_ + j + 1) % inbox_capacity];
        entries_[(head_ + count_ - 1) % inbox_capacity] = {};
        --count_;
        return true;
    }
    return false;
}
bool Inbox::remove_read_batch(const std::array<std::uint32_t, inbox_capacity>& ids,
                              std::size_t count) noexcept {
    if (!count || count > count_) return false;
    for (std::size_t i = 0; i < count; ++i) {
        IncomingMessage message{};
        if (!find(ids[i], message) || message.unread) return false;
        for (std::size_t j = 0; j < i; ++j)
            if (ids[j] == ids[i]) return false;
    }
    // The single owner has validated the entire batch. Compact in logical FIFO
    // order, never overwriting a source ahead of the current read position.
    std::size_t kept = 0;
    for (std::size_t i = 0; i < count_; ++i) {
        const auto& entry = entries_[(head_ + i) % inbox_capacity];
        bool remove = false;
        for (std::size_t j = 0; j < count; ++j)
            if (entry.local_id == ids[j]) remove = true;
        if (!remove) {
            entries_[(head_ + kept) % inbox_capacity] = entry;
            ++kept;
        }
    }
    for (std::size_t i = kept; i < count_; ++i)
        entries_[(head_ + i) % inbox_capacity] = {};
    count_ = kept;
    return true;
}
bool Inbox::set_unread(std::uint32_t id, bool unread) noexcept {
    if (!id) return false;
    for (std::size_t i = 0; i < count_; ++i) {
        auto& entry = entries_[(head_ + i) % inbox_capacity];
        if (entry.local_id == id) {
            entry.unread = unread;
            return true;
        }
    }
    return false;
}
std::size_t Inbox::unread(Network network) const noexcept {
    std::size_t n = 0;
    for (std::size_t i = 0; i < count_; ++i) {
        const auto& entry = entries_[(head_ + i) % inbox_capacity];
        if (entry.network == network && entry.unread) ++n;
    }
    return n;
}
}  // namespace dualmesh
