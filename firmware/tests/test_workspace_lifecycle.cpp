#include "app/frame.hpp"
#include "app/runtime.hpp"
#include "storage/sd_workspace.hpp"
#include <cstdlib>
#include <iostream>
#include "check.hpp"
using namespace dualmesh;
using namespace meshable;
using namespace pager_app;
using namespace pager_storage;
class Radio final : public IProtocol {
public:
    explicit Radio(Network n) : n_(n) {}
    Network network() const noexcept override { return n_; }
    bool start() noexcept override {
        ++starts;
        return true;
    }
    bool stop() noexcept override { return true; }
    Error submit(const Message&) noexcept override {
        ++submits;
        return Error::none;
    }
    ServiceState service(DecodedMessage& decoded) noexcept override {
        ++services;
        if (!rx) return ServiceState::idle;
        rx = false;
        (void)decoded.sender.assign("peer");
        (void)decoded.text.assign("arrived during review");
        return ServiceState::received;
    }
    unsigned starts{}, submits{}, services{};
    bool rx{};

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
    void service() noexcept override { ++services; }
    unsigned requests{}, services{};
};
class Slots final : public WorkspaceSlots {
public:
    SlotState read(unsigned i, WorkspaceRecord& out) noexcept override {
        if (states[i] == SlotState::ok) out = records[i];
        return states[i];
    }
    bool replace(unsigned i, const WorkspaceRecord& in) noexcept override {
        ++writes;
        if (fail) return false;
        records[i] = in;
        states[i] = SlotState::ok;
        return true;
    }
    void commit_uncertain() noexcept override { ++uncertain; }
    WorkspaceRecord records[2]{};
    SlotState states[2]{SlotState::missing, SlotState::missing};
    unsigned writes{}, uncertain{};
    bool fail{};
};
int main() {
    Radio mt(Network::meshtastic), mc(Network::meshcore);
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
    auto tap = [&](Action a) {
        const auto result = controls.key(1, true, a);
        controls.key(1, false, a);
        return result;
    };
    auto save = [&]() {
        if (!controls.request_workspace_save()) return false;
        const auto request = *controls.workspace_save_request();
        const bool ok = controls.workspace_save_current(request) && disk.save(w);
        return controls.workspace_saved(request, ok) && ok;
    };
    auto frame = [&]() { return make_frame(shell, controls, 0); };
    auto focus = [&](std::size_t n) {
        for (unsigned i = 0; i < 10 && controls.focus_index() != n; ++i)
            controls.rotate(true);
        return controls.focus_index() == n;
    };
    using A = ActionResult;
    CHECK(disk.load(w) == StorageRead::missing);
    controls.workspace_loaded(StorageRead::missing);
    CHECK(!controls.workspace_changes_pending());
    CHECK(w.put_contact(Network::meshcore, "peer", "Core") &&
          w.put_contact(Network::meshtastic, "peer", "Tastic"));
    CHECK(w.save_draft(Network::meshcore, "peer", "saved body"));
    w.set_recording(true);
    CHECK(w.add_history(HistoryKind::received, Network::meshcore, "peer", "Alpha") &&
          w.add_history(HistoryKind::queued, Network::meshcore, "peer", "Beta") &&
          w.add_history(HistoryKind::received, Network::meshtastic, "peer", "Other network"));
    CHECK(controls.workspace_changes_pending() && save() && !controls.workspace_changes_pending() &&
          slots.writes == 1);
    const auto revision = w.revision();
    CHECK(w.put_contact(Network::meshcore, "peer", "Core") &&
          w.save_draft(Network::meshcore, "peer", "saved body"));
    w.set_recording(true);
    CHECK(w.matches_revision(revision));
    CHECK(!w.remove_contact(Network::meshcore, "absent") && w.matches_revision(revision));
    // Saving over a different draft requires a separate Cancel-first review.
    CHECK(shell.compose(Network::meshtastic) && shell.set_destination("new") &&
          shell.set_text("new draft"));
    CHECK(tap(Action::save_draft) == A::accepted &&
          shell.status().screen == Screen::draft_replace && frame().focused[8]);
    CHECK(tap(Action::confirm) == A::rejected && !controls.workspace_save_requested() &&
          w.draft()->body.view() == "saved body");
    CHECK(tap(Action::select) == A::accepted && shell.status().screen == Screen::compose &&
          shell.text() == "new draft" && w.draft()->body.view() == "saved body");
    CHECK(tap(Action::save_draft) == A::accepted && controls.rotate(true) == A::accepted);
    controls.sleep();
    CHECK(shell.status().screen == Screen::compose && tap(Action::confirm) == A::consumed &&
          w.draft()->body.view() == "saved body");
    CHECK(tap(Action::save_draft) == A::accepted && controls.rotate(true) == A::accepted);
    CHECK(w.put_contact(Network::meshtastic, "peer", "Other") && !shell.draft_replace_current() &&
          tap(Action::confirm) == A::rejected && tap(Action::back) == A::accepted);
    CHECK(tap(Action::save_draft) == A::accepted && controls.rotate(true) == A::accepted &&
          tap(Action::confirm) == A::accepted);
    CHECK(shell.status().screen == Screen::compose && shell.text() == "new draft" &&
          w.draft()->body.view() == "new draft" && controls.workspace_save_requested() &&
          messages.pending() == 0);
    CHECK(controls.workspace_saved(*controls.workspace_save_request(), false));
    CHECK(controls.workspace_changes_pending() && w.draft()->body.view() == "new draft");
    CHECK(tap(Action::discard) == A::accepted && controls.rotate(true) == A::accepted &&
          tap(Action::confirm) == A::accepted);
    // Scope is exact network + peer; new reply is blank, never a replay.
    CHECK(shell.open(Screen::history) && shell.type('A') && shell.history_matches_count() == 3);
    CHECK(tap(Action::confirm) == A::accepted && shell.history_scope() &&
          shell.history_scope_network() == Network::meshcore &&
          shell.history_scope_peer() == "peer" && shell.history_matches_count() == 2);
    CHECK(tap(Action::select) == A::accepted && shell.draft_network() == Network::meshcore &&
          shell.destination() == "peer" && shell.text().empty() && shell.field() == Field::body &&
          messages.pending() == 0);
    CHECK(tap(Action::discard) == A::accepted && controls.rotate(true) == A::accepted &&
          tap(Action::confirm) == A::accepted && shell.open(Screen::history) &&
          controls.rotate(true) == A::accepted);
    CHECK(shell.read_history()->kind == HistoryKind::queued && tap(Action::select) == A::rejected);
    CHECK(tap(Action::confirm) == A::accepted && tap(Action::back) == A::accepted &&
          !shell.history_scope() && shell.read_history()->kind == HistoryKind::queued);
    // Draft and recorder metadata changes cannot redirect an existing row.
    const auto hr = w.history_revision();
    w.set_recording(!w.recording());
    CHECK(w.save_draft(Network::meshcore, "peer", "changed draft") && w.matches_history(hr) &&
          shell.read_history()->kind == HistoryKind::queued);
    w.set_recording(!w.recording());
    CHECK(tap(Action::confirm) == A::accepted);
    Workspace equal_history = w;
    w = equal_history;
    CHECK(tap(Action::back) == A::accepted && !shell.history_scope() && !shell.read_history() &&
          tap(Action::select) == A::rejected);
    CHECK(controls.rotate(true) == A::accepted && shell.read_history());
    CHECK(w.append_history(HistoryKind::received, Network::meshcore, "extra", "fresh"));
    CHECK(!shell.read_history() && tap(Action::select) == A::rejected &&
          controls.rotate(true) == A::accepted && shell.read_history());
    // Safe default, explicit focus change, exact network-qualified removal.
    CHECK(shell.open(Screen::contacts) && focus(0) && tap(Action::dismiss) == A::accepted &&
          shell.status().screen == Screen::workspace_remove);
    CHECK(frame().focused[8] && !frame().focused[9] && tap(Action::confirm) == A::rejected &&
          w.contact_size() == 2);
    CHECK(tap(Action::select) == A::accepted && w.contact_size() == 2 &&
          shell.status().screen == Screen::contacts);
    CHECK(tap(Action::dismiss) == A::accepted && controls.rotate(true) == A::accepted &&
          tap(Action::confirm) == A::accepted);
    CHECK(w.contact_size() == 1 && w.contact(0)->network == Network::meshtastic &&
          controls.contact_changes_pending() && controls.workspace_changes_pending());
    Workspace restart;
    SdWorkspace reader(slots);
    CHECK(reader.load(restart) == StorageRead::ok && restart.contact_size() == 2 &&
          restart.draft());
    CHECK(tap(Action::dismiss) == A::accepted && controls.rotate(true) == A::accepted);
    CHECK(w.put_contact(Network::meshtastic, "peer", "renamed") && !shell.remove_current() &&
          tap(Action::confirm) == A::rejected && w.contact_size() == 1 &&
          tap(Action::back) == A::accepted);
    CHECK(shell.open(Screen::history) && tap(Action::dismiss) == A::accepted &&
          controls.rotate(true) == A::accepted);
    CHECK(messages.activate(Network::meshcore) == Error::none);
    mc.rx = true;
    const auto tick = runtime.tick(0);
    CHECK(tick.protocol == ServiceState::received &&
          tick.receive_archive == ArchiveResult::retained && alert.requests == 1 &&
          alert.services == 1 && inbox.pending() == 1);
    CHECK(!shell.remove_current() && tap(Action::confirm) == A::rejected && w.history_size() == 5 &&
          tap(Action::back) == A::accepted);
    CHECK(tap(Action::dismiss) == A::accepted && controls.rotate(true) == A::accepted);
    controls.sleep();
    CHECK(shell.status().screen == Screen::history && tap(Action::confirm) == A::consumed &&
          w.history_size() == 5);
    CHECK(tap(Action::dismiss) == A::accepted && controls.rotate(true) == A::accepted);
    controls.input_fault();
    CHECK(shell.status().screen == Screen::history && tap(Action::confirm) == A::consumed &&
          controls.recover_input(true) && w.history_size() == 5);
    CHECK(tap(Action::dismiss) == A::accepted && controls.rotate(true) == A::accepted);
    controls.observe_media({MediaKind::supported, 1});
    CHECK(shell.status().screen == Screen::history && w.history_size() == 5);
    CHECK(tap(Action::dismiss) == A::accepted && controls.rotate(true) == A::accepted);
    const Workspace equal = w;
    w = equal;
    CHECK(!shell.remove_current() && tap(Action::confirm) == A::rejected &&
          tap(Action::back) == A::accepted);
    CHECK(tap(Action::dismiss) == A::accepted && shell.remove_count() == 5 &&
          controls.rotate(true) == A::accepted && tap(Action::select) == A::accepted);
    CHECK(w.history_size() == 0 && w.contact_size() == 1 && w.draft() && inbox.pending() == 1 &&
          w.recording());
    CHECK(shell.open(Screen::workspace) && focus(2) && tap(Action::dismiss) == A::accepted &&
          controls.rotate(true) == A::accepted && tap(Action::confirm) == A::accepted &&
          !w.draft());
    CHECK(controls.request_workspace_save());
    const auto stale = *controls.workspace_save_request();
    CHECK(!controls.request_workspace_save());
    const auto writes = slots.writes;
    w.set_recording(false);
    CHECK(!controls.workspace_save_current(stale) && slots.writes == writes &&
          controls.workspace_saved(stale, false) && controls.workspace_changes_pending());
    CHECK(controls.request_workspace_save());
    const auto dispatched = *controls.workspace_save_request();
    CHECK(controls.workspace_save_current(dispatched) && disk.save(w));
    w.set_recording(true);
    CHECK(controls.workspace_saved(dispatched, true) && controls.workspace_changes_pending());
    w.set_recording(false);
    CHECK(save() && !controls.workspace_changes_pending() && !controls.contact_changes_pending());
    Workspace final;
    SdWorkspace final_disk(slots);
    CHECK(final_disk.load(final) == StorageRead::ok && final.history_size() == 0 &&
          final.contact_size() == 1 && !final.draft() && !final.recording());
    CHECK(final.contact(0)->label.view() == "renamed" && messages.pending() == 0 &&
          mt.starts == 0 && mc.starts == 1 && mt.submits == 0 && mc.submits == 0);
    CHECK(w.save_draft(Network::meshtastic, "peer", "retained"));
    slots.fail = true;
    CHECK(!save() && controls.workspace_changes_pending() && w.draft()->body.view() == "retained" &&
          slots.uncertain == 1);
    CHECK(controls.request_workspace_save());
    const auto canceled = *controls.workspace_save_request();
    controls.observe_media({MediaKind::absent, 0});
    CHECK(!controls.workspace_saved(canceled, true) &&
          controls.workspace_status() == WorkspaceStatus::unavailable &&
          controls.workspace_changes_pending());
    CHECK(controls.request_workspace_save());
    const auto newer = *controls.workspace_save_request();
    CHECK(newer.id != canceled.id && !controls.workspace_saved(canceled, true) &&
          controls.workspace_save_current(newer));
    CHECK(controls.workspace_saved(newer, false) && controls.workspace_changes_pending());
    auto& raw = const_cast<SavedDraft&>(*w.draft());
    raw.body.length = dualmesh::max_text + 1;
    CHECK(!shell.reopen_saved_draft() && !shell.draft_network());
    std::cout << "Workspace lifecycle, stale review, RX continuity, explicit persistence and no "
                 "replay passed\n";
    return meshable_test::summary("workspace_lifecycle");
}
