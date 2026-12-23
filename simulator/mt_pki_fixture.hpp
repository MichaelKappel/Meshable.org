#pragma once
#include "dualmesh/wire_frame.hpp"
namespace meshable::simulator::pki {
// Public deterministic fixture identities only. No provisioning, RF, or production keys.
constexpr std::uint32_t local_node = 0x11223344, peer_node = 0x55667788;
constexpr std::size_t replay_capacity = 64, pki_overhead = 12;
enum class Status {
    text,
    routing,
    bad_frame,
    wrong_peer,
    authentication_failed,
    unsupported_data,
    replay,
    exhausted,
    storage_blocked
};
// Public deterministic outgoing fixture only; never a production nonce/key API.
Status encode_direct(std::uint32_t packet_id, std::string_view text,
                     dualmesh::wire::Frame&) noexcept;
struct Result {
    dualmesh::DecodedMessage text{};
    dualmesh::wire::RoutingData routing{};
};
// Public fixture packet identifiers only; never a credential or production anti-rollback store.
struct ReplayState {
    std::array<std::uint32_t, replay_capacity> ids{};
    std::size_t count{};
    bool valid() const noexcept;
    bool operator==(const ReplayState& other) const noexcept {
        return count == other.count && ids == other.ids;
    }
};
inline bool increasing_ids(const ReplayState& state) noexcept {
    if (!state.valid()) return false;
    for (std::size_t i = 1; i < state.count; ++i)
        if (state.ids[i] <= state.ids[i - 1]) return false;
    return true;
}
enum class StoreState { missing, ready, blocked };
class ReplayStore {
public:
    virtual ~ReplayStore() = default;
    virtual StoreState load(ReplayState&) noexcept = 0;
    virtual bool initialize() noexcept = 0;
    virtual bool append(const ReplayState&, std::uint32_t) noexcept = 0;
};
// Deliberately a different interface: RX IDs are unordered and belong to the
// public peer; outbound IDs are strictly increasing and belong to local fixtures.
class OutgoingIdStore {
public:
    virtual ~OutgoingIdStore() = default;
    virtual StoreState load(ReplayState&) noexcept = 0;
    virtual bool initialize() noexcept = 0;
    virtual bool append(const ReplayState&, std::uint32_t) noexcept = 0;
};
// No eviction or reset on network switch; persistent mode commits before publication.
class Receiver final {
public:
    Receiver() = default;
    explicit Receiver(ReplayStore* store) noexcept;
    bool initialize() noexcept;
    void inhibit() noexcept {
        if (store_) state_ = StoreState::blocked;
    }
    const char* storage_status() const noexcept;
    Receiver(const Receiver&) = delete;
    Receiver& operator=(const Receiver&) = delete;
    Status accept(const dualmesh::wire::Frame&, Result&) noexcept;
    std::size_t accepted() const noexcept { return seen_.count; }

private:
    ReplayState seen_{};
    ReplayStore* store_{};
    StoreState state_{StoreState::ready};
};
const char* status_name(Status) noexcept;
const char* provider_headers() noexcept;
const char* provider_runtime() noexcept;
bool provider_versions_match() noexcept;
}  // namespace meshable::simulator::pki
