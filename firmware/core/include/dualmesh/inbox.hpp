#pragma once
#include "dualmesh/messaging.hpp"

namespace dualmesh {
constexpr std::size_t inbox_capacity = 16;
struct IncomingMessage {
    Network network{};
    std::uint32_t local_id{};  // volatile identity; not an RF packet ID
    FixedText<max_address> sender;
    FixedText<max_text> text;
    IngressOrigin origin{IngressOrigin::unverified};
    bool unread{};  // local, volatile triage only; never a network read receipt
};
// Single-owner FIFO of already-decoded messages. No authentication or RF claims.
// When full, reject new entries; never overwrite an unread message.
class Inbox final {
public:
    Error receive(Network network, std::string_view sender, std::string_view text,
                  IngressOrigin origin = IngressOrigin::unverified) noexcept;
    bool peek(IncomingMessage& message) const noexcept;
    bool pop(IncomingMessage& message) noexcept;
    bool at(std::size_t index, IncomingMessage& message) const noexcept;
    bool find(std::uint32_t id, IncomingMessage& message) const noexcept;
    bool remove(std::uint32_t id, IncomingMessage& message) noexcept;
    // Single-owner all-or-none removal of exact, distinct, already-read IDs.
    bool remove_read_batch(const std::array<std::uint32_t, inbox_capacity>& ids,
                           std::size_t count) noexcept;
    bool set_unread(std::uint32_t id, bool unread) noexcept;
    std::size_t unread(Network network) const noexcept;
    std::size_t pending() const noexcept { return count_; }
    // Valid decoded input rejected by capacity or local ID exhaustion; volatile, saturating.
    std::uint32_t rejected() const noexcept { return rejected_; }

private:
    std::array<IncomingMessage, inbox_capacity> entries_{};
    std::size_t head_{}, count_{};
    std::uint32_t next_id_{1}, rejected_{};
};
}  // namespace dualmesh
