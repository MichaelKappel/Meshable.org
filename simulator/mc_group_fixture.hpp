#pragma once
#include "dualmesh/wire_frame.hpp"
namespace meshable::simulator::mc_group {
// Public project-specific channel, never an upstream default or user credential.
// A two-byte MAC is not sender authentication. Claimed sender stays in text.
constexpr std::string_view channel_label = dualmesh::group_fixture_label;
constexpr std::size_t replay_capacity = 64;
enum class Status {
    accepted,
    bad_frame,
    wrong_channel,
    bad_mac,
    unsupported_text,
    replay,
    exhausted,
    provider_error
};
struct Result {
    dualmesh::DecodedMessage message{};
    std::uint32_t timestamp{};
};
// Complete printable "name: body" text, including the unverified name.
Status encode(std::uint32_t timestamp, std::string_view text, dualmesh::wire::Frame&) noexcept;
Status decode(const dualmesh::wire::Frame&, Result&) noexcept;
class Receiver final {
public:
    Receiver() = default;
    Receiver(const Receiver&) = delete;
    Receiver& operator=(const Receiver&) = delete;
    Status accept(const dualmesh::wire::Frame&, Result&) noexcept;
    std::size_t count() const noexcept { return count_; }

private:
    std::array<std::array<unsigned char, 32>, replay_capacity> seen_{};
    std::size_t count_{};
};
const char* status_name(Status) noexcept;
}  // namespace meshable::simulator::mc_group
