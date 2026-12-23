#pragma once
#include "fixture_scheduler.hpp"
#include "mt_pki_fixture.hpp"
namespace meshable::simulator {
// Host-only request correlation and bound ingress. No radio callback, application queue, native
// peer enrollment, delivery receipt, production nonce custody or retry.
class DirectFixtureSession final {
public:
    enum class State {
        idle,
        scheduled,
        awaiting,
        matched,
        expired,
        canceled,
        rejected,
        sink_rejected,
        sink_uncertain
    };
    struct Ingress {
        pki::Status status;
        bool matched;
    };
    static constexpr std::uint64_t response_window = 5000000;
    explicit DirectFixtureSession(FixtureScheduler& scheduler, pki::Receiver& receiver,
                                  pki::OutgoingIdStore* store = nullptr) noexcept
        : scheduler_(scheduler), receiver_(receiver), store_(store) {
        if (store_) {
            pki::ReplayState loaded{};
            id_state_ = store_->load(loaded);
            if (id_state_ == pki::StoreState::ready && pki::increasing_ids(loaded))
                adopt_ids(loaded);
            else if (id_state_ != pki::StoreState::missing)
                id_state_ = pki::StoreState::blocked;
        }
    }
    bool initialize_ids() noexcept {
        if (dispatching_ || !store_ || id_state_ != pki::StoreState::missing || busy())
            return false;
        pki::ReplayState loaded{};
        if (!store_->initialize() || store_->load(loaded) != pki::StoreState::ready ||
            !pki::increasing_ids(loaded) || loaded.count) {
            id_state_ = pki::StoreState::blocked;
            return false;
        }
        id_state_ = pki::StoreState::ready;
        adopt_ids(loaded);
        return true;
    }
    void inhibit_ids() noexcept {
        if (dispatching_)
            scheduler_.uncertain();
        else
            cancel();
        if (store_) id_state_ = pki::StoreState::blocked;
    }
    std::uint32_t next_id() const noexcept {
        return id_state_ == pki::StoreState::ready && highest_id_ != UINT32_MAX &&
                       (!store_ || ids_.count < pki::replay_capacity)
                   ? highest_id_ + 1
                   : 0;
    }
    std::uint32_t highest_id() const noexcept { return highest_id_; }
    std::size_t reserved_ids() const noexcept { return ids_.count; }
    const char* id_status() const noexcept {
        if (!store_) return "volatile only (restart clears outgoing IDs)";
        if (id_state_ == pki::StoreState::missing)
            return "uninitialized (explicit outgoing setup required)";
        if (id_state_ == pki::StoreState::blocked) return "persistent outgoing fixture IDs blocked";
        return next_id() ? "persistent outgoing fixture IDs ready"
                         : "persistent outgoing fixture IDs exhausted";
    }
    DirectFixtureSession(const DirectFixtureSession&) = delete;
    DirectFixtureSession& operator=(const DirectFixtureSession&) = delete;
    bool schedule(std::uint32_t id, std::string_view text, std::optional<dualmesh::Network> active,
                  std::uint64_t rev, std::uint64_t now, std::uint64_t delay) noexcept {
        if (dispatching_) return false;
        advance(active, rev, now);
        if (active != dualmesh::Network::meshtastic || busy() || scheduler_.pending() ||
            !next_id() || !id || id <= highest_id_ || rev == UINT64_MAX ||
            delay > UINT64_MAX - now || response_window > UINT64_MAX - now - delay)
            return false;
        dualmesh::wire::Frame frame{};
        if (pki::encode_direct(id, text, frame) != pki::Status::text) return false;
        // No frame publication or expectation before the durable ID reservation.
        // A committed ID remains spent even if scheduling or later admission fails.
        if (store_) {
            if (!store_->append(ids_, id)) {
                id_state_ = pki::StoreState::blocked;
                return false;
            }
            ids_.ids[ids_.count++] = id;
            highest_id_ = id;
        }
        if (!scheduler_.schedule(frame, dualmesh::EmissionIntent::user, rev, now, delay,
                                 response_window))
            return false;
        highest_id_ = id;
        request_ = id;
        revision_ = rev;
        ticket_ = scheduler_.pending_id();
        state_ = State::scheduled;
        reason_ = 0;
        return true;
    }
    // Only a successful exact-frame admission AND accepted local sink outcome
    // create a response expectation. The caller supplies no raw routing result.
    template <class Sink>
    bool service(std::optional<dualmesh::Network> active, std::uint64_t rev, std::uint64_t now,
                 bool sink_ready, FixtureScheduler::Attempt& out, Sink&& sink) noexcept {
        if (dispatching_) return false;
        advance(active, rev, now);
        if (state_ != State::scheduled) return false;
        if (!owns_pending()) {
            state_ = State::canceled;
            return false;
        }
        if (response_window > UINT64_MAX - now) {
            scheduler_.cancel();
            state_ = State::rejected;
            return false;
        }
        FixtureScheduler::Attempt candidate{};
        dispatching_ = true;
        const auto s = scheduler_.service(active, rev, now, sink_ready, candidate, sink);
        dispatching_ = false;
        switch (s) {
            case FixtureScheduler::State::admitted:
                if (candidate.id != ticket_) {
                    state_ = State::rejected;
                    return false;
                }
                expiry_ = now + response_window;
                state_ = State::awaiting;
                out = candidate;
                return true;
            case FixtureScheduler::State::waiting:
                return false;
            case FixtureScheduler::State::expired:
                state_ = State::expired;
                return false;
            case FixtureScheduler::State::stale:
                state_ = State::canceled;
                return false;
            case FixtureScheduler::State::sink_rejected:
                state_ = State::sink_rejected;
                return false;
            case FixtureScheduler::State::sink_uncertain:
                state_ = State::sink_uncertain;
                return false;
            default:
                state_ = State::rejected;
                return false;
        }
    }
    // Bind a single receiver for this session. Decode, authenticate and spend
    // its incoming ID before checking the response window. No raw RoutingData
    // entry point, deferred receipt or caller-selected replacement receiver.
    // Text remains available for ordinary typed fixture ingress.
    Ingress receive(const dualmesh::wire::Frame& frame, pki::Result& out,
                    std::optional<dualmesh::Network> active, std::uint64_t rev,
                    std::uint64_t now) noexcept {
        if (dispatching_) return {pki::Status::bad_frame, false};
        const bool clock_valid = now >= last_now_;
        advance(active, rev, now);
        if (!clock_valid || active != dualmesh::Network::meshtastic || rev == UINT64_MAX)
            return {pki::Status::bad_frame, false};
        const auto status = receiver_.accept(frame, out);
        if (status != pki::Status::routing || state_ != State::awaiting ||
            out.routing.request_id != request_)
            return {status, false};
        reason_ = out.routing.reason;
        state_ = State::matched;
        return {status, true};
    }
    void advance(std::optional<dualmesh::Network> active, std::uint64_t rev,
                 std::uint64_t now) noexcept {
        if (dispatching_) return;
        if (now < last_now_) {
            scheduler_.uncertain();
            state_ = State::rejected;
            return;
        }
        last_now_ = now;
        if (busy() &&
            (active != dualmesh::Network::meshtastic || rev != revision_ || rev == UINT64_MAX))
            cancel();
        if (state_ == State::awaiting && now >= expiry_) state_ = State::expired;
    }
    bool cancel() noexcept {
        if (dispatching_ || !busy()) return false;
        if (state_ == State::scheduled && owns_pending()) scheduler_.cancel();
        state_ = State::canceled;
        return true;
    }
    bool busy() const noexcept { return state_ == State::scheduled || state_ == State::awaiting; }
    State state() const noexcept { return state_; }
    std::uint32_t request() const noexcept { return request_; }
    std::uint8_t reason() const noexcept { return reason_; }
    std::uint64_t remaining() const noexcept { return scheduler_.remaining(); }
    const char* status() const noexcept {
        switch (state_) {
            case State::idle:
                return "idle";
            case State::scheduled:
                return "scheduled";
            case State::awaiting:
                return "awaiting fixture routing";
            case State::matched:
                return "matched fixture routing (not delivery)";
            case State::expired:
                return "expired";
            case State::canceled:
                return "canceled";
            case State::rejected:
                return "rejected";
            case State::sink_rejected:
                return "local sink rejected";
            case State::sink_uncertain:
                return "local sink uncertain (dispatcher inhibited)";
        }
        return "rejected";
    }

private:
    bool owns_pending() const noexcept {
        return ticket_ && scheduler_.pending_id() == ticket_ &&
               scheduler_.pending_for(dualmesh::Network::meshtastic);
    }
    void adopt_ids(const pki::ReplayState& loaded) noexcept {
        ids_ = loaded;
        highest_id_ = ids_.count ? ids_.ids[ids_.count - 1] : 0;
    }
    FixtureScheduler& scheduler_;
    pki::Receiver& receiver_;
    pki::OutgoingIdStore* store_{};
    pki::ReplayState ids_{};
    pki::StoreState id_state_{pki::StoreState::ready};
    State state_{State::idle};
    std::uint32_t highest_id_{}, request_{};
    std::uint64_t revision_{}, expiry_{}, last_now_{}, ticket_{};
    std::uint8_t reason_{};
    bool dispatching_{};
};
}  // namespace meshable::simulator
