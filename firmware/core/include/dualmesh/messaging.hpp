#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <optional>

namespace dualmesh {
enum class Network : std::uint8_t { meshtastic, meshcore };
enum class Error : std::uint8_t {
    none,
    invalid,
    offline,
    full,
    transport,
    exhausted,
    busy,
    uncertain
};
enum class Delivery : std::uint8_t { queued, submitted, failed, deferred, uncertain };
enum class PumpState : std::uint8_t { idle, deferred, completed, held };
// Volatile review of the exact queue and adapter lifecycle; not RF authority.
struct TxResumeReview {
    std::uint64_t revision{}, lifecycle{};
    std::uint32_t meshtastic_epoch{}, meshcore_epoch{};
};
constexpr std::size_t max_address = 80, max_text = 160, queue_capacity = 16;
constexpr bool valid_network(Network n) noexcept {
    return n == Network::meshtastic || n == Network::meshcore;
}

template <std::size_t N>
struct FixedText {
    std::array<char, N> bytes{};
    std::size_t length{};
    bool assign(std::string_view value) noexcept {
        if (value.empty() || value.size() > N || value.find('\0') != std::string_view::npos)
            return false;
        for (std::size_t i = 0; i < value.size(); ++i)
            bytes[i] = value[i];
        // Copy before clearing: a view into this buffer may alias the source.
        for (std::size_t i = value.size(); i < N; ++i)
            bytes[i] = 0;
        length = value.size();
        return true;
    }
    // Raw fields remain public for adapter decoding. Never construct a view
    // extending beyond the actual array, even when a decoder supplies bad metadata.
    std::string_view view() const noexcept {
        return length <= N ? std::string_view{bytes.data(), length} : std::string_view{};
    }
    bool valid_nonempty() const noexcept {
        return length > 0 && length <= N && view().find('\0') == std::string_view::npos;
    }
};
struct Message {
    std::uint32_t id{};
    Network network{};
    FixedText<max_address> destination;
    FixedText<max_text> text;
    std::uint32_t tx_epoch{};  // volatile authorization, never restored
};
// Adapter output is already decoded; sender/text validated before inbox insertion.
// Explicit diagnostic provenance, not proof of real-world identity. The
// adapter owns verification; the common boundary validates the vocabulary.
enum class IngressOrigin : std::uint8_t { unverified, public_pki_fixture, public_group_fixture };
inline constexpr std::string_view pki_fixture_label = "PKI-test:55667788";
inline constexpr std::string_view group_fixture_label = "public-mc-fixture (unverified)";
inline constexpr bool reserved_fixture_label(std::string_view s) noexcept {
    return s.substr(0, 9) == "PKI-test:" || s.substr(0, 17) == "public-mc-fixture";
}
inline constexpr bool valid_ingress_origin(Network n, std::string_view s,
                                           IngressOrigin origin) noexcept {
    switch (origin) {
        case IngressOrigin::unverified:
            return valid_network(n) && !reserved_fixture_label(s);
        case IngressOrigin::public_pki_fixture:
            return n == Network::meshtastic && s == pki_fixture_label;
        case IngressOrigin::public_group_fixture:
            return n == Network::meshcore && s == group_fixture_label;
    }
    return false;
}
inline constexpr bool replyable_origin(IngressOrigin origin, std::string_view s) noexcept {
    return origin == IngressOrigin::unverified && !reserved_fixture_label(s);
}
inline constexpr const char* ingress_label(IngressOrigin origin, std::string_view s) noexcept {
    switch (origin) {
        case IngressOrigin::unverified:
            return reserved_fixture_label(s) ? "Legacy fixture label" : "Sender unverified";
        case IngressOrigin::public_pki_fixture:
            return "Public PKI test; no trust";
        case IngressOrigin::public_group_fixture:
            return "Public group; sender unverified";
    }
    return "Unknown origin";
}
struct DecodedMessage {
    FixedText<max_address> sender;
    FixedText<max_text> text;
    IngressOrigin origin{IngressOrigin::unverified};
};
// Reports are adapter observations, never proof of peer delivery or retry authority.
// An adapter must retain the exact tag and its protocol-specific correlation key
// only after accepting a submission. It owns wire validation, peer/route identity,
// timers and provenance. A zero key opts out (legacy adapters remain untracked).
struct SubmissionTag {
    std::uint32_t id{};
    std::uint64_t lifecycle{};
    std::uint32_t epoch{};
};
enum class ReportKind : std::uint8_t { response, negative, timeout };
// Distinguish public known-key fixtures from generic adapter observations.
// Neither origin establishes production peer trust or RF delivery.
enum class ReportOrigin : std::uint8_t { adapter, public_mt_fixture };
constexpr bool valid_report_origin(Network n, ReportOrigin origin) noexcept {
    return valid_network(n) &&
           (origin == ReportOrigin::adapter ||
            (n == Network::meshtastic && origin == ReportOrigin::public_mt_fixture));
}
struct SubmissionTracking {
    std::uint64_t key{};
    ReportOrigin origin{ReportOrigin::adapter};
};
struct ProtocolReport {
    SubmissionTag tag{};
    std::uint64_t key{};
    ReportKind kind{};
    ReportOrigin origin{ReportOrigin::adapter};
};
enum class ProtocolObservation : std::uint8_t {
    untracked,
    awaiting,
    response,
    negative,
    timeout,
    session_ended
};
enum class ServiceState { idle, received, fault, reported };
struct Receipt {
    std::uint32_t id{};
    Error error{Error::none};
};
struct Outcome {
    std::uint32_t id{};
    Delivery delivery{};
    Error error{};
};
// Volatile metadata only. Neither an adapter acceptance nor a local removal
// proves RF delivery; no body, destination, timestamp, or replay authority.
enum class TerminalKind : std::uint8_t {
    submitted,
    failed,
    uncertain,
    cancelled,
    returned_to_draft
};
struct TerminalRecord {
    std::uint32_t id{};
    Network network{};
    TerminalKind kind{};
    Error error{};
    std::uint32_t deferrals{};
    ProtocolObservation observation{ProtocolObservation::untracked};
    ReportOrigin origin{ReportOrigin::adapter};
};
constexpr std::size_t terminal_capacity = 16;

// Single-owner cooperative event loop. No adapter may retain a Message reference.
// start() success means acquired. Failure may leave ownership uncertain.
// stop() is idempotent, even after partial/failed start; true confirms no lease.
// A false stop blocks further starts/submissions until explicit shutdown succeeds.
// Adapters must outlive the service. A physical arbiter must enforce exclusivity
// independently; destruction is best-effort, not a hardware recovery guarantee.
// submit() is one bounded admission attempt. Error::none means accepted by
// the adapter, NOT delivered over RF. Error::busy means provably no acceptance,
// no transmission, and no retained copy; a later attempt is safe. Error::uncertain
// means acceptance/transmission cannot be ruled out: do not retry, stop adapter.
// All other documented errors mean definitive rejection without retained work.
// In particular, an ambiguous physical transport failure MUST be uncertain,
// not transport or busy. Invalid enum values are treated as uncertain.
class IProtocol {
public:
    virtual ~IProtocol() = default;
    virtual Network network() const noexcept = 0;
    virtual bool start() noexcept = 0;
    virtual bool stop() noexcept = 0;
    // Default denies TX; a future physical adapter must bind all emission paths.
    // Epoch observations are side-effect-free, non-reused per adapter and zero
    // on uncertainty/exhaustion. Capture every revocation, including restoration.
    // These are TX authorization observations, not RX identity or delivery proof.
    virtual std::uint32_t tx_epoch() const noexcept { return 0; }
    virtual Error admit_tx(const Message&) noexcept { return Error::invalid; }
    // Called on ambiguous admission/submission, service fault, failed start or first failed stop.
    // Must be idempotent and latch physical authorization uncertainty; may be called twice during
    // cleanup.
    virtual void tx_uncertain() noexcept {}
    virtual Error submit(const Message&) noexcept = 0;
    // Opt-in tracked submission. Same admission semantics as submit(); never
    // invent a key for a rejected attempt. Adapter must bind exact tag to its
    // independently verified protocol-specific mapping, not infer from local ID.
    virtual Error submit_tracked(const Message& m, SubmissionTag,
                                 SubmissionTracking& tracking) noexcept {
        tracking = {};
        return submit(m);
    }
    // One bounded cooperative service step, including native timers/ACKs.
    // Fault triggers explicit shutdown; idle may still have serviced timers.
    virtual ServiceState service(DecodedMessage&) noexcept = 0;
    // One event per step, either decoded RX or a typed report. Never block RX
    // or synthesize a report from arbitrary plaintext RoutingData.
    virtual ServiceState service_with_report(DecodedMessage& decoded, ProtocolReport&) noexcept {
        return service(decoded);
    }
};
class MessagingService final {
public:
    MessagingService(IProtocol& a, IProtocol& b) noexcept;
    ~MessagingService() { (void)shutdown(); }
    MessagingService(const MessagingService&) = delete;
    MessagingService& operator=(const MessagingService&) = delete;
    Error activate(Network n) noexcept;
    // Call explicitly and check the result before destroying or replacing the service.
    Error shutdown() noexcept;
    Receipt enqueue(Network n, std::string_view destination, std::string_view text) noexcept;
    // Idle and held leave result untouched. Deferred reports an attempt but retains FIFO.
    // Completed removes exactly one item; uncertain completion is never retried.
    PumpState pump_step(Outcome& result) noexcept;
    bool pump(Outcome& result) noexcept { return pump_step(result) == PumpState::completed; }
    // Holds application queue admissions across both networks, not native timers,
    // already accepted work, ACKs or relay traffic. It never recalls a submission.
    bool tx_held() const noexcept { return tx_held_; }
    void hold_tx() noexcept;
    std::optional<TxResumeReview> review_tx_resume() const noexcept;
    bool tx_resume_current(TxResumeReview review) const noexcept;
    bool resume_tx(TxResumeReview review) noexcept;
    std::optional<Outcome> last_attempt() const noexcept { return last_attempt_; }
    ServiceState service_active(Network& source, DecodedMessage& decoded) noexcept;
    bool queued_at(std::size_t index, Message& result) const noexcept;
    bool find_queued(std::uint32_t id, Message& result) const noexcept;
    bool cancel(std::uint32_t id) noexcept;  // Only queued messages; never retracts a submission.
    bool return_to_draft(
        std::uint32_t id) noexcept;  // same exact local removal, distinct disposition
    std::optional<std::uint32_t> queued_deferrals(std::uint32_t id) const noexcept;
    std::size_t terminal_count() const noexcept { return terminal_count_; }
    std::uint32_t terminal_evicted() const noexcept { return terminal_evicted_; }
    bool terminal_at(std::size_t newest_index, TerminalRecord& out) const noexcept;
    std::size_t pending(Network n) const noexcept;
    std::size_t pending() const noexcept { return count_; }
    std::optional<Network> active_network() const noexcept {
        return online() ? std::optional<Network>{active_->network()} : std::nullopt;
    }
    bool online() const noexcept { return active_ != nullptr && !release_pending_; }
    bool release_pending() const noexcept { return release_pending_; }
    // Session-only lifecycle revision, including failed physical transitions.
    std::uint64_t lifecycle_revision() const noexcept { return lifecycle_revision_; }
    bool matches_lifecycle(std::uint64_t revision) const noexcept {
        return lifecycle_revision_ != UINT64_MAX && revision == lifecycle_revision_;
    }

private:
    IProtocol* find(Network n) const noexcept;
    void erase(std::size_t index) noexcept;
    void record_terminal(std::size_t index, TerminalKind kind, Error error,
                         SubmissionTracking tracking = {}) noexcept;
    void refresh_observations() noexcept;
    void end_observations() noexcept;
    bool apply_report(const ProtocolReport&) noexcept;
    bool remove_queued(std::uint32_t id, TerminalKind kind) noexcept;
    IProtocol& a_;
    IProtocol& b_;
    IProtocol* active_{};
    bool release_pending_{};
    bool tx_held_{};
    std::uint64_t queue_revision_{};
    void revise_queue() noexcept {
        if (queue_revision_ != UINT64_MAX) ++queue_revision_;
    }
    std::uint64_t lifecycle_revision_{};
    void revise_lifecycle() noexcept {
        if (lifecycle_revision_ != UINT64_MAX) ++lifecycle_revision_;
    }
    std::optional<Outcome> last_attempt_{};
    std::array<Message, queue_capacity> queue_{};
    std::array<std::uint32_t, queue_capacity> deferrals_{};
    std::array<TerminalRecord, terminal_capacity> terminal_{};
    struct Correlation {
        SubmissionTag tag{};
        SubmissionTracking tracking{};
    };
    std::array<Correlation, terminal_capacity> correlations_{};
    std::size_t terminal_next_{}, terminal_count_{};
    std::uint32_t terminal_evicted_{};
    std::size_t count_{};
    std::uint32_t next_id_{1};
};
}  // namespace dualmesh
