#pragma once
#include <DualMeshCore.h>
#include <array>
namespace meshable::pager_app {
enum class ArchiveResult : std::uint8_t {
    not_attempted,
    unavailable,
    disabled,
    retained,
    rejected
};
// Local decoded-event observations only; never RF loss, durable storage or audible proof.
// No sender, body, packet ID or timestamp is retained. Each category saturates independently.
struct ReceiveHealthRow {
    std::uint32_t inbox_retained{}, inbox_missed{}, history_retained{}, history_disabled{},
        history_unavailable{}, history_rejected{}, missed_history_retained{}, alert_accepted{},
        alert_rejected{}, alert_muted{};
};
// Accepted requests are not audible proof. Track their later retirement in the
// actual queue owner, independently of the Runtime receive counters.
struct AlertLifecycle {
    std::uint32_t accepted{}, finished{}, failed{}, cancelled{}, muted_discarded{},
        fault_discarded{}, uncertain{};
    std::size_t pending{};
    bool active{}, blocked{}, saturated{};
};
class ReceiveHealth final {
public:
    ReceiveHealthRow row(dualmesh::Network n) const noexcept {
        return dualmesh::valid_network(n) ? rows_[index(n)] : ReceiveHealthRow{};
    }
    std::uint32_t invalid_inputs() const noexcept { return invalid_; }
    std::uint32_t protocol_faults() const noexcept { return faults_; }
    bool saturated() const noexcept { return saturated_; }
    void protocol_fault() noexcept { increment(faults_); }
    void observe(dualmesh::Network n, dualmesh::Error error, ArchiveResult archive, bool accepted,
                 bool muted) noexcept {
        using dualmesh::Error;
        if (!dualmesh::valid_network(n) ||
            (error != Error::none && error != Error::full && error != Error::exhausted)) {
            increment(invalid_);
            return;
        }
        auto& r = rows_[index(n)];
        increment(error == Error::none ? r.inbox_retained : r.inbox_missed);
        switch (archive) {
            case ArchiveResult::retained:
                increment(r.history_retained);
                if (error != Error::none) increment(r.missed_history_retained);
                break;
            case ArchiveResult::disabled:
                increment(r.history_disabled);
                break;
            case ArchiveResult::unavailable:
                increment(r.history_unavailable);
                break;
            case ArchiveResult::rejected:
                increment(r.history_rejected);
                break;
            case ArchiveResult::not_attempted:
                break;  // impossible on a valid Runtime receive
        }
        increment(muted ? r.alert_muted : accepted ? r.alert_accepted : r.alert_rejected);
    }

private:
    static std::size_t index(dualmesh::Network n) noexcept {
        return n == dualmesh::Network::meshcore ? 1 : 0;
    }
    void increment(std::uint32_t& n) noexcept {
        if (n != UINT32_MAX) ++n;
        if (n == UINT32_MAX) saturated_ = true;
    }
    std::array<ReceiveHealthRow, 2> rows_{};
    std::uint32_t invalid_{}, faults_{};
    bool saturated_{};
};
}  // namespace meshable::pager_app
