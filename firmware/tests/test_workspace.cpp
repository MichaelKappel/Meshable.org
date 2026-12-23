#include "workspace_reference.hpp"
#include "arduino_stub/MediaAccessStub.hpp"
#include "../boards/lilygo/tlora-pager-lr1121/storage/arduino_sd.hpp"
#include "../boards/lilygo/tlora-pager-lr1121/app/shell.hpp"
#include "../boards/lilygo/tlora-pager-lr1121/app/frame.hpp"
#include <cstdlib>
#include <iostream>
#include "check.hpp"
using namespace meshable::pager_app;
using namespace meshable::pager_storage;
using namespace dualmesh;
class Slots final : public WorkspaceSlots {
public:
    WorkspaceRecord data[2]{};
    SlotState state[2]{SlotState::missing, SlotState::missing};
    unsigned writes{}, uncertainties{};
    bool busy{}, torn{}, lose_peer{}, change_peer{}, unknown_peer{};
    bool begin() noexcept override { return !busy; }
    void commit_uncertain() noexcept override { ++uncertainties; }
    SlotState read(unsigned i, WorkspaceRecord& out) noexcept override {
        if (state[i] == SlotState::ok) out = data[i];
        return state[i];
    }
    bool replace(unsigned i, const WorkspaceRecord& r) noexcept override {
        ++writes;
        data[i] = r;
        state[i] = SlotState::ok;
        if (lose_peer) state[1 - i] = SlotState::missing;
        if (unknown_peer) state[1 - i] = static_cast<SlotState>(99);
        if (change_peer) {
            data[1 - i][4] ^= 1;
            workspace_put_word(data[1 - i], workspace_size - 4, workspace_crc(data[1 - i]));
        }
        if (torn) {
            data[i][0] ^= 1;
            return false;
        }
        return true;
    }
};
class Adapter final : public IProtocol {
public:
    // Explicit synthetic admission: this adapter cannot emit RF.
    std::uint32_t tx_epoch() const noexcept override { return 1; }
    Error admit_tx(const Message&) noexcept override { return Error::none; }

