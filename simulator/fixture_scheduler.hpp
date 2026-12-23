#pragma once
#include "dualmesh/regional_admission.hpp"
#include <type_traits>
namespace meshable::simulator {
// In-memory synthetic-only dispatcher. Owns exactly one frame and calls a
// synchronous local sink only after admission. No radio port or RF authority.
class FixtureScheduler final {
public:
    enum class State {
        idle,
        waiting,
        admitted,
        rejected,
        stale,
        expired,
        canceled,
        sink_rejected,
        sink_uncertain
    };
    enum class SinkResult { accepted, rejected, uncertain };
    struct Attempt {
        dualmesh::wire::Frame frame{};
        dualmesh::EmissionIntent intent{};
        std::uint64_t id{};
    };
    explicit FixtureScheduler(dualmesh::SyntheticRadioRule rule) noexcept : gate_(rule) {}
    FixtureScheduler(dualmesh::SyntheticRadioRule rule, dualmesh::Network second) noexcept
        : gate_(rule, second) {}
    bool configure(dualmesh::SyntheticRadioProfile profile, std::uint64_t now) noexcept {
        if (dispatching_) return false;
        pending_.reset();
        network_.reset();
        if (!gate_.configure(profile) || !gate_.arm(now)) return false;
        network_ = profile.network;
        return true;
    }
    bool schedule(const dualmesh::wire::Frame& frame, dualmesh::EmissionIntent intent,
                  std::uint64_t revision, std::uint64_t now, std::uint64_t delay,
                  std::uint64_t ttl) noexcept {
        if (!advance(now) || pending_ || !network_ || frame.network != *network_ ||
            !gate_.epoch() || revision == UINT64_MAX || next_id_ == UINT64_MAX || !ttl ||
            delay > UINT64_MAX - now || ttl > UINT64_MAX - now - delay)
            return false;
        switch (intent) {
            case dualmesh::EmissionIntent::user:
            case dualmesh::EmissionIntent::ack:
            case dualmesh::EmissionIntent::relay:
            case dualmesh::EmissionIntent::timer:
                break;
            default:
                return false;
        }
        dualmesh::wire::Envelope e{};
        if (dualmesh::wire::inspect(frame, e) != dualmesh::wire::Status::ok) return false;
        Pending p{};
        if (dualmesh::wire::decode(frame.network, frame.bytes.data(), frame.length,
                                   p.attempt.frame) != dualmesh::wire::Status::ok)
            return false;
        p.attempt.intent = intent;
        p.attempt.id = next_id_++;
        p.revision = revision;
        p.due = now + delay;
        p.expiry = p.due + ttl;
        p.epoch = gate_.epoch();
        pending_ = p;
        return true;
    }
    template <class Sink>
    State service(std::optional<dualmesh::Network> active, std::uint64_t revision,
                  std::uint64_t now, bool sink_ready, Attempt& out, Sink&& sink) noexcept {
        static_assert(std::is_nothrow_invocable_r_v<SinkResult, Sink, const Attempt&>,
                      "local sink must return a checked outcome without throwing");
        if (dispatching_) return State::rejected;
        if (!advance(now)) return State::rejected;
        if (!pending_) return State::idle;
        const auto p = *pending_;
        if (!active || *active != p.attempt.frame.network || revision != p.revision ||
            revision == UINT64_MAX || p.epoch != gate_.epoch()) {
            pending_.reset();
            return State::stale;
        }
        if (now >= p.expiry) {
            pending_.reset();
            return State::expired;
        }
        if (now < p.due || !sink_ready) return State::waiting;
        pending_.reset();  // no automatic retry, even if admission fails
        if (sequence_ == UINT64_MAX) {
            gate_.uncertain();
            return State::rejected;
        }
        if (gate_.admit_frame(p.epoch, p.attempt.intent, p.attempt.frame, now,
                              {p.epoch, ++sequence_, now}) != dualmesh::Error::none)
            return State::rejected;
        // Charge remains spent even if the local sink refuses or its outcome is
        // uncertain. Consume before invoking: no retry and no second dispatch.
        dispatching_ = true;
        const auto result = sink(p.attempt);
        dispatching_ = false;
        if (!gate_.epoch() || (result != SinkResult::accepted && result != SinkResult::rejected)) {
            uncertain();
            return State::sink_uncertain;
        }
        if (result == SinkResult::rejected) return State::sink_rejected;
        out = p.attempt;
        return State::admitted;
    }
    bool cancel() noexcept {
        if (dispatching_) return false;
        const bool had = pending_.has_value();
        pending_.reset();
        return had;
    }
    bool pending() const noexcept { return pending_.has_value(); }
    bool pending_for(dualmesh::Network n) const noexcept {
        return pending_ && pending_->attempt.frame.network == n;
    }
    std::uint64_t pending_id() const noexcept { return pending_ ? pending_->attempt.id : 0; }
    bool advance(std::uint64_t now) noexcept {
        if (dispatching_) return false;
        if (gate_.advance(now)) return true;
        pending_.reset();
        return false;
    }
    void uncertain() noexcept {
        pending_.reset();
        network_.reset();
        gate_.uncertain();
    }
    std::uint64_t remaining() const noexcept { return gate_.remaining(); }

private:
    struct Pending {
        Attempt attempt{};
        std::uint64_t revision{}, due{}, expiry{};
        std::uint32_t epoch{};
    };
    dualmesh::SyntheticRegionalAdmission gate_;
    std::optional<Pending> pending_{};
    std::optional<dualmesh::Network> network_{};
    std::uint64_t next_id_{1}, sequence_{};
    bool dispatching_{};
};
// Deliberately fictitious band and synthetic policy; not real country rules.
inline dualmesh::SyntheticRadioRule group_rule() noexcept {
    return {1,        2,          3,      4,       5,       6,    7,    dualmesh::Network::meshcore,
            1000000,  2000000,    125000, 1000000, 2000000, 1000, 1200, true,
            10000000, UINT64_MAX, 100};
}
inline dualmesh::SyntheticRadioProfile group_profile() noexcept {
    return {1,       2,      3,      4,     5,    6,    7,    dualmesh::Network::meshcore,
            1062500, 125000, 125000, 1000,  300,  100,  true, true,
            8,       7,      1,      false, true, false};
}
inline dualmesh::SyntheticRadioRule direct_rule() noexcept {
    auto r = group_rule();
    r.network = dualmesh::Network::meshtastic;
    return r;
}
inline dualmesh::SyntheticRadioProfile direct_profile() noexcept {
    auto p = group_profile();
    p.network = dualmesh::Network::meshtastic;
    return p;
}
}  // namespace meshable::simulator
