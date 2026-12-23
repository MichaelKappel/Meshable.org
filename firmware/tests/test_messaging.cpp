#include "dualmesh/messaging.hpp"
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>
#include <algorithm>
#include "check.hpp"
using namespace dualmesh;
struct Fake final : IProtocol {
public:
    // Explicit synthetic admission: this adapter cannot emit RF.
    std::uint32_t tx_epoch() const noexcept override { return epoch; }
    Error admit_tx(const Message&) noexcept override {
        ++admissions;
        if (revoke_on_admit) ++epoch;
        return next_admit;
    }
    void tx_uncertain() noexcept override {
        ++uncertainties;
        if (revoke_on_fault) epoch = 0;
    }
    std::uint32_t epoch{1};
    unsigned uncertainties{}, admissions{};
    bool revoke_on_admit{}, revoke_on_fault{}, revoke_on_submit{};
    Error next_admit{Error::none};

    explicit Fake(Network n, int& owners) : n(n), owners(owners) {}
    Network n;
    int& owners;
    bool fail_start{}, partial_start{}, fail_stop{}, running{}, fail_send{};
    unsigned sends{}, starts{}, stops{};
    Error next_submit{Error::none};
    std::uint32_t last_id{};
    Network network() const noexcept override { return n; }
    bool start() noexcept override {
        CHECK(owners == 0);
        ++starts;
        if (fail_start && !partial_start) return false;
        running = true;
        ++owners;
        return !fail_start;
    }
    bool stop() noexcept override {
        ++stops;
        if (fail_stop) return false;
        if (running) {
            running = false;
            --owners;
        }
        return true;
    }
    bool tracked{};
    ReportOrigin report_origin{ReportOrigin::adapter};
    ProtocolReport saved{}, event{};
    bool event_pending{}, drift_on_event{};
    Error submit_tracked(const Message& m, SubmissionTag tag,
                         SubmissionTracking& tracking) noexcept override {
        tracking = {};
        auto& key = tracking.key;
        auto e = submit(m);
        key = tracked && e == Error::none ? std::uint64_t(m.id) + 100 : 0;
        tracking.origin = report_origin;
        if (key) saved = {tag, key, ReportKind::response, report_origin};
        return e;
    }
    ServiceState service_with_report(DecodedMessage& d, ProtocolReport& r) noexcept override {
        if (!event_pending) return service(d);
        event_pending = false;
        r = event;
        if (drift_on_event) ++epoch;
        return ServiceState::reported;
    }
    ServiceState next_service{ServiceState::idle};
    DecodedMessage next_decoded{};
    ServiceState service(DecodedMessage& d) noexcept override {
        d = next_decoded;
        return next_service;
    }  // synthetic adapter
    Error submit(const Message& m) noexcept override {
        CHECK(running && m.network == n);
        ++sends;
        last_id = m.id;
        if (revoke_on_submit) ++epoch;
        if (next_submit != Error::none) {
            auto e = next_submit;
            next_submit = Error::none;
            return e;
        }
        return fail_send ? Error::transport : Error::none;
    }
};
// Independent host reference: a vector queue and newest-first terminal list.
// Track review invalidation by explicit model mutations, not implementation counters.
static void queue_model(std::uint32_t seed) {
    struct Item {
        std::uint32_t id;
        Network n;
        std::uint32_t busy;
    };
    std::vector<Item> pending;
    std::vector<TerminalRecord> results;
    std::uint32_t next_id = 1, evicted = 0;
    int owners = 0;
    Fake a(Network::meshtastic, owners), b(Network::meshcore, owners);
    MessagingService q(a, b);
    std::optional<Network> active;
    bool held = false, valid_review = false;
    std::optional<TxResumeReview> review;
    std::optional<Outcome> last;
    auto random = [&]() {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        return seed;
    };
    auto retire = [&](auto it, TerminalKind kind, Error e) {
        results.insert(results.begin(), {it->id, it->n, kind, e, it->busy});
        pending.erase(it);
        valid_review = false;
        if (results.size() > terminal_capacity) {
            results.pop_back();
            ++evicted;
        }
    };
    for (unsigned step = 0; step < 5000; ++step) {
        const auto op = random() % 12;
        const auto n = random() % 2 ? Network::meshcore : Network::meshtastic;
        if (op < 3) {
            const auto receipt = q.enqueue(n, "peer", "body");
            if (pending.size() == queue_capacity)
                CHECK(receipt.error == Error::full && receipt.id == 0);
            else {
                CHECK(receipt.error == Error::none && receipt.id == next_id);
                pending.push_back({next_id++, n, 0});
                valid_review = false;
            }
        } else if (op == 3) {
            CHECK(q.activate(n) == Error::none);
            if (active != n) {
                active = n;
                valid_review = false;
            }
        } else if (op == 4) {
            CHECK(q.shutdown() == Error::none);
            if (active) {
                active.reset();
                valid_review = false;
            }
        } else if (op == 5) {
            q.hold_tx();
            if (!held) {
                held = true;
                valid_review = false;
            }
        } else if (op == 6) {
            review = q.review_tx_resume();
            valid_review = held && active.has_value();
            CHECK(review.has_value() == valid_review);
        } else if (op == 7) {
            if (review) {
                CHECK(q.resume_tx(*review) == valid_review);
                if (valid_review) {
                    held = false;
                    valid_review = false;
                }
            }
        } else if (op == 8 || op == 9) {
            auto id =
                pending.empty() || random() % 4 == 0 ? 0 : pending[random() % pending.size()].id;
            auto it =
                std::find_if(pending.begin(), pending.end(), [&](auto x) { return x.id == id; });
            CHECK((op == 8 ? q.cancel(id) : q.return_to_draft(id)) == (it != pending.end()));
            if (it != pending.end())
                retire(it, op == 8 ? TerminalKind::cancelled : TerminalKind::returned_to_draft,
                       Error::none);
        } else {
            auto it = std::find_if(pending.begin(), pending.end(),
                                   [&](auto x) { return active && x.n == *active; });
            auto& adapter = active == Network::meshcore ? b : a;
            const auto sends = adapter.sends, admissions = adapter.admissions;
            const Error choices[]{Error::none, Error::busy, Error::transport, Error::uncertain};
            const auto e = choices[random() % 4];
            adapter.next_submit = e;
            Outcome out{UINT32_MAX, Delivery::queued, Error::none};
            const auto state = q.pump_step(out);
            if (it == pending.end() || held) {
                CHECK(state == (it == pending.end() ? PumpState::idle : PumpState::held) &&
                      out.id == UINT32_MAX && adapter.sends == sends &&
                      adapter.admissions == admissions);
            } else {
                const auto id = it->id;
                const auto d = e == Error::none        ? Delivery::submitted
                               : e == Error::busy      ? Delivery::deferred
                               : e == Error::uncertain ? Delivery::uncertain
                                                       : Delivery::failed;
                CHECK(state == (e == Error::busy ? PumpState::deferred : PumpState::completed) &&
                      out.id == id && out.error == e && out.delivery == d &&
                      adapter.sends == sends + 1 && adapter.admissions == admissions + 1);
                last = Outcome{id, d, e};
                if (e == Error::busy)
                    ++it->busy;
                else {
                    retire(it,
                           e == Error::none        ? TerminalKind::submitted
                           : e == Error::uncertain ? TerminalKind::uncertain
                                                   : TerminalKind::failed,
                           e);
                    if (e == Error::uncertain) active.reset();
                }
            }
            adapter.next_submit = Error::none;
        }
        CHECK(q.pending() == pending.size() && q.active_network() == active &&
              q.tx_held() == held && owners == (active ? 1 : 0));
        if (review) CHECK(q.tx_resume_current(*review) == valid_review);
        const auto actual = q.last_attempt();
        CHECK(actual.has_value() == last.has_value());
        if (last)
            CHECK(actual->id == last->id && actual->delivery == last->delivery &&
                  actual->error == last->error);
        for (std::size_t i = 0; i < pending.size(); ++i) {
            Message m{};
            CHECK(q.queued_at(i, m) && m.id == pending[i].id && m.network == pending[i].n &&
                  q.queued_deferrals(m.id) == pending[i].busy);
        }
        CHECK(q.terminal_count() == results.size() && q.terminal_evicted() == evicted);
        for (std::size_t i = 0; i < results.size(); ++i) {
            TerminalRecord x{};
            const auto& e = results[i];
            CHECK(q.terminal_at(i, x) && x.id == e.id && x.network == e.network &&
                  x.kind == e.kind && x.error == e.error && x.deferrals == e.deferrals);
        }
    }
    CHECK(q.shutdown() == Error::none && owners == 0);
}
int main() {
    for (auto seed : {1u, 1701u, 0xdeadbeefu, 0xffffffffu})
        queue_model(seed);
    std::cout << "20000 deterministic queue/hold/ledger model operations passed\n";

    // Exact adapter tag, network, grant and lifecycle. No replay or RX.
    {
        int owners = 0;
        Fake a(Network::meshtastic, owners), b(Network::meshcore, owners);
        MessagingService q(a, b);
        a.tracked = b.tracked = true;
        Outcome o{};
        TerminalRecord t{};
        Network n = Network::meshcore;
        DecodedMessage d{};
        d.text.assign("sentinel");
        auto emit = [&](Fake& f, ProtocolReport r) {
            f.event = r;
            f.event_pending = true;
            return q.service_active(n, d);
        };
        auto send = [&](Network net) {
            auto id = q.enqueue(net, "peer", "body").id;
            CHECK(id && q.pump_step(o) == PumpState::completed && o.id == id &&
                  q.terminal_at(0, t) && t.observation == ProtocolObservation::awaiting);
            return id;
        };
        CHECK(q.activate(Network::meshtastic) == Error::none);
        auto first = send(Network::meshtastic);
        auto r = a.saved;
        auto bad = r;
        bad.key++;
        CHECK(emit(a, bad) == ServiceState::idle);
        bad = r;
        bad.tag.id++;
        CHECK(emit(a, bad) == ServiceState::idle);
        bad = r;
        bad.tag.lifecycle++;
        CHECK(emit(a, bad) == ServiceState::idle);
        bad = r;
        bad.tag.epoch++;
        CHECK(emit(a, bad) == ServiceState::idle);
        bad = r;
        bad.kind = static_cast<ReportKind>(255);
        CHECK(emit(a, bad) == ServiceState::idle);
        bad = r;
        bad.origin = ReportOrigin::public_mt_fixture;
        CHECK(emit(a, bad) == ServiceState::idle);
        bad.origin = static_cast<ReportOrigin>(255);
        CHECK(emit(a, bad) == ServiceState::idle);
        CHECK(q.terminal_at(0, t) && t.observation == ProtocolObservation::awaiting &&
              d.text.view() == "sentinel" && n == Network::meshcore);
        q.hold_tx();
        CHECK(emit(a, r) == ServiceState::reported && n == Network::meshtastic &&
              q.terminal_at(0, t) && t.id == first && t.kind == TerminalKind::submitted &&
              t.observation == ProtocolObservation::response && q.pending() == 0);
        r.kind = ReportKind::negative;
        CHECK(emit(a, r) == ServiceState::idle && q.terminal_at(0, t) &&
              t.observation == ProtocolObservation::response);
        CHECK(q.resume_tx(*q.review_tx_resume()));
        send(Network::meshtastic);
        r = a.saved;
        r.kind = ReportKind::timeout;
        CHECK(emit(a, r) == ServiceState::reported && q.terminal_at(0, t) &&
              t.observation == ProtocolObservation::timeout && q.pending() == 0);
        a.report_origin = ReportOrigin::public_mt_fixture;
        send(Network::meshtastic);
        r = a.saved;
        r.kind = ReportKind::negative;
        bad = r;
        bad.origin = ReportOrigin::adapter;
        CHECK(emit(a, bad) == ServiceState::idle && q.terminal_at(0, t) &&
              t.origin == ReportOrigin::public_mt_fixture &&
              t.observation == ProtocolObservation::awaiting);
        CHECK(emit(a, r) == ServiceState::reported && q.terminal_at(0, t) &&
              t.origin == ReportOrigin::public_mt_fixture &&
              t.observation == ProtocolObservation::negative);
        a.report_origin = ReportOrigin::adapter;
        send(Network::meshtastic);
        r = a.saved;
        CHECK(q.activate(Network::meshcore) == Error::none && q.terminal_at(0, t) &&
              t.observation == ProtocolObservation::session_ended);
        send(Network::meshcore);
        CHECK(emit(b, r) == ServiceState::idle && q.terminal_at(0, t) &&
              t.observation == ProtocolObservation::awaiting);
        b.drift_on_event = true;
        CHECK(emit(b, b.saved) == ServiceState::idle && q.terminal_at(0, t) &&
              t.observation == ProtocolObservation::session_ended);
        b.drift_on_event = false;
        send(Network::meshcore);
        r = b.saved;
        b.fail_stop = true;
        CHECK(q.shutdown() == Error::transport && q.terminal_at(0, t) &&
              t.observation == ProtocolObservation::session_ended);
        b.fail_stop = false;
        CHECK(q.shutdown() == Error::none && q.activate(Network::meshcore) == Error::none &&
              emit(b, r) == ServiceState::idle);
        send(Network::meshcore);
        r = b.saved;
        for (std::size_t i = 0; i < terminal_capacity; ++i)
            send(Network::meshcore);
        CHECK(emit(b, r) == ServiceState::idle && q.terminal_at(0, t) &&
              t.observation == ProtocolObservation::awaiting);
        b.report_origin = ReportOrigin::public_mt_fixture;
        CHECK(q.enqueue(Network::meshcore, "peer", "body").id &&
              q.pump_step(o) == PumpState::completed && q.terminal_at(0, t) &&
              t.kind == TerminalKind::submitted &&
              t.observation == ProtocolObservation::untracked &&
              emit(b, b.saved) == ServiceState::idle);
        b.report_origin = static_cast<ReportOrigin>(255);
        CHECK(q.enqueue(Network::meshcore, "peer", "body").id &&
              q.pump_step(o) == PumpState::completed && q.terminal_at(0, t) &&
              t.observation == ProtocolObservation::untracked);
        b.report_origin = ReportOrigin::adapter;
        b.next_submit = Error::uncertain;
        const auto last = q.enqueue(Network::meshcore, "peer", "body").id;
        CHECK(q.pump_step(o) == PumpState::completed && q.terminal_at(0, t) && t.id == last &&
              t.kind == TerminalKind::uncertain &&
              t.observation == ProtocolObservation::untracked && q.pending() == 0 && !q.online());
    }
    // Hold is a distinct local queue gate, not busy, offline or a terminal result.
    {
        int owners = 0;
        Fake a(Network::meshtastic, owners), b(Network::meshcore, owners);
        MessagingService q(a, b);
        Outcome out{999, Delivery::uncertain, Error::uncertain};
        CHECK(!q.tx_held() && !q.review_tx_resume());
        q.hold_tx();
        CHECK(q.tx_held() && !q.review_tx_resume() && q.pump_step(out) == PumpState::idle);
        const auto mt = q.enqueue(Network::meshtastic, "peer", "MT");
        const auto mc = q.enqueue(Network::meshcore, "peer", "MC");
        CHECK(q.activate(Network::meshtastic) == Error::none);
        for (unsigned i = 0; i < 50; ++i)
            CHECK(q.pump_step(out) == PumpState::held && out.id == 999);
        CHECK(a.admissions == 0 && a.sends == 0 && q.queued_deferrals(mt.id) == 0 &&
              !q.last_attempt() && q.terminal_count() == 0);
        a.next_decoded.sender.assign("peer");
        a.next_decoded.text.assign("RX while held");
        a.next_service = ServiceState::received;
        Network network{};
        DecodedMessage decoded{};
        CHECK(q.service_active(network, decoded) == ServiceState::received &&
              network == Network::meshtastic);
        auto review = q.review_tx_resume();
        CHECK(review && q.tx_resume_current(*review));
        q.hold_tx();
        CHECK(q.tx_resume_current(*review));
        CHECK(q.activate(Network::meshcore) == Error::none && q.tx_held() && !q.resume_tx(*review));
        CHECK(q.pump_step(out) == PumpState::held && b.admissions == 0 && b.sends == 0);
        review = q.review_tx_resume();
        const auto extra = q.enqueue(Network::meshcore, "peer", "extra");
        CHECK(review && !q.resume_tx(*review));
        review = q.review_tx_resume();
        CHECK(review && q.return_to_draft(extra.id) && !q.resume_tx(*review));
        review = q.review_tx_resume();
        CHECK(review && q.cancel(mt.id) && !q.resume_tx(*review));
        review = q.review_tx_resume();
        b.fail_stop = true;
        CHECK(review && q.shutdown() == Error::transport && q.tx_held() && !q.review_tx_resume() &&
              !q.resume_tx(*review));
        b.fail_stop = false;
        CHECK(q.shutdown() == Error::none && q.activate(Network::meshcore) == Error::none &&
              q.tx_held());
        CHECK(!q.resume_tx(*review));
        review = q.review_tx_resume();
        CHECK(review && q.resume_tx(*review) && !q.tx_held() && !q.resume_tx(*review));
        CHECK(q.pump_step(out) == PumpState::completed && out.id == mc.id &&
              out.delivery == Delivery::submitted && b.sends == 1);
        q.hold_tx();
        CHECK(!q.resume_tx(*review) && q.pump_step(out) == PumpState::idle &&
              q.terminal_count() == 3);
        CHECK(q.shutdown() == Error::none && owners == 0);
    }

    // Both network grants are part of a reviewed resumption. Offline epochs
    // may be zero; any change invalidates the review without removing items.
    {
        int owners = 0;
        Fake a(Network::meshtastic, owners), b(Network::meshcore, owners);
        MessagingService q(a, b);
        q.hold_tx();
        CHECK(q.activate(Network::meshcore) == Error::none);
        CHECK(q.enqueue(Network::meshtastic, "p", "MT").error == Error::none);
        CHECK(q.enqueue(Network::meshcore, "p", "MC").error == Error::none);
        auto review = q.review_tx_resume();
        CHECK(review && review->meshtastic_epoch == 1 && review->meshcore_epoch == 1);
        a.epoch = 0;
        CHECK(!q.tx_resume_current(*review) && !q.resume_tx(*review) && q.tx_held());
        review = q.review_tx_resume();
        CHECK(review && review->meshtastic_epoch == 0);
        a.epoch = 2;
        CHECK(!q.resume_tx(*review));
        review = q.review_tx_resume();
        b.epoch = 2;
        CHECK(review && !q.resume_tx(*review) && q.pending() == 2 && a.sends == 0 && b.sends == 0);
        review = q.review_tx_resume();
        CHECK(review && q.resume_tx(*review));
        Outcome o{};
        CHECK(q.pump_step(o) == PumpState::completed && o.error == Error::invalid && b.sends == 0);
        CHECK(q.shutdown() == Error::none && owners == 0);
    }
    // Drift inside submit cannot be converted into an ordinary acceptance or
    // a retry. Exact terminal ID retained; stop must confirm exclusive release.
    for (auto n : {Network::meshtastic, Network::meshcore}) {
        for (auto result : {Error::none, Error::busy, Error::transport, Error::uncertain,
                            static_cast<Error>(255)}) {
            for (bool release_fails : {false, true}) {
                int owners = 0;
                Fake a(Network::meshtastic, owners), b(Network::meshcore, owners);
                MessagingService q(a, b);
                auto& port = n == Network::meshtastic ? a : b;
                CHECK(q.activate(n) == Error::none);
                const auto head = q.enqueue(n, "p", "head");
                const auto tail = q.enqueue(n, "p", "tail");
                port.next_submit = result;
                port.revoke_on_submit = true;
                port.fail_stop = release_fails;
                Outcome o{};
                CHECK(q.pump_step(o) == PumpState::completed && o.id == head.id);
                const auto expected = result == Error::busy        ? Error::invalid
                                      : result == Error::transport ? Error::transport
                                                                   : Error::uncertain;
                CHECK(o.error == expected &&
                      o.delivery ==
                          (expected == Error::uncertain ? Delivery::uncertain : Delivery::failed));
                TerminalRecord t{};
                CHECK(q.terminal_at(0, t) && t.id == head.id && t.error == expected &&
                      t.deferrals == 0);
                CHECK(q.pending() == 1 && q.queued_deferrals(tail.id) == 0 && !q.online() &&
                      q.release_pending() == release_fails && port.sends == 1 &&
                      port.uncertainties >= 1);
                CHECK(q.pump_step(o) == PumpState::idle && port.sends == 1 && !q.cancel(head.id));
                port.fail_stop = false;
                CHECK(q.shutdown() == Error::none && owners == 0);
                port.revoke_on_submit = false;
                CHECK(q.activate(n) == Error::none && q.pump_step(o) == PumpState::completed &&
                      o.id == tail.id && o.error == Error::invalid && port.sends == 1);
                CHECK(q.shutdown() == Error::none);
            }
        }
    }

    // Terminal metadata follows exact IDs rather than queue positions; busy
    // observations do not evict terminal results or count as radio retries.
    {
        int owners = 0;
        Fake a(Network::meshtastic, owners), b(Network::meshcore, owners);
        MessagingService q(a, b);
        Outcome o{};
        TerminalRecord t{};
        CHECK(q.activate(Network::meshcore) == Error::none);
        const auto left = q.enqueue(Network::meshtastic, "a", "private body");
        const auto head = q.enqueue(Network::meshcore, "b", "private body");
        const auto tail = q.enqueue(Network::meshcore, "c", "private body");
        CHECK(!q.terminal_at(0, t) && q.queued_deferrals(head.id) == 0);
        b.next_admit = Error::busy;
        for (unsigned i = 0; i < 40; ++i)
            CHECK(q.pump_step(o) == PumpState::deferred && o.id == head.id);
        CHECK(q.terminal_count() == 0 && q.queued_deferrals(head.id) == 40 &&
              q.queued_deferrals(tail.id) == 0 && b.sends == 0);
        CHECK(q.cancel(left.id) && q.queued_deferrals(head.id) == 40);
        b.next_admit = Error::none;
        b.next_submit = Error::uncertain;
        CHECK(q.pump_step(o) == PumpState::completed && o.id == head.id && !q.online());
        CHECK(q.terminal_at(0, t) && t.id == head.id && t.network == Network::meshcore &&
              t.kind == TerminalKind::uncertain && t.error == Error::uncertain &&
              t.deferrals == 40);
        CHECK(!q.cancel(head.id) && !q.return_to_draft(head.id) && !q.queued_deferrals(head.id));
        CHECK(q.return_to_draft(tail.id) && q.terminal_at(0, t) && t.id == tail.id &&
              t.kind == TerminalKind::returned_to_draft && t.deferrals == 0);
        CHECK(q.terminal_at(2, t) && t.id == left.id && t.kind == TerminalKind::cancelled);
        CHECK(q.activate(Network::meshtastic) == Error::none);
        for (std::size_t i = 0; i < terminal_capacity + 5; ++i) {
            const auto id = q.enqueue(Network::meshtastic, "a", "body").id;
            a.next_admit = i % 2 ? Error::invalid : Error::none;
            CHECK(q.pump_step(o) == PumpState::completed && o.id == id);
            CHECK(q.terminal_at(0, t) && t.id == id &&
                  t.kind == (i % 2 ? TerminalKind::failed : TerminalKind::submitted) &&
                  t.deferrals == 0);
        }
        CHECK(q.terminal_count() == terminal_capacity && q.terminal_evicted() == 8 &&
              q.pending() == 0);
        CHECK(q.terminal_at(terminal_capacity - 1, t));
        const auto last = t.id;
        CHECK(!q.terminal_at(terminal_capacity, t) && t.id == last);
        CHECK(q.shutdown() == Error::none && q.terminal_count() == terminal_capacity);
    }
    // All accepted lengths canonicalize the complete tail, including aliased views.
    FixedText<max_text> field{};
    for (std::size_t n = 1; n <= max_text; ++n) {
        CHECK(field.assign(std::string(max_text, 'x')));
        CHECK(field.assign(field.view().substr(max_text - n)));
        CHECK(field.length == n && field.view() == std::string(n, 'x'));
        for (std::size_t i = n; i < max_text; ++i)
            CHECK(field.bytes[i] == 0);
    }
    CHECK(field.assign("longer label"));
    CHECK(field.assign(field.view().substr(7)) && field.view() == "label");
    const auto snapshot = field;
    CHECK(!field.assign("") && !field.assign(std::string(max_text + 1, 'a')) &&
          !field.assign(std::string("a\0b", 3)));
    CHECK(field.length == snapshot.length && field.bytes == snapshot.bytes);
    // Malformed raw metadata must not create an out-of-bounds view.
    for (auto bad : {max_text + 1, static_cast<std::size_t>(-1)}) {
        field.length = bad;
        CHECK(field.view().empty() && !field.valid_nonempty());
    }
    field.length = 0;
    CHECK(field.view().empty() && !field.valid_nonempty());
    CHECK(field.assign(std::string(max_text, 'x')) && field.valid_nonempty());
    for (std::size_t i = 0; i < max_text; ++i) {
        field.bytes[i] = 0;
        CHECK(!field.valid_nonempty());
        field.bytes[i] = 'x';
    }
    int owners = 0;
    Fake mt(Network::meshtastic, owners), mc(Network::meshcore, owners);
    {
        MessagingService s(mt, mc);
        CHECK(s.activate(Network::meshcore) == Error::none);
        mc.next_decoded.sender.bytes.fill('s');
        mc.next_decoded.sender.length = 1;
        mc.next_decoded.text.bytes.fill('t');
        mc.next_decoded.text.length = 2;
        mc.next_service = ServiceState::received;
        Network source = Network::meshtastic;
        DecodedMessage d{};
        CHECK(s.service_active(source, d) == ServiceState::received && source == Network::meshcore);
        CHECK(d.sender.view() == "s" && d.text.view() == "tt");
        for (std::size_t i = 1; i < max_address; ++i)
            CHECK(d.sender.bytes[i] == 0);
        for (std::size_t i = 2; i < max_text; ++i)
            CHECK(d.text.bytes[i] == 0);
        mc.next_service = ServiceState::idle;
        CHECK(s.shutdown() == Error::none);
    }
    // Every malformed sender/body position faults and leaves caller outputs intact.
    for (bool sender : {false, true}) {
        const auto cap = sender ? max_address : max_text;
        for (std::size_t which = 0; which < cap + 3; ++which) {
            MessagingService s(mt, mc);
            CHECK(s.activate(Network::meshcore) == Error::none);
            mc.next_decoded.sender.assign(std::string(max_address, 'a'));
            mc.next_decoded.text.assign(std::string(max_text, 'b'));
            auto corrupt = [&](auto& f) {
                if (which < cap)
                    f.bytes[which] = 0;
                else
                    f.length = which == cap       ? 0
                               : which == cap + 1 ? cap + 1
                                                  : static_cast<std::size_t>(-1);
            };
            if (sender)
                corrupt(mc.next_decoded.sender);
            else
                corrupt(mc.next_decoded.text);
            mc.next_service = ServiceState::received;
            Network source = Network::meshtastic;
            DecodedMessage d{};
            CHECK(d.sender.assign("unchanged") && d.text.assign("previous"));
            const auto before = mc.uncertainties;
            CHECK(s.service_active(source, d) == ServiceState::fault);
            CHECK(source == Network::meshtastic && d.sender.view() == "unchanged" &&
                  d.text.view() == "previous");
            CHECK(mc.uncertainties == before + 1 && !s.online() && owners == 0);
        }
    }
    mc.next_service = ServiceState::idle;
    {
        MessagingService s(mt, mc);
        Outcome o{};
        CHECK(!s.pump(o));
        CHECK(s.enqueue(Network::meshcore, "", "hi").error == Error::invalid);
        CHECK(s.enqueue(Network::meshcore, "a", std::string(161, 'x')).error == Error::invalid);
        CHECK(s.enqueue(static_cast<Network>(9), "a", "b").error == Error::invalid);
        CHECK(s.enqueue(Network::meshcore, "a", std::string("a\0b", 3)).error == Error::invalid);
        auto a = s.enqueue(Network::meshcore, "a", "first"),
             b = s.enqueue(Network::meshtastic, "b", "second");
        CHECK(a.error == Error::none && b.error == Error::none && a.id != b.id);
        CHECK(s.activate(Network::meshtastic) == Error::none && owners == 1);
        CHECK(s.activate(Network::meshtastic) == Error::none && owners == 1);
        CHECK(s.pump(o) && o.id == b.id && o.delivery == Delivery::submitted);
        CHECK(!s.pump(o) && s.pending() == 1);
        mc.fail_start = true;
        CHECK(s.activate(Network::meshcore) == Error::transport && !s.online() && owners == 0);
        mc.fail_start = false;
        CHECK(s.activate(Network::meshcore) == Error::none && owners == 1);
        mc.fail_send = true;
        CHECK(s.pump(o) && o.id == a.id && o.delivery == Delivery::failed);
        for (std::size_t i = 0; i < queue_capacity; i++)
            CHECK(s.enqueue(Network::meshcore, "a", "m").error == Error::none);
        CHECK(s.enqueue(Network::meshcore, "a", "overflow").error == Error::full);
        CHECK(s.pending() == queue_capacity);
        CHECK(s.pending(Network::meshcore) == queue_capacity);
        CHECK(s.pending(Network::meshtastic) == 0);
        CHECK(!s.cancel(a.id) && !s.cancel(0));
        // Full queue: cancel the second pending item, preserve FIFO and reclaim capacity.
        CHECK(s.cancel(b.id + 2));
        CHECK(!s.cancel(b.id + 2) && s.pending() == queue_capacity - 1);
        auto last = s.enqueue(Network::meshtastic, "a", "replacement");
        CHECK(last.error == Error::none && s.pending(Network::meshtastic) == 1);
        mc.fail_send = false;
        CHECK(s.pump(o) && o.id == b.id + 1);
        CHECK(s.pump(o) && o.id == b.id + 3);
        CHECK(s.cancel(last.id) && s.pending(Network::meshtastic) == 0);
    }
    CHECK(owners == 0);
    {
        MessagingService s(mt, mc);
        Outcome out{};
        auto queued = s.enqueue(Network::meshtastic, "a", "preserve");
        auto other = s.enqueue(Network::meshcore, "b", "preserve too");
        CHECK(s.activate(Network::meshtastic) == Error::none);
        mt.fail_stop = true;
        const auto starts = mc.starts, stops = mt.stops, sends = mt.sends;
        CHECK(s.activate(Network::meshcore) == Error::transport);
        CHECK(!s.online() && s.release_pending() && owners == 1 && mt.running);
        CHECK(mc.starts == starts && mt.stops == stops + 1);
        CHECK(s.activate(Network::meshtastic) == Error::transport);
        CHECK(s.activate(Network::meshcore) == Error::transport);
        CHECK(!s.pump(out) && mt.sends == sends && s.pending() == 2);
        CHECK(mt.stops == stops + 1 && mc.starts == starts);
        CHECK(s.shutdown() == Error::transport && s.release_pending() && owners == 1);
        mt.fail_stop = false;
        CHECK(s.shutdown() == Error::none && !s.release_pending() && !s.online() && owners == 0);
        CHECK(s.shutdown() == Error::none);
        CHECK(s.activate(Network::meshtastic) == Error::none);
        CHECK(s.pump(out) && out.id == queued.id);
        CHECK(s.activate(Network::meshcore) == Error::none);
        CHECK(s.pump(out) && out.id == other.id);
        CHECK(s.shutdown() == Error::none && owners == 0);
    }
    {
        MessagingService s(mt, mc);
        Outcome out{};
        mc.fail_start = true;
        mc.partial_start = true;
        mc.fail_stop = true;
        auto queued = s.enqueue(Network::meshcore, "a", "pending");
        const auto starts = mt.starts;
        CHECK(s.activate(Network::meshcore) == Error::transport);
        CHECK(s.release_pending() && !s.online() && owners == 1 && mc.running);
        CHECK(s.activate(Network::meshtastic) == Error::transport && mt.starts == starts);
        CHECK(!s.pump(out) && s.pending() == 1);
        mc.fail_stop = false;
        CHECK(s.shutdown() == Error::none && !s.release_pending() && owners == 0);
        // Failed start with a partial lease that can be cleaned up immediately.
        CHECK(s.activate(Network::meshcore) == Error::transport && !s.release_pending() &&
              owners == 0);
        mc.fail_start = false;
        mc.partial_start = false;
        CHECK(s.activate(Network::meshcore) == Error::none);
        CHECK(s.pump(out) && out.id == queued.id);
        CHECK(s.shutdown() == Error::none);
    }
    CHECK(owners == 0);
    {
        MessagingService s(mt, mc);
        Outcome out{};
        CHECK(!s.last_attempt());
        auto first = s.enqueue(Network::meshcore, "p", "first");
        auto other = s.enqueue(Network::meshtastic, "p", "other");
        auto second = s.enqueue(Network::meshcore, "p", "second");
        CHECK(s.activate(Network::meshcore) == Error::none);
        for (int i = 0; i < 3; ++i) {
            mc.next_submit = Error::busy;
            CHECK(s.pump_step(out) == PumpState::deferred && out.id == first.id &&
                  out.delivery == Delivery::deferred && out.error == Error::busy);
            CHECK(s.pending() == 3 && mc.last_id == first.id && s.online() &&
                  s.last_attempt()->id == first.id);
        }
        // Busy means not accepted; cancellation is safe and does not submit the next item.
        CHECK(s.cancel(first.id) && s.pending() == 2);
        mc.next_submit = Error::busy;
        CHECK(!s.pump(out) && out.id == second.id && s.pending() == 2);
        mc.next_submit = Error::uncertain;
        mc.fail_stop = true;
        CHECK(s.pump_step(out) == PumpState::completed && out.id == second.id &&
              out.delivery == Delivery::uncertain && out.error == Error::uncertain);
        CHECK(!s.cancel(second.id) && s.pending() == 1 && s.release_pending() && !s.online() &&
              owners == 1);
        const auto sent = mc.sends;
        CHECK(s.pump_step(out) == PumpState::idle && out.id == second.id && mc.sends == sent);
        CHECK(s.activate(Network::meshtastic) == Error::transport);
        mc.fail_stop = false;
        CHECK(s.shutdown() == Error::none && owners == 0);
        CHECK(s.activate(Network::meshtastic) == Error::none && s.pump(out) && out.id == other.id &&
              out.delivery == Delivery::submitted);
        CHECK(s.activate(Network::meshcore) == Error::none && !s.pump(out) && mc.sends == sent);
        // Invalid adapter results are uncertain, not successful or retriable.
        auto invalid = s.enqueue(Network::meshcore, "p", "invalid");
        mc.next_submit = static_cast<Error>(255);
        CHECK(s.pump_step(out) == PumpState::completed && out.id == invalid.id &&
              out.delivery == Delivery::uncertain && out.error == Error::uncertain);
        CHECK(!s.online() && !s.release_pending() && owners == 0 && s.pending() == 0);
        CHECK(s.last_attempt()->id == invalid.id);
        CHECK(s.activate(Network::meshcore) == Error::none);
        auto retriable = s.enqueue(Network::meshcore, "p", "deferred then accepted");
        mc.next_submit = Error::busy;
        CHECK(s.pump_step(out) == PumpState::deferred);
        CHECK(s.pump_step(out) == PumpState::completed && out.id == retriable.id &&
              out.delivery == Delivery::submitted && s.pending() == 0);
    }
    CHECK(owners == 0);
    // Independent synthetic adapters whose authorization really disarms on fault.
    {
        Fake a(Network::meshtastic, owners), b(Network::meshcore, owners);
        a.revoke_on_fault = true;
        b.revoke_on_fault = true;
        MessagingService s(a, b);
        Outcome out{};
        auto old = s.enqueue(Network::meshtastic, "p", "old");
        auto other = s.enqueue(Network::meshcore, "p", "other");
        a.fail_start = true;
        a.partial_start = true;
        a.fail_stop = true;
        CHECK(s.activate(Network::meshtastic) == Error::transport && a.epoch == 0);
        CHECK(a.uncertainties == 2 && s.release_pending() && owners == 1);
        CHECK(s.shutdown() == Error::transport && a.uncertainties == 2);
        a.fail_stop = false;
        a.fail_start = false;
        CHECK(s.shutdown() == Error::none && owners == 0);
        a.epoch = 2;
        CHECK(s.activate(Network::meshtastic) == Error::none);
        CHECK(s.pump_step(out) == PumpState::completed && out.id == old.id &&
              out.delivery == Delivery::failed && a.sends == 0);
        auto stale = s.enqueue(Network::meshtastic, "p", "revoked busy");
        a.revoke_on_admit = true;
        a.next_admit = Error::busy;
        CHECK(s.pump_step(out) == PumpState::completed && out.id == stale.id &&
              out.error == Error::invalid && a.sends == 0);
        a.revoke_on_admit = false;
        a.next_admit = Error::none;
        auto pending = s.enqueue(Network::meshtastic, "p", "failed release");
        a.fail_stop = true;
        CHECK(s.activate(Network::meshcore) == Error::transport && a.epoch == 0 &&
              a.uncertainties == 3);
        CHECK(b.starts == 0 && s.release_pending());
        a.fail_stop = false;
        CHECK(s.shutdown() == Error::none);
        a.epoch = 4;
        CHECK(s.activate(Network::meshtastic) == Error::none);
        CHECK(s.pump_step(out) == PumpState::completed && out.id == pending.id &&
              out.delivery == Delivery::failed && a.sends == 0);
        CHECK(s.activate(Network::meshcore) == Error::none);
        CHECK(s.pump_step(out) == PumpState::completed && out.id == other.id &&
              out.delivery == Delivery::submitted && b.sends == 1);
        // Uncertain admission must never be downgraded by a concurrent epoch change.
        auto uncertain = s.enqueue(Network::meshcore, "p", "uncertain");
        b.revoke_on_admit = true;
        b.next_admit = Error::uncertain;
        CHECK(s.pump_step(out) == PumpState::completed && out.id == uncertain.id &&
              out.delivery == Delivery::uncertain);
        CHECK(b.epoch == 0 && b.uncertainties == 1 && b.sends == 1 && !s.online());
    }
    CHECK(owners == 0);
    std::cout << "Messaging contract checks passed\n";
    return meshable_test::summary("messaging");
}