    Network n_;

public:
    explicit Adapter(Network n) : n_(n) {}
    Network network() const noexcept override { return n_; }
    bool start() noexcept override { return true; }
    bool stop() noexcept override { return true; }
    Error submit(const Message&) noexcept override { return Error::none; }
    ServiceState service(DecodedMessage&) noexcept override { return ServiceState::idle; }
};
class Power final : public meshable::pager_power::RegisterIo,
                    public meshable::pager_gauge::WordReader {
public:
    bool read(std::uint8_t, std::uint8_t&) noexcept override { return false; }
    bool write(std::uint8_t, std::uint8_t) noexcept override { return false; }
    bool read(std::uint8_t, std::uint8_t&, std::uint8_t&) noexcept override { return false; }
};
int main() {
    // Unknown port states are uncertainty, not evidence of an invalid record.
    {
        Slots unknown;
        SdWorkspace journal(unknown);
        Workspace live, first, second;
        CHECK(first.save_draft(Network::meshcore, "peer", "first") &&
              second.save_draft(Network::meshcore, "peer", "second"));
        CHECK(journal.load(live) == StorageRead::missing && journal.save(first) &&
              journal.save(second));
        for (unsigned slot = 0; slot < 2; ++slot) {
            for (int raw : {-1, 4, 99, 2147483647}) {
                CHECK(live.save_draft(Network::meshcore, "peer", "sentinel"));
                unknown.state[slot] = static_cast<SlotState>(raw);
                CHECK(journal.load(live) == StorageRead::unavailable &&
                      live.draft()->body.view() == "sentinel");
                CHECK(!journal.save(second) && unknown.writes == 2 && unknown.uncertainties == 0);
                unknown.state[slot] = SlotState::ok;
                CHECK(!journal.save(second) && unknown.writes == 2);
                CHECK(journal.load(live) == StorageRead::ok && journal.save(second) &&
                      unknown.writes == 2);
            }
        }
        // An unknown peer after dispatch makes the commit uncertain.
        unknown.unknown_peer = true;
        CHECK(!journal.save(first) && unknown.writes == 3 && unknown.uncertainties == 1);
        CHECK(!journal.save(first) && unknown.writes == 3);
    }
    // Direct helper boundaries: malformed cursors, width, length, embedded NUL,
    // dirty tails and overlapping source. Failure must preserve field and cursor.
    {
        WorkspaceRecord bytes{};
        bytes.fill(0x5a);
        const auto original = bytes;
        std::string_view out = "sentinel";
        constexpr auto end = workspace_size - 4;
        for (const auto offset : {end, end + 1, workspace_size, SIZE_MAX}) {
            auto pos = offset;
            CHECK(!field_write(bytes, pos, 0, ""));
            CHECK(pos == offset && bytes == original);
            CHECK(!field_read(bytes, pos, 0, out));
            CHECK(pos == offset && out == "sentinel");
            CHECK(!zero_range(bytes, pos, 1));
        }
        for (const auto width : {std::size_t(256), SIZE_MAX}) {
            std::size_t pos = 0;
            CHECK(!field_write(bytes, pos, width, "x") && pos == 0 && bytes == original);
            CHECK(!field_read(bytes, pos, width, out) && pos == 0 && out == "sentinel");
        }
        std::size_t pos = end - 3;
        CHECK(!field_write(bytes, pos, 3, "abc") && pos == end - 3 && bytes == original);
        CHECK(!field_read(bytes, pos, 3, out) && pos == end - 3 && out == "sentinel");
        CHECK(!field_write(bytes, pos, 2, "abc") && pos == end - 3 && bytes == original);
        CHECK(!field_write(bytes, pos, 2, std::string_view("a\0", 2)) && pos == end - 3 &&
              bytes == original);
        CHECK(field_write(bytes, pos, 2, "a") && pos == end && bytes[end - 3] == 1 &&
              bytes[end - 2] == 'a' && bytes[end - 1] == 0 && bytes[end] == 0x5a);
        pos = end - 3;
        CHECK(field_read(bytes, pos, 2, out) && pos == end && out == "a");
        bytes[end - 1] = 1;
        pos = end - 3;
        out = "sentinel";
        CHECK(!field_read(bytes, pos, 2, out) && pos == end - 3 && out == "sentinel");
        bytes[end - 3] = 3;
        CHECK(!field_read(bytes, pos, 2, out) && pos == end - 3 && out == "sentinel");
        bytes[end - 3] = 1;
        bytes[end - 2] = 0;
        CHECK(!field_read(bytes, pos, 2, out) && pos == end - 3 && out == "sentinel");
        pos = 0;
        CHECK(field_write(bytes, pos, 4,
                          std::string_view(reinterpret_cast<const char*>(bytes.data()), 3)) &&
              pos == 5);
        CHECK(bytes[0] == 3 && bytes[1] == 0x5a && bytes[2] == 0x5a && bytes[3] == 0x5a &&
              bytes[4] == 0);
        pos = end - 1;
        CHECK(field_write(bytes, pos, 0, "") && pos == end);
        pos = end - 1;
        CHECK(field_read(bytes, pos, 0, out) && out.empty() && pos == end);
        CHECK(zero_range(bytes, end, 0) && !zero_range(bytes, end, 1) &&
              !zero_range(bytes, 0, SIZE_MAX));
        Workspace empty;
        const auto snapshot = bytes;
        CHECK(!encode_workspace(empty, 0, bytes) && bytes == snapshot);
    }

    // Fault-inject raw metadata into mutable synthetic live objects. Neither
    // initial save nor the existing-record/no-op path may dispatch a write.
    {
        Slots guarded;
        SdWorkspace journal(guarded);
        Workspace live, loaded;
        CHECK(journal.load(loaded) == StorageRead::missing);
        CHECK(live.save_draft(Network::meshcore, "peer", "body"));
        auto& draft = const_cast<SavedDraft&>(*live.draft());
        draft.peer.length = SIZE_MAX;
        CHECK(!journal.save(live) && guarded.writes == 0 && guarded.uncertainties == 0);
        CHECK(live.save_draft(Network::meshcore, "peer", "body"));
        CHECK(journal.load(loaded) == StorageRead::missing && journal.save(live) &&
              guarded.writes == 1);
        auto& bad = const_cast<SavedDraft&>(*live.draft());
        bad.body.length = SIZE_MAX;
        CHECK(!journal.save(live) && guarded.writes == 1 && guarded.uncertainties == 0);
        CHECK(live.save_draft(Network::meshcore, "peer", "body"));
        CHECK(!journal.save(live) && guarded.writes == 1);
        CHECK(journal.load(loaded) == StorageRead::ok && journal.save(live) && guarded.writes == 1);
        CHECK(live.put_contact(Network::meshcore, "peer", "label"));
        const_cast<Contact*>(live.contact(0))->label.length = 0;
        CHECK(!journal.save(live) && guarded.writes == 1 && guarded.uncertainties == 0);
    }
    // Semantic parity: reject live values the decoder would reject before
    // touching either slot, not merely after a replacement has been attempted.
    {
        Slots guarded;
        SdWorkspace journal(guarded);
        Workspace live, loaded;
        WorkspaceRecord record{};
        CHECK(live.append_history(HistoryKind::received, Network::meshcore, "peer", "body"));
        CHECK(live.put_contact(Network::meshcore, "peer", "label"));
        CHECK(live.put_contact(Network::meshtastic, "peer", "other"));
        CHECK(live.save_draft(Network::meshcore, "", "partial"));
        CHECK(journal.load(loaded) == StorageRead::missing && journal.save(live));
        auto original = live;
        for (unsigned which = 0; which < 8; ++which) {
            live = original;
            auto& history = *const_cast<HistoryEntry*>(live.history(0));
            auto& contact = *const_cast<Contact*>(live.contact(0));
            auto& draft = const_cast<SavedDraft&>(*live.draft());
            switch (which) {
                case 0:
                    history.kind = static_cast<HistoryKind>(255);
                    break;
                case 1:
                    history.network = static_cast<Network>(255);
                    break;
                case 2:
                    contact.network = static_cast<Network>(255);
                    break;
                case 3:
                    CHECK(contact.peer.assign("bad\npeer"));
                    break;
                case 4:
                    CHECK(contact.label.assign("bad\nlabel"));
                    break;
                case 5:
                    draft.network = static_cast<Network>(255);
                    break;
                case 6:
                    CHECK(draft.body.assign("bad\nbody"));
                    break;
                case 7:
                    const_cast<Contact*>(live.contact(1))->network = Network::meshcore;
                    break;
            }
            CHECK(journal.load(loaded) == StorageRead::ok);
            const auto before0 = guarded.data[0], before1 = guarded.data[1];
            CHECK(!encode_workspace(live, 2, record));
            CHECK(!journal.save(live) && guarded.writes == 1 && guarded.uncertainties == 0);
            CHECK(guarded.data[0] == before0 && guarded.data[1] == before1);
            CHECK(!journal.save(original));
        }
        live = original;
        CHECK(live.append_history(HistoryKind::received, Network::meshcore, "peer", "line\nbody"));
        CHECK(encode_workspace(live, 2, record) && decode_workspace(record, loaded));
        CHECK(loaded.history(1)->body.view() == "line\nbody");
        CHECK(journal.load(loaded) == StorageRead::ok && journal.save(live) && guarded.writes == 2);
    }
    Workspace w, restored, scratch;
    CHECK(w.add_history(HistoryKind::received, Network::meshcore, "p", "not archived") &&
          w.history_size() == 0);
    w.set_recording(true);
    CHECK(w.add_history(HistoryKind::received, Network::meshcore, "p", "hello"));
    CHECK(w.add_history(HistoryKind::queued, Network::meshtastic, "p", "not delivered"));
    CHECK(w.put_contact(Network::meshcore, "p", "M Core") &&
          w.put_contact(Network::meshtastic, "p", "M T") && w.contact_size() == 2);
    CHECK(w.put_contact(Network::meshcore, "p", "Renamed") && w.contact_size() == 2);
    CHECK(!w.put_contact(Network::meshcore, "p", "bad\nlabel"));
    CHECK(w.save_draft(Network::meshcore, "p", "draft"));
    CHECK(!w.save_draft(Network::meshcore, "p", "\x1b"));
    WorkspaceRecord r{};
    CHECK(encode_workspace(w, 1, r));
    CHECK(decode_workspace(r, scratch) && scratch.history_size() == 2 &&
          scratch.contact_size() == 2 && scratch.draft()->body.view() == "draft");
    // Mutate each byte once (CRC); separately create valid-CRC malformed records.
    for (std::size_t i = 0; i < r.size(); ++i) {
        auto bad = r;
        bad[i] ^= 1;
        CHECK(!decode_workspace(bad, scratch));
    }
    for (std::size_t i : {3u, 4u, 5u, 6u, 7u, 12u, 16u, 17u, 18u, 20u}) {
        auto bad = r;
        bad[i] = 255;
        workspace_put_word(bad, bad.size() - 4, workspace_crc(bad));
        CHECK(!decode_workspace(bad, scratch));
    }
    // Canonical validation and materialization agree on every repaired payload
    // mutation. Invalid records must leave the decoded scratch byte-equivalent
    // and leave its RAM revision unchanged, including late contact/draft faults.
    WorkspaceRecord preserved{};
    CHECK(encode_workspace(w, 1, preserved));
    for (std::size_t i = 0; i < r.size() - 4; ++i) {
        auto bad = r;
        bad[i] ^= 1;
        workspace_put_word(bad, bad.size() - 4, workspace_crc(bad));
        CHECK(decode_workspace(r, scratch));
        const auto revision = scratch.revision();
        Workspace predecessor;
        const bool expected = decode_predecessor(bad, predecessor);
        const bool validated = validate_record(bad);
        const bool decoded = decode_workspace(bad, scratch);
        CHECK(validated == decoded && decoded == expected);
        WorkspaceRecord roundtrip{};
        CHECK(encode_workspace(scratch, decoded ? workspace_word(bad, 8) : 1, roundtrip));
        if (decoded) {
            CHECK(roundtrip == bad);
        } else {
            CHECK(roundtrip == preserved && scratch.matches_revision(revision));
        }
    }
    // Equal addresses on different networks are legal; duplicates on the same
    // network are not, even when the label differs and the CRC is valid.
    auto duplicate = r;
    duplicate[16 + history_capacity * history_wire + contact_wire] =
        static_cast<std::uint8_t>(Network::meshcore);
    workspace_put_word(duplicate, duplicate.size() - 4, workspace_crc(duplicate));
    CHECK(!validate_record(duplicate));
    Slots slots;
    SdWorkspace disk(slots);
    CHECK(disk.load(restored) == StorageRead::missing);
    CHECK(disk.save(w) && slots.writes == 1);
    CHECK(disk.save(w) && slots.writes == 1);
    CHECK(disk.load(restored) == StorageRead::ok &&
          restored.history(1)->kind == HistoryKind::queued && restored.recording());
    slots.busy = true;
    CHECK(!disk.save(w));
    slots.busy = false;
    CHECK(!disk.save(w) && slots.writes == 1);
    CHECK(disk.load(restored) == StorageRead::ok && disk.save(w) && slots.writes == 1);
    CHECK(w.save_draft(Network::meshtastic, "", "partial"));
    CHECK(disk.save(w) && slots.writes == 2);
    CHECK(disk.load(restored) == StorageRead::ok && restored.draft()->peer.view().empty());
    slots.torn = true;
    w.clear_draft();
    CHECK(!disk.save(w));
    slots.torn = false;
    CHECK(disk.load(restored) == StorageRead::recovered &&
          restored.draft()->body.view() == "partial" && !restored.recording());
    auto writes = slots.writes;
    CHECK(!disk.save(w) && slots.writes == writes);
    slots.state[0] = SlotState::unavailable;
    CHECK(disk.load(restored) == StorageRead::unavailable &&
          restored.draft()->body.view() == "partial");
    slots.state[0] = SlotState::ok;
    CHECK(encode_workspace(w, 2, slots.data[0]));
    CHECK(disk.load(restored) == StorageRead::invalid);
    CHECK(!disk.save(w));
    CHECK(encode_workspace(w, UINT32_MAX, slots.data[0]));
    CHECK(disk.load(restored) == StorageRead::ok);
    CHECK(!disk.save(scratch));
    Slots swap;
    SdWorkspace swapped(swap);
    CHECK(swapped.load(restored) == StorageRead::missing);
    CHECK(encode_workspace(w, 5, swap.data[0]));
    swap.state[0] = SlotState::ok;
    CHECK(!swapped.save(w) && swap.writes == 0);
    CHECK(swapped.load(restored) == StorageRead::ok && swapped.save(w) && swap.writes == 0);
    {
        Workspace test_restore;
        // Equal-generation CRC32 collision between distinct canonical workspace records.
        Workspace first, second;
        CHECK(first.save_draft(Network::meshcore, "peer", "0DwN8b1hAdnK"));
        CHECK(second.save_draft(Network::meshcore, "peer", "NoY91fwN4XuG"));
        WorkspaceRecord one{}, two{};
        CHECK(encode_workspace(first, 7, one));
        CHECK(encode_workspace(second, 7, two));
        CHECK(one != two && workspace_crc(one) == workspace_crc(two) &&
              decode_workspace(one, test_restore) && decode_workspace(two, test_restore));
        Slots collision;
        collision.data[0] = one;
        collision.state[0] = SlotState::ok;
        SdWorkspace collision_disk(collision);
        CHECK(collision_disk.load(test_restore) == StorageRead::ok);
        collision.data[0] = two;
        CHECK(!collision_disk.save(first) && collision.writes == 0 && collision.uncertainties == 0);
        collision.data[0] = one;
        CHECK(!collision_disk.save(first) && collision.writes == 0);
        CHECK(collision_disk.load(test_restore) == StorageRead::ok && collision_disk.save(first) &&
              collision.writes == 0);
        Slots old;
        SdWorkspace old_disk(old);
        CHECK(old_disk.load(test_restore) == StorageRead::missing && old_disk.save(first) &&
              old_disk.save(second));
        old.state[0] = SlotState::missing;
        CHECK(!old_disk.save(second) && old.writes == 2 && old.uncertainties == 0);
        CHECK(old_disk.load(test_restore) == StorageRead::ok);
        old.lose_peer = true;
        CHECK(!old_disk.save(first) && old.writes == 3 && old.uncertainties == 1);
        CHECK(!old_disk.save(first) && old.writes == 3);
        Slots altered;
        SdWorkspace altered_disk(altered);
        CHECK(altered_disk.load(test_restore) == StorageRead::missing && altered_disk.save(first));
        altered.change_peer = true;
        CHECK(!altered_disk.save(second) && altered.uncertainties == 1);
    }
    // Restored state is archive only; explicitly reopen into editor, never TX.
    Adapter mt(Network::meshtastic), mc(Network::meshcore);
    MessagingService messages(mt, mc);
    Inbox inbox;
    Power power;
    meshable::pager_monitor::Monitor monitor(power, power);
    Shell shell(messages, inbox, monitor, &restored);
    CHECK(!messages.active_network() && messages.pending() == 0 && inbox.pending() == 0);
    CHECK(!shell.restore_draft(restored));
    CHECK(restored.save_draft(Network::meshcore, "p", "editor"));
    CHECK(shell.restore_draft(restored) && shell.status().screen == Screen::compose &&
          messages.pending() == 0);
    CHECK(shell.confirm().error == Error::invalid);
    CHECK(shell.review() && shell.confirm().error == Error::none && messages.pending() == 1);
    while (restored.history_size() < history_capacity)
        CHECK(restored.add_history(HistoryKind::received, Network::meshcore, "p", "q"));
    CHECK(!restored.add_history(HistoryKind::received, Network::meshcore, "p", "full") &&
          restored.dropped() == 1 && restored.history_size() == history_capacity);
    restored.clear_history();
    CHECK(restored.history_size() == 0);
    fs::FS fs;
    FakeMediaAccess owner(fs);
    ArduinoWorkspaceSlots port(fs, owner, 1);
    SdWorkspace sdk(port);
    CHECK(sdk.load(restored) == StorageRead::unavailable && fs.opens == 0);
    owner.current = 1;
    CHECK(sdk.load(restored) == StorageRead::missing);
    CHECK(sdk.save(w) && sdk.load(restored) == StorageRead::ok);
    CHECK(owner.acquisitions == 3 && owner.releases == 3);
    // Release failure may not publish staged data or report a successful write.
    CHECK(restored.save_draft(Network::meshcore, "p", "keep RAM"));
    owner.lose_on_release = true;
    CHECK(sdk.load(restored) == StorageRead::unavailable &&
          restored.draft()->body.view() == "keep RAM");
    CHECK(!sdk.save(w) && owner.acquisitions == owner.releases);
    port.detach();
    CHECK(!sdk.save(w));
    // Real controller and frame path, without queue replay or network activation.
    Workspace app_state;
    CHECK(app_state.put_contact(Network::meshcore, "same", "Core") &&
          app_state.put_contact(Network::meshtastic, "same", "Tastic"));
    Shell app(messages, inbox, monitor, &app_state);
    Controller controls(app);
    auto tap = [&](Action a) {
        auto r = controls.key(1, true, a);
        controls.key(1, false, a);
        return r;
    };
    // Home gained a countdown between workspace and Saver.
    CHECK(controls.rotate(false) == ActionResult::accepted &&
          controls.rotate(false) == ActionResult::accepted &&
          controls.rotate(false) == ActionResult::accepted &&
          tap(Action::select) == ActionResult::accepted &&
          app.status().screen == Screen::workspace);
    CHECK(std::string_view(make_frame(app, controls, 0).lines[2].data()).find("plaintext") !=
          std::string_view::npos);
    CHECK(controls.rotate(true) == ActionResult::accepted &&
          tap(Action::select) == ActionResult::accepted && app.status().screen == Screen::contacts);
    CHECK(controls.rotate(true) == ActionResult::accepted &&
          tap(Action::select) == ActionResult::accepted &&
          app.draft_network() == Network::meshtastic && app.destination() == "same");
    CHECK(app.set_text("draft from contact") && tap(Action::save_draft) == ActionResult::accepted &&
          controls.workspace_save_requested());
    (void)controls.workspace_saved(
        controls.workspace_save_request().value_or(WorkspaceSaveRequest{}), false);
    CHECK(app_state.draft() && app_state.draft()->body.view() == "draft from contact" &&
          controls.workspace_status() == WorkspaceStatus::failed);
    const auto pending = messages.pending();
    app.discard();
    CHECK(app.open(Screen::workspace));
    CHECK(controls.rotate(true) == ActionResult::accepted &&
          controls.rotate(true) == ActionResult::accepted &&
          tap(Action::select) == ActionResult::accepted && app.status().screen == Screen::compose &&
          messages.pending() == pending);
    CHECK(app.draft_network() == Network::meshtastic);
    app.discard();
    CHECK(app.open(Screen::workspace));
    CHECK(controls.rotate(true) == ActionResult::accepted &&
          controls.rotate(true) == ActionResult::accepted &&
          controls.rotate(true) == ActionResult::accepted &&
          tap(Action::select) == ActionResult::accepted && app_state.recording());
    CHECK(app_state.add_history(HistoryKind::received, Network::meshcore, "p", "archived"));
    CHECK(app.open(Screen::history));
    CHECK(controls.rotate(true) == ActionResult::accepted);
    CHECK(std::string_view(make_frame(app, controls, 0).lines[7].data()) == "archived" &&
          messages.pending() == pending);
    CHECK(app_state.add_history(HistoryKind::queued, Network::meshtastic, "p", "queued sample"));
    CHECK(app.open(Screen::history) && app.history_matches_count() == 2 &&
          app.history_position() == 1);
    for (char c : std::string_view("TASTIC"))
        CHECK(app.type(c));
    CHECK(app.history_matches_count() == 1 && app.history_position() == 1 &&
          app.read_history()->kind == HistoryKind::queued);
    CHECK(std::string_view(make_frame(app, controls, 0).lines[4].data())
              .find("Queued (not delivered)") != std::string_view::npos);
    CHECK(tap(Action::select) == ActionResult::rejected &&
          tap(Action::confirm) == ActionResult::accepted && app.history_scope());
    CHECK(tap(Action::back) == ActionResult::accepted && !app.history_scope() &&
          app.history_query() == "TASTIC");
    CHECK(messages.pending() == pending && !app.draft_network());
    CHECK(app.type('z') && !app.read_history() && app.history_matches_count() == 0);
    CHECK(app.backspace() && app.read_history() &&
          controls.rotate(false) == ActionResult::accepted);
    for (unsigned i = app.history_query().size(); i < 32; ++i)
        CHECK(app.type('x'));
    CHECK(!app.type('x') && app.history_query().size() == 32);
    CHECK(app.open(Screen::history) && app.history_query().empty());
    // Standalone contact editor: exact network/address, explicit RAM commit.
    CHECK(app.open(Screen::contacts));
    // Direct shell entry validates index; controller handles input and commit.
    CHECK(app.begin_contact_edit(app_state.contact_size()));
    CHECK(tap(Action::confirm) == ActionResult::rejected &&
          app.contact_error() == ContactEditError::incomplete);
    CHECK(tap(Action::select) == ActionResult::accepted &&
          app.editing_contact().network == Network::meshcore);
    CHECK(controls.rotate(true) == ActionResult::accepted);
    for (char c : std::string_view("new-peer"))
        CHECK(app.type(c));
    CHECK(controls.rotate(true) == ActionResult::accepted);
    for (char c : std::string_view("New label"))
        CHECK(app.type(c));
    CHECK(app_state.contact_size() == 2 && tap(Action::confirm) == ActionResult::accepted);
    CHECK(app_state.contact_size() == 3 && app_state.contact(2)->network == Network::meshcore &&
          controls.contact_changes_pending() &&
          controls.workspace_status() == WorkspaceStatus::failed);
    CHECK(!controls.workspace_save_requested() && messages.pending() == pending);
    CHECK(app.begin_contact_edit(2) && !app.toggle_contact_network() &&
          !app.next_contact_field(true));
    CHECK(app.backspace() && app.type('X'));
    CHECK(tap(Action::back) == ActionResult::accepted &&
          app_state.contact(2)->label.view() == "New label");
    CHECK(app.begin_contact_edit(2) && app.backspace() && app.type('X'));
    CHECK(app_state.put_contact(Network::meshcore, "new-peer", "Concurrent edit"));
    CHECK(tap(Action::confirm) == ActionResult::rejected &&
          app.contact_error() == ContactEditError::changed &&
          tap(Action::back) == ActionResult::accepted);
    CHECK(app.begin_contact_edit(2) && app.type('!') &&
          tap(Action::confirm) == ActionResult::accepted);
    CHECK(app_state.contact(2)->label.view() == "Concurrent edit!" &&
          app_state.contact(0)->label.view() == "Core");
    CHECK(app.begin_contact_edit(3) && app.next_contact_field(true));
    for (char c : std::string_view("same"))
        CHECK(app.type(c));
    CHECK(app.next_contact_field(true) && app.type('x') && !app.commit_contact_edit() &&
          app.contact_error() == ContactEditError::duplicate && app.cancel_contact_edit());
    CHECK(app_state.contact_size() == 3 && app_state.contact(1)->label.view() == "Tastic");
    Slots contact_slots;
    SdWorkspace contact_disk(contact_slots);
    Workspace contact_restore;
    CHECK(contact_disk.load(contact_restore) == StorageRead::missing &&
          contact_disk.save(app_state) && contact_disk.load(contact_restore) == StorageRead::ok);
    CHECK(contact_restore.contact_size() == 3 &&
          contact_restore.contact(2)->label.view() == "Concurrent edit!" &&
          messages.pending() == pending);
    controls.workspace_loaded(StorageRead::invalid);
    CHECK(controls.contact_changes_pending() &&
          controls.workspace_status() == WorkspaceStatus::invalid);
    (void)controls.workspace_saved(
        controls.workspace_save_request().value_or(WorkspaceSaveRequest{}), false);
    CHECK(controls.contact_changes_pending());
    CHECK(controls.request_workspace_save());
    CHECK(controls.workspace_saved(*controls.workspace_save_request(), true));
    CHECK(!controls.contact_changes_pending());
    // Wake consumes Confirm, not a contact mutation.
    CHECK(app.begin_contact_edit(2) && app.type('?'));
    controls.sleep();
    CHECK(tap(Action::confirm) == ActionResult::consumed &&
          app_state.contact(2)->label.view() == "Concurrent edit!");
    CHECK(tap(Action::back) == ActionResult::accepted);
    // At capacity, add is unavailable but rename remains possible.
    for (unsigned i = 3; i < contact_capacity; ++i) {
        char addr[2] = {static_cast<char>('a' + i), 0};
        CHECK(app_state.put_contact(Network::meshcore, addr, "label"));
    }
    CHECK(!app.begin_contact_edit(contact_capacity) && app.begin_contact_edit(0) &&
          app.cancel_contact_edit());
    // UI erase flow: only explicit same-card, awake and offline maintenance.
    CHECK(app.open(Screen::workspace));
    for (unsigned i = 0; i < 6; ++i)
        controls.rotate(true);  // normalize below
    for (unsigned i = 0; i < 6 && controls.focus_index() != 5; ++i) {
        controls.rotate(true);
    }
    using K = MediaKind;
    controls.observe_media({K::unsupported, 10});
    CHECK(tap(Action::select) == ActionResult::accepted &&
          app.status().screen == Screen::sd_initialize);
    auto type_phrase = [&]() {
        for (char c : std::string_view("ERASE SD")) {
            controls.key(2, true, Action::character, c);
            controls.key(2, false, Action::character, c);
        }
    };
    type_phrase();
    CHECK(tap(Action::confirm) == ActionResult::accepted && controls.initialization_requested());
    CHECK(!controls.take_initialization({K::unsupported, 11}, true));
    CHECK(tap(Action::back) == ActionResult::accepted);
    for (unsigned i = 0; i < 6 && controls.focus_index() != 5; ++i) {
        controls.rotate(true);
    }
    CHECK(tap(Action::select) == ActionResult::accepted);
    type_phrase();
    CHECK(tap(Action::confirm) == ActionResult::accepted);
    controls.sleep();
    CHECK(!controls.take_initialization({K::unsupported, 11}, true));
    tap(Action::select);
    CHECK(tap(Action::back) == ActionResult::accepted);
    for (unsigned i = 0; i < 6 && controls.focus_index() != 5; ++i) {
        controls.rotate(true);
    }
    CHECK(tap(Action::select) == ActionResult::accepted);
    type_phrase();
    CHECK(tap(Action::confirm) == ActionResult::accepted);
    CHECK(!controls.take_initialization({K::unsupported, 11}, false));
    CHECK(tap(Action::back) == ActionResult::accepted);
    for (unsigned i = 0; i < 6 && controls.focus_index() != 5; ++i) {
        controls.rotate(true);
    }
    CHECK(tap(Action::select) == ActionResult::accepted);
    type_phrase();
    CHECK(tap(Action::confirm) == ActionResult::accepted);
    CHECK(controls.take_initialization({K::unsupported, 11}, true) == 11 &&
          !controls.take_initialization({K::unsupported, 11}, true));
    std::cout
        << "Workspace codec, archive, contact, draft, journal and detached FS contracts passed\n";
    return meshable_test::summary("workspace");
}
