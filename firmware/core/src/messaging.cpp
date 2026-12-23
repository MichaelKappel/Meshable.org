#include "dualmesh/messaging.hpp"
#include <limits>
namespace dualmesh {
MessagingService::MessagingService(IProtocol& a, IProtocol& b) noexcept : a_(a), b_(b) {}
IProtocol* MessagingService::find(Network n) const noexcept {
    if (!valid_network(n) || a_.network() == b_.network()) return nullptr;
    if (a_.network() == n) return &a_;
    if (b_.network() == n) return &b_;
    return nullptr;
}
Error MessagingService::activate(Network n) noexcept {
    auto* target = find(n);
    if (!target) return Error::invalid;
    if (release_pending_) return Error::transport;
    if (target == active_) return Error::none;
    if (shutdown() != Error::none) return Error::transport;
    revise_lifecycle();
    active_ = target;
    if (!target->start()) {
        // Partial startup may hold the radio or have started autonomous activity.
        target->tx_uncertain();
        (void)shutdown();
        return Error::transport;
    }
    return Error::none;
}
Error MessagingService::shutdown() noexcept {
    if (!active_) return Error::none;
    end_observations();
    revise_lifecycle();
    if (!active_->stop()) {
        // Failed release cannot exclude autonomous protocol emissions.
        if (!release_pending_) active_->tx_uncertain();
        release_pending_ = true;
        return Error::transport;
    }
    active_ = nullptr;
    release_pending_ = false;
    return Error::none;
}
Receipt MessagingService::enqueue(Network n, std::string_view address,
                                  std::string_view text) noexcept {
    Message m{};
    m.network = n;
    if (!find(n) || reserved_fixture_label(address) || !m.destination.assign(address) ||
        !m.text.assign(text))
        return {0, Error::invalid};
    if (count_ == queue_capacity) return {0, Error::full};
    if (next_id_ == 0) return {0, Error::exhausted};
    m.tx_epoch = find(n)->tx_epoch();
    m.id = next_id_++;
    queue_[count_++] = m;
    revise_queue();
    return {m.id, Error::none};
}
ServiceState MessagingService::service_active(Network& source, DecodedMessage& decoded) noexcept {
    refresh_observations();
    if (!online()) return ServiceState::idle;
    DecodedMessage candidate{};
    ProtocolReport report{};
    const auto state = active_->service_with_report(candidate, report);
    refresh_observations();
    if (state == ServiceState::reported) {
        // Unmatched, duplicate, stale or malformed reports are not RX or a
        // protocol result. They never update a record or trigger an alert.
        if (!apply_report(report)) return ServiceState::idle;
        source = active_->network();
        return ServiceState::reported;
    }
    if (state == ServiceState::idle) return state;
    if (state == ServiceState::received && candidate.sender.valid_nonempty() &&
        candidate.text.valid_nonempty() &&
        valid_ingress_origin(active_->network(), candidate.sender.view(), candidate.origin)) {
        // Only validated logical content crosses the adapter boundary.
        // Canonicalize the unused tail even if the adapter supplied raw bytes.
        (void)candidate.sender.assign(candidate.sender.view());
        (void)candidate.text.assign(candidate.text.view());
        source = active_->network();
        decoded = candidate;
        return state;
    }
    // Malformed adapter data or a fault is an adapter failure, not a packet to forward.
    // A service fault may also involve native timer/relay/ACK activity.
    active_->tx_uncertain();
    (void)shutdown();
    return ServiceState::fault;
}
void MessagingService::hold_tx() noexcept {
    if (!tx_held_) {
        tx_held_ = true;
        revise_queue();
    }
}
std::optional<TxResumeReview> MessagingService::review_tx_resume() const noexcept {
    if (!tx_held_ || !online() || queue_revision_ == UINT64_MAX ||
        !matches_lifecycle(lifecycle_revision_))
        return {};
    const auto* mt = find(Network::meshtastic);
    const auto* mc = find(Network::meshcore);
    if (!mt || !mc) return {};
    return TxResumeReview{queue_revision_, lifecycle_revision_, mt->tx_epoch(), mc->tx_epoch()};
}
bool MessagingService::tx_resume_current(TxResumeReview review) const noexcept {
    const auto current = review_tx_resume();
    return current && current->revision == review.revision &&
           current->lifecycle == review.lifecycle &&
           current->meshtastic_epoch == review.meshtastic_epoch &&
           current->meshcore_epoch == review.meshcore_epoch;
}
bool MessagingService::resume_tx(TxResumeReview review) noexcept {
    if (!tx_resume_current(review)) return false;
    tx_held_ = false;
    revise_queue();
    return true;
}
PumpState MessagingService::pump_step(Outcome& result) noexcept {
    refresh_observations();
    if (!online()) return PumpState::idle;
    for (std::size_t i = 0; i < count_; ++i) {
        if (queue_[i].network != active_->network()) continue;
        if (tx_held_) return PumpState::held;  // no attempt, outcome and counters untouched
        const auto id = queue_[i].id;
        const auto& message = queue_[i];
        // Stale or unset authorization is terminal, never upgraded in place.
        auto e = (!message.tx_epoch || message.tx_epoch != active_->tx_epoch())
                     ? Error::invalid
                     : active_->admit_tx(message);
        // Admission may itself discover a changed or revoked profile.
        if ((e == Error::none || e == Error::busy) && message.tx_epoch != active_->tx_epoch())
            e = Error::invalid;
        bool authorization_lost = false;
        SubmissionTracking tracking{};
        if (e == Error::none) {
            e = active_->submit_tracked(message, {id, lifecycle_revision_, message.tx_epoch},
                                        tracking);
            authorization_lost = message.tx_epoch != active_->tx_epoch();
            // A reported acceptance across a revoked grant is uncertain. A
            // definitive rejection stays a rejection, but cannot be retried.
            if (authorization_lost) {
                if (e == Error::none)
                    e = Error::uncertain;
                else if (e == Error::busy)
                    e = Error::invalid;
            }
        }
        switch (e) {
            case Error::busy:
                result = {id, Delivery::deferred, e};
                last_attempt_ = result;
                if (deferrals_[i] != UINT32_MAX) ++deferrals_[i];
                return PumpState::deferred;  // never bypass this network's head
            case Error::none:
                result = {id, Delivery::submitted, e};
                break;
            case Error::invalid:
            case Error::offline:
            case Error::full:
            case Error::transport:
            case Error::exhausted:
                result = {id, Delivery::failed, e};
                break;
            case Error::uncertain:
            default:
                result = {id, Delivery::uncertain, Error::uncertain};
                break;
        }
        record_terminal(i,
                        result.delivery == Delivery::submitted   ? TerminalKind::submitted
                        : result.delivery == Delivery::uncertain ? TerminalKind::uncertain
                                                                 : TerminalKind::failed,
                        result.error, tracking);
        erase(i);  // even uncertain: may already be accepted; no replay
        last_attempt_ = result;
        if (authorization_lost || result.delivery == Delivery::uncertain) {
            active_->tx_uncertain();
            (void)shutdown();
        }
        return PumpState::completed;
    }
    return PumpState::idle;
}
void MessagingService::erase(std::size_t index) noexcept {
    for (std::size_t j = index + 1; j < count_; ++j) {
        queue_[j - 1] = queue_[j];
        deferrals_[j - 1] = deferrals_[j];
    }
    queue_[--count_] = Message{};
    deferrals_[count_] = 0;
    revise_queue();
}
bool MessagingService::queued_at(std::size_t index, Message& result) const noexcept {
    if (index >= count_) return false;
    result = queue_[index];
    return true;
}
bool MessagingService::find_queued(std::uint32_t id, Message& result) const noexcept {
    if (!id) return false;
    for (std::size_t i = 0; i < count_; ++i)
        if (queue_[i].id == id) {
            result = queue_[i];
            return true;
        }
    return false;
}
void MessagingService::record_terminal(std::size_t i, TerminalKind kind, Error error,
                                       SubmissionTracking tracking) noexcept {
    terminal_[terminal_next_] = {queue_[i].id, queue_[i].network, kind, error, deferrals_[i]};
    correlations_[terminal_next_] = {};
    if (kind == TerminalKind::submitted && tracking.key &&
        valid_report_origin(queue_[i].network, tracking.origin) &&
        matches_lifecycle(lifecycle_revision_) && queue_[i].tx_epoch) {
        terminal_[terminal_next_].observation = ProtocolObservation::awaiting;
        terminal_[terminal_next_].origin = tracking.origin;
        correlations_[terminal_next_] = {{queue_[i].id, lifecycle_revision_, queue_[i].tx_epoch},
                                         tracking};
    }
    terminal_next_ = (terminal_next_ + 1) % terminal_capacity;
    if (terminal_count_ < terminal_capacity)
        ++terminal_count_;
    else if (terminal_evicted_ != UINT32_MAX)
        ++terminal_evicted_;
}
void MessagingService::end_observations() noexcept {
    for (std::size_t i = 0; i < terminal_capacity; ++i) {
        if (terminal_[i].observation == ProtocolObservation::awaiting) {
            terminal_[i].observation = ProtocolObservation::session_ended;
            correlations_[i] = {};
        }
    }
}
void MessagingService::refresh_observations() noexcept {
    if (!online()) {
        end_observations();
        return;
    }
    const auto epoch = active_->tx_epoch();
    for (std::size_t i = 0; i < terminal_capacity; ++i) {
        if (terminal_[i].observation != ProtocolObservation::awaiting) continue;
        const auto& c = correlations_[i];
        if (!epoch || c.tag.epoch != epoch || !matches_lifecycle(c.tag.lifecycle) ||
            terminal_[i].network != active_->network()) {
            terminal_[i].observation = ProtocolObservation::session_ended;
            correlations_[i] = {};
        }
    }
}
bool MessagingService::apply_report(const ProtocolReport& report) noexcept {
    if (!online() || !valid_report_origin(active_->network(), report.origin) || !report.key ||
        !report.tag.id || !report.tag.epoch || !matches_lifecycle(report.tag.lifecycle) ||
        report.tag.epoch != active_->tx_epoch())
        return false;
    ProtocolObservation observation;
    switch (report.kind) {
        case ReportKind::response:
            observation = ProtocolObservation::response;
            break;
        case ReportKind::negative:
            observation = ProtocolObservation::negative;
            break;
        case ReportKind::timeout:
            observation = ProtocolObservation::timeout;
            break;
        default:
            return false;
    }
    for (std::size_t i = 0; i < terminal_capacity; ++i) {
        auto& t = terminal_[i];
        const auto& c = correlations_[i];
        if (t.observation == ProtocolObservation::awaiting && t.network == active_->network() &&
            c.tag.id == report.tag.id && c.tag.lifecycle == report.tag.lifecycle &&
            c.tag.epoch == report.tag.epoch && c.tracking.key == report.key &&
            c.tracking.origin == report.origin) {
            t.observation = observation;
            correlations_[i] = {};
            return true;
        }
    }
    return false;
}
bool MessagingService::terminal_at(std::size_t index, TerminalRecord& out) const noexcept {
    if (index >= terminal_count_) return false;
    out = terminal_[(terminal_next_ + terminal_capacity - 1 - index) % terminal_capacity];
    return true;
}
std::optional<std::uint32_t> MessagingService::queued_deferrals(std::uint32_t id) const noexcept {
    for (std::size_t i = 0; i < count_; ++i)
        if (queue_[i].id == id) return deferrals_[i];
    return {};
}
bool MessagingService::remove_queued(std::uint32_t id, TerminalKind kind) noexcept {
    for (std::size_t i = 0; i < count_; ++i) {
        if (queue_[i].id == id) {
            record_terminal(i, kind, Error::none);
            erase(i);
            return true;
        }
    }
    return false;
}
bool MessagingService::cancel(std::uint32_t id) noexcept {
    return remove_queued(id, TerminalKind::cancelled);
}
bool MessagingService::return_to_draft(std::uint32_t id) noexcept {
    return remove_queued(id, TerminalKind::returned_to_draft);
}
std::size_t MessagingService::pending(Network n) const noexcept {
    std::size_t total = 0;
    for (std::size_t i = 0; i < count_; ++i)
        if (queue_[i].network == n) ++total;
    return total;
}
}  // namespace dualmesh
