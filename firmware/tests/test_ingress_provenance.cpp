#include "app/runtime.hpp"
#include "app/frame.hpp"
#include "storage/sd_workspace.hpp"
#include <iostream>
#include <cstdlib>
#include "check.hpp"
using namespace dualmesh;
using namespace meshable;
using namespace pager_app;
using namespace pager_storage;
class Radio final : public IProtocol {
public:
    explicit Radio(Network n) : n_(n) {}
    Network network() const noexcept override { return n_; }
    bool start() noexcept override { return true; }
    bool stop() noexcept override {
        ++stops;
        return true;
    }
    Error submit(const Message&) noexcept override {
        ++submits;
        return Error::none;
    }
    ServiceState service(DecodedMessage& out) noexcept override {
        if (!rx) return ServiceState::idle;
        out = *rx;
        rx.reset();
        return ServiceState::received;
    }
    void tx_uncertain() noexcept override { ++faults; }
    std::optional<DecodedMessage> rx{};
    unsigned stops{}, submits{}, faults{};

private:
    Network n_;
};
class Power final : public pager_power::RegisterIo, public pager_gauge::WordReader {
public:
    bool read(std::uint8_t, std::uint8_t&) noexcept override { return false; }
    bool write(std::uint8_t, std::uint8_t) noexcept override { return false; }
    bool read(std::uint8_t, std::uint8_t&, std::uint8_t&) noexcept override { return false; }
};
class Alert final : public MessageAlert {
public:
    bool request(Network) noexcept override {
        ++requests;
        return true;
    }
    void set_muted(bool) noexcept override {}
    void service() noexcept override {}
    unsigned requests{};
};
class Slots final : public WorkspaceSlots {
public:
    SlotState read(unsigned i, WorkspaceRecord& out) noexcept override {
        if (states[i] == SlotState::ok) out = records[i];
        return states[i];
    }
    bool replace(unsigned i, const WorkspaceRecord& in) noexcept override {
        records[i] = in;
        states[i] = SlotState::ok;
        return true;
    }
    WorkspaceRecord records[2]{};
    SlotState states[2]{SlotState::missing, SlotState::missing};
};
static bool visible(const Frame& frame, std::string_view s) {
    for (const auto& row : frame.lines)
        if (std::string_view(row.data()).find(s) != std::string_view::npos) return true;
    return false;
}
int main() {
    using O = IngressOrigin;
    using K = HistoryKind;
    using N = Network;
    // Exhaustive enum vocabulary, network and exact-label combinations.
    const std::string_view labels[] = {
        "peer",           pki_fixture_label,         group_fixture_label,
        "PKI-test:other", "public-mc-fixture other", ""};
    unsigned cases = 0;
    for (unsigned o = 0; o < 256; ++o)
        for (unsigned n = 0; n < 4; ++n)
            for (auto label : labels) {
                const bool expected = (o == 0 && n < 2 && (label == "peer" || label.empty())) ||
                                      (o == 1 && n == 0 && label == pki_fixture_label) ||
                                      (o == 2 && n == 1 && label == group_fixture_label);
                CHECK(valid_ingress_origin(static_cast<N>(n), label, static_cast<O>(o)) ==
                      expected);
                ++cases;
                Inbox fresh;
                const auto err = fresh.receive(static_cast<N>(n), label, "body", static_cast<O>(o));
                CHECK((err == Error::none) == (expected && !label.empty()));
                CHECK(fresh.pending() == (expected && !label.empty() ? 1u : 0u));
            }
    CHECK(cases == 6144);
    Radio mt(N::meshtastic), mc(N::meshcore);
    MessagingService messages(mt, mc);
    Inbox inbox;
    Power power;
    Alert alert;
    pager_monitor::Monitor monitor(power, power);
    Workspace w;
    Slots slots;
    SdWorkspace disk(slots);
    Shell shell(messages, inbox, monitor, &w);
    Controller controls(shell);
    Runtime runtime(shell, controls, messages, inbox, alert);
    CHECK(disk.load(w) == StorageRead::missing);
    controls.workspace_loaded(StorageRead::missing);
    w.set_recording(true);
    // Legacy stored labels survive as untyped and cannot be upgraded to a claim.
    CHECK(w.append_history(K::received, N::meshcore, group_fixture_label, "legacy"));
    CHECK(w.append_history(K::received, N::meshtastic, "peer", "old ordinary"));
    CHECK(disk.save(w) && slots.records[0][3] == 1);
    auto inject = [&](Radio& radio, O origin, std::string_view label) {
        DecodedMessage d{};
        if (!d.sender.assign(label) || !d.text.assign("typed public fixture")) return false;
        d.origin = origin;
        radio.rx = d;
        return true;
    };
    CHECK(messages.activate(N::meshcore) == Error::none &&
          inject(mc, O::public_group_fixture, group_fixture_label));
    controls.sleep();
    auto tick = runtime.tick(0);
    CHECK(tick.protocol == ServiceState::received && tick.receive_error == Error::none &&
          tick.receive_archive == ArchiveResult::retained && alert.requests == 1 &&
          !controls.awake());
    IncomingMessage entry{};
    CHECK(inbox.peek(entry) && entry.origin == O::public_group_fixture &&
          w.history(2)->kind == K::public_group);
    CHECK(messages.activate(N::meshtastic) == Error::none &&
          inject(mt, O::public_pki_fixture, pki_fixture_label));
    tick = runtime.tick(1);
    CHECK(tick.protocol == ServiceState::received && tick.receive_error == Error::none &&
          w.history(3)->kind == K::public_pki && alert.requests == 2);
    CHECK(runtime.receive(N::meshcore, group_fixture_label, "spoof").error == Error::invalid &&
          alert.requests == 2 && w.history_size() == 4 && inbox.pending() == 2);
    CHECK(messages.enqueue(N::meshcore, group_fixture_label, "never").error == Error::invalid &&
          messages.enqueue(N::meshtastic, pki_fixture_label, "never").error == Error::invalid &&
          messages.pending() == 0);
    // UI provenance survives the common runtime; fixture replies never become drafts.
    controls.key(1, true, Action::select);
    controls.key(1, false, Action::select);
    CHECK(shell.open(Screen::inbox) && shell.read(entry) &&
          entry.origin == O::public_group_fixture && !shell.reply_inbox() &&
          !shell.draft_network());
    CHECK(visible(make_frame(shell, controls, 1), "Public group") &&
          visible(make_frame(shell, controls, 1), "No reply"));
    CHECK(shell.browse_inbox(true) && shell.read(entry) && entry.origin == O::public_pki_fixture &&
          !shell.reply_inbox());
    CHECK(visible(make_frame(shell, controls, 1), "Public PKI test"));
    CHECK(shell.open(Screen::history) && shell.read_history()->kind == K::received &&
          !shell.reply_history());
    CHECK(shell.enter_history_scope() && shell.history_matches_count() == 1 &&
          shell.leave_history_scope());
    CHECK(shell.browse_history(true) && shell.reply_history() && shell.destination() == "peer" &&
          shell.text().empty());
    shell.discard();
    CHECK(shell.open(Screen::history) && shell.browse_history(true) && shell.browse_history(true) &&
          shell.read_history()->kind == K::public_group);
    CHECK(!shell.reply_history() && shell.enter_history_scope() &&
          shell.history_matches_count() == 1);
    CHECK(disk.save(w) && slots.records[1][3] == 2 && slots.records[0][3] == 1);
    Workspace loaded;
    SdWorkspace restart(slots);
    CHECK(restart.load(loaded) == StorageRead::ok && loaded.history(2)->kind == K::public_group &&
          loaded.history(3)->kind == K::public_pki);
    WorkspaceRecord record{}, canonical{};
    CHECK(encode_workspace(loaded, 2, record) && record == slots.records[1] &&
          decode_workspace(record, loaded) && encode_workspace(loaded, 2, canonical) &&
          record == canonical);
    // CRC-valid malformed format/version and origin/network combinations reject.
    for (auto version : {0u, 1u, 3u, 255u}) {
        auto bad = record;
        bad[3] = static_cast<std::uint8_t>(version);
        workspace_put_word(bad, bad.size() - 4, workspace_crc(bad));
        CHECK(!decode_workspace(bad, loaded));
    }
    auto wrong_network = record;
    wrong_network[16 + 2 * history_wire + 1] = 0;
    workspace_put_word(wrong_network, wrong_network.size() - 4, workspace_crc(wrong_network));
    CHECK(!decode_workspace(wrong_network, loaded));
    auto unsupported = slots.records[0];
    unsupported[3] = 2;
    workspace_put_word(unsupported, unsupported.size() - 4, workspace_crc(unsupported));
    CHECK(!decode_workspace(unsupported, loaded));
    // A malformed adapter provenance is a fault, not a publication or alert.
    CHECK(inject(mt, O::public_group_fixture, group_fixture_label));
    tick = runtime.tick(2);
    CHECK(tick.protocol == ServiceState::fault && !messages.online() && mt.faults > 0 &&
          alert.requests == 2 && w.history_size() == 4 && inbox.pending() == 2);
    CHECK(!w.append_history(K::public_pki, N::meshcore, pki_fixture_label, "invalid"));
    CHECK(shell.compose(N::meshcore) && shell.set_destination(group_fixture_label) &&
          shell.set_text("never"));
    CHECK(!shell.review() && shell.status().screen == Screen::compose && shell.text() == "never" &&
          visible(make_frame(shell, controls, 2), "Diagnostic label"));
    shell.discard();
    // Full inbox still preserves typed opt-in archive and independent alert.
    for (unsigned i = 0; i < 14; ++i)
        CHECK(inbox.receive(N::meshcore, "ordinary", "body") == Error::none);
    auto overflow =
        runtime.receive(N::meshcore, group_fixture_label, "overflow", O::public_group_fixture);
    CHECK(overflow.error == Error::full && overflow.archive == ArchiveResult::retained &&
          alert.requests == 3 && w.history(4)->kind == K::public_group);
    CHECK(runtime.receive(N::meshcore, group_fixture_label, "bad", static_cast<O>(255)).error ==
              Error::invalid &&
          alert.requests == 3 && w.history_size() == 5);
    std::cout
        << "Ingress provenance: " << cases
        << " combinations, v1/v2 journal, screen-off RX, reply isolation, fault boundary passed\n";
    return meshable_test::summary("ingress_provenance");
}
