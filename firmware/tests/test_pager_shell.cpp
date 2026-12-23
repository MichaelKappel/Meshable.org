#include "../boards/lilygo/tlora-pager-lr1121/app/shell.hpp"
#include "../boards/lilygo/tlora-pager-lr1121/app/frame.hpp"
#include <cstdlib>
#include <iostream>
#include <string>
#include "check.hpp"
using namespace dualmesh;
using namespace meshable;
using namespace pager_app;
class Adapter final : public IProtocol {
public:
    // Explicit synthetic admission: this adapter cannot emit RF.
    std::uint32_t tx_epoch() const noexcept override { return 1; }
    Error admit_tx(const Message&) noexcept override { return Error::none; }

    Network n_;

public:
    bool running{}, fail_stop{};
    unsigned submissions{};
    explicit Adapter(Network n) : n_(n) {}
    Network network() const noexcept override { return n_; }
    bool start() noexcept override {
        running = true;
        return true;
    }
    bool stop() noexcept override {
        if (fail_stop) return false;
        running = false;
        return true;
    }
    ServiceState service(DecodedMessage&) noexcept override {
        return ServiceState::idle;
    }  // synthetic adapter
    Error submit(const Message&) noexcept override {
        ++submissions;
        return running ? Error::none : Error::offline;
    }
};
class Port final : public pager_power::RegisterIo, public pager_gauge::WordReader {
public:
    bool read(std::uint8_t reg, std::uint8_t& value) noexcept override {
        value = reg == 0x14 ? 2 : reg == 4 ? 10 : 0;
        return true;
    }
    bool write(std::uint8_t, std::uint8_t) noexcept override { return false; }
    bool read(std::uint8_t reg, std::uint8_t& lo, std::uint8_t& hi) noexcept override {
        unsigned value = 0;
        switch (reg) {
            case 0x0a:
                value = 8;
                break;
            case 0x3a:
                value = 32;
                break;
            case 8:
                value = 3900;
                break;
            case 6:
                value = 2981;
                break;
            case 0x10:
                value = 750;
                break;
            case 0x12:
                value = 1500;
                break;
            case 0x2c:
                value = 50;
                break;
            case 0x3c:
                value = 1500;
                break;
        }
        lo = value & 255;
        hi = value >> 8;
        return true;
    }
};
int main() {
    Adapter mt(Network::meshtastic), mc(Network::meshcore);
    MessagingService messages(mt, mc);
    Inbox inbox;
    Port port;
    pager_monitor::Monitor power(port, port);
    Shell ui(messages, inbox, power);
    Outcome outcome{};
    CHECK(!ui.status().active && ui.status().screen == Screen::home);
    CHECK(ui.select(Network::meshcore) == Error::invalid);
    CHECK(ui.open(Screen::networks) && ui.select(Network::meshcore) == Error::none);
    CHECK(ui.compose(Network::meshtastic) && !ui.open(Screen::power) &&
          !ui.compose(Network::meshcore));
    CHECK(!ui.review() && ui.confirm().error == Error::invalid);
    CHECK(!ui.set_destination(std::string(81, 'x')) && !ui.set_text("bad\n") &&
          !ui.set_text(std::string(161, 'x')));
    CHECK(ui.field() == Field::destination && ui.type('p') && ui.type('x') && ui.backspace() &&
          ui.destination() == "p");
    CHECK(ui.focus(Field::body) && ui.type('h') && !ui.type('\n') && ui.backspace() &&
          !ui.backspace());
    CHECK(ui.set_destination("test-peer") && ui.set_text("hello") && ui.review());
    CHECK(!ui.set_text("replacement") && ui.text() == "hello" && ui.edit() && ui.review());
    CHECK(ui.confirm().error == Error::none && !ui.draft_network() &&
          ui.confirm().error == Error::invalid);
    CHECK(!messages.pump(outcome) && mt.submissions == 0 && mc.submissions == 0);
    CHECK(ui.status().meshtastic_pending == 1 && ui.status().meshcore_pending == 0);
    CHECK(ui.open(Screen::networks));
    mc.fail_stop = true;
    CHECK(ui.select(Network::meshtastic) == Error::transport && ui.status().release_pending &&
          !ui.status().active);
    CHECK(ui.open(Screen::power));
    for (unsigned i = 0; i + 1 < pager_monitor::capture_steps; ++i)
        CHECK(ui.poll(0) == pager_monitor::Poll::sampling);
    CHECK(ui.poll(0) == pager_monitor::Poll::sampled && ui.battery(0).battery->percent == 50);
    CHECK(ui.battery(5000).gauge_state == pager_monitor::State::stale);
    CHECK(ui.open(Screen::networks));
    mc.fail_stop = false;
    CHECK(ui.offline() == Error::none && ui.select(Network::meshtastic) == Error::none);
    CHECK(messages.pump(outcome) && outcome.delivery == Delivery::submitted && mt.submissions == 1);
    CHECK(inbox.receive(Network::meshcore, "a", "incoming") == Error::none);
    IncomingMessage incoming{};
    CHECK(!ui.read(incoming));
    CHECK(ui.open(Screen::inbox));
    CHECK(ui.read(incoming) && incoming.network == Network::meshcore &&
          ui.status().inbox_pending == 1);
    const auto initial_review = ui.review_inbox();
    CHECK(initial_review && ui.dismiss(*initial_review) && !ui.read(incoming));
    CHECK(!ui.dismiss(*initial_review));
    for (std::size_t i = 0; i < queue_capacity; ++i)
        CHECK(messages.enqueue(Network::meshcore, "p", "q").error == Error::none);
    CHECK(ui.compose(Network::meshcore) && ui.set_destination("p") && ui.set_text("keep me") &&
          ui.review());
    CHECK(ui.confirm().error == Error::full && ui.text() == "keep me" &&
          ui.status().screen == Screen::review);
    ui.discard();
    CHECK(!ui.draft_network() && ui.text().empty());
    InputGate gate;
    CHECK(gate.edge(2, true) && !gate.edge(2, true) && !gate.edge(2, false));
    gate.sleep();
    CHECK(!gate.awake() && !gate.edge(3, true) && gate.awake());
    CHECK(!gate.edge(4, true) && !gate.edge(3, false) && !gate.edge(5, true) &&
          !gate.edge(4, false) && !gate.edge(5, false));
    CHECK(gate.edge(3, true) && !gate.edge(64, true));
    CHECK(messages.shutdown() == Error::none);
    // Full keyboard/encoder navigation path with an independent shell.
    Adapter a(Network::meshtastic), b(Network::meshcore);
    MessagingService fresh(a, b);
    Inbox other;
    Port readings;
    pager_monitor::Monitor monitor(readings, readings);
    Shell app(fresh, other, monitor);
    Controller controls(app);
    auto tap = [&](unsigned id, Action action, char c = 0) {
        auto r = controls.key(id, true, action, c);
        controls.key(id, false, action, c);
        return r;
    };
    {
        portable::Notebook book;
        portable::Profile profile{};
        profile.name[0] = 'a';
        book.open(portable::Read::ok, profile);
        book.show();
        controls.bind_notebook(&book, 0);
        controls.drain_profile_input();
        tap(3, Action::character, 'x');
        tap(1, Action::select);
        CHECK(!book.leaving() && !book.snapshot(5000, profile));
        controls.profile_input_idle();
        tap(3, Action::character, 'z');
        CHECK(book.snapshot(5000, profile) && std::string(profile.draft.data()) == "z");
        controls.bind_notebook(nullptr, 0);
        controls.drain_profile_input();
        CHECK(tap(1, Action::select) == ActionResult::consumed &&
              app.status().screen == Screen::home);
        controls.profile_input_idle();
    }
    CHECK(controls.rotate(false) == ActionResult::accepted &&
          controls.focus_index() == home_items - 1);
    CHECK(controls.rotate(true) == ActionResult::accepted && controls.focus_index() == 0);
    CHECK(tap(1, Action::select) == ActionResult::accepted &&
          app.status().screen == Screen::networks);
    CHECK(controls.rotate(true) == ActionResult::accepted &&
          tap(1, Action::select) == ActionResult::accepted &&
          controls.overlay() == Overlay::network_review);
    CHECK(controls.rotate(true) == ActionResult::accepted &&
          tap(1, Action::confirm) == ActionResult::accepted &&
          app.status().active == Network::meshcore);
    CHECK(tap(2, Action::back) == ActionResult::accepted &&
          controls.rotate(true) == ActionResult::accepted);
    CHECK(tap(1, Action::select) == ActionResult::accepted &&
          app.draft_network() == Network::meshtastic);
    CHECK(tap(3, Action::character, 'p') == ActionResult::accepted &&
          tap(1, Action::select) == ActionResult::accepted);
    CHECK(tap(4, Action::character, 'h') == ActionResult::accepted &&
          tap(1, Action::select) == ActionResult::accepted);
    CHECK(app.status().screen == Screen::review &&
          tap(1, Action::select) == ActionResult::rejected && fresh.pending() == 0);
    controls.sleep();
    CHECK(controls.rotate(true) == ActionResult::consumed && controls.awake());
    controls.sleep();
    CHECK(controls.key(5, true, Action::confirm) == ActionResult::consumed && controls.awake());
    CHECK(controls.key(6, true, Action::confirm) == ActionResult::consumed && fresh.pending() == 0);
    CHECK(controls.rotate(true) == ActionResult::consumed);
    controls.key(5, false, Action::confirm);
    controls.key(6, false, Action::confirm);
    CHECK(controls.key(5, true, Action::confirm) == ActionResult::accepted && fresh.pending() == 1);
    CHECK(controls.key(5, true, Action::confirm) == ActionResult::consumed && fresh.pending() == 1);
    controls.key(5, false, Action::confirm);
    CHECK(app.status().screen == Screen::home && app.status().meshcore_pending == 0);
    CHECK(!fresh.pump(outcome));
    CHECK(fresh.shutdown() == Error::none);
    // The inbox has stable local IDs, ASCII filtering and network-qualified replies.
    CHECK(other.receive(Network::meshtastic, "same-peer", "first") == Error::none);
    CHECK(other.receive(Network::meshcore, "same-peer", "second") == Error::none);
    CHECK(app.open(Screen::inbox) && app.inbox_matches() == 2 && app.inbox_position() == 1);
    CHECK(controls.rotate(true) == ActionResult::accepted && app.read(incoming) &&
          incoming.network == Network::meshcore);
    const auto selected = incoming.local_id;
    CHECK(other.receive(Network::meshtastic, "new", "third") == Error::none);
    CHECK(app.read(incoming) && incoming.local_id == selected && app.inbox_position() == 2);
    CHECK(tap(7, Action::character, 'C') == ActionResult::accepted);
    CHECK(tap(7, Action::character, 'O') == ActionResult::accepted);
    CHECK(tap(7, Action::character, 'R') == ActionResult::accepted);
    CHECK(tap(7, Action::character, 'E') == ActionResult::accepted);
    CHECK(app.inbox_matches() == 1 && app.read(incoming) && incoming.local_id == selected);
    auto frame = make_frame(app, controls, 0);
    CHECK(std::string_view(frame.lines[2].data()).find("1/1 matches") != std::string_view::npos);
    CHECK(std::string_view(frame.lines[4].data()) == "MeshCore | Sender unverified");
    CHECK(tap(7, Action::select) == ActionResult::accepted &&
          app.draft_network() == Network::meshcore && app.destination() == "same-peer" &&
          app.field() == Field::body);
    CHECK(fresh.pending() == 1 && app.text().empty() && other.pending() == 3);
    CHECK(tap(7, Action::confirm) == ActionResult::rejected);
    CHECK(tap(7, Action::character, 'x') == ActionResult::accepted &&
          tap(7, Action::select) == ActionResult::accepted);
    CHECK(app.status().screen == Screen::review &&
          tap(7, Action::select) == ActionResult::rejected && fresh.pending() == 1);
    CHECK(tap(7, Action::discard) == ActionResult::accepted &&
          controls.rotate(true) == ActionResult::accepted &&
          tap(7, Action::confirm) == ActionResult::accepted);
    CHECK(app.open(Screen::inbox) && controls.rotate(true) == ActionResult::accepted);
    CHECK(
        other.remove(selected, incoming));  // stale UI identity must not delete a different message
    CHECK(tap(7, Action::dismiss) == ActionResult::rejected && other.pending() == 2);
    CHECK(tap(7, Action::select) == ActionResult::rejected && !app.draft_network());
    CHECK(controls.rotate(false) == ActionResult::accepted && app.read(incoming) &&
          incoming.text.view() == "third");
    CHECK(tap(7, Action::dismiss) == ActionResult::accepted && other.pending() == 2 &&
          controls.overlay() == Overlay::inbox_review && controls.overlay_focus() == 0);
    CHECK(tap(7, Action::confirm) == ActionResult::rejected && other.pending() == 2);
    CHECK(tap(7, Action::select) == ActionResult::accepted && controls.overlay() == Overlay::none &&
          other.pending() == 2);
    CHECK(app.read(incoming) && incoming.unread && app.status().mt_unread == 2);
    CHECK(tap(7, Action::dismiss) == ActionResult::accepted &&
          controls.rotate(true) == ActionResult::accepted);
    CHECK(tap(7, Action::select) == ActionResult::accepted && app.read(incoming) &&
          !incoming.unread && other.pending() == 2 && app.status().mt_unread == 1);
    CHECK(tap(7, Action::dismiss) == ActionResult::accepted &&
          controls.rotate(true) == ActionResult::accepted);
    CHECK(tap(7, Action::confirm) == ActionResult::accepted && app.read(incoming) &&
          incoming.unread && app.status().mt_unread == 2);
    auto remove_selected = [&]() {
        return tap(7, Action::dismiss) == ActionResult::accepted &&
               controls.rotate(true) == ActionResult::accepted &&
               controls.rotate(true) == ActionResult::accepted &&
               tap(7, Action::confirm) == ActionResult::accepted;
    };
    CHECK(remove_selected() && other.pending() == 1 && app.read(incoming) &&
          incoming.text.view() == "first");
    CHECK(tap(7, Action::character, 'z') == ActionResult::accepted && app.inbox_matches() == 0 &&
          !app.read(incoming));
    CHECK(tap(7, Action::dismiss) == ActionResult::rejected && other.pending() == 1);
    CHECK(tap(7, Action::erase) == ActionResult::accepted && app.inbox_matches() == 1);
    for (unsigned i = 0; i < 32; ++i)
        CHECK(tap(7, Action::character, 'x') == ActionResult::accepted);
    CHECK(tap(7, Action::character, 'x') == ActionResult::rejected &&
          app.inbox_query().size() == 32);
    CHECK(app.open(Screen::inbox) && app.inbox_query().empty());
    controls.sleep();
    CHECK(controls.key(7, true, Action::dismiss) == ActionResult::consumed && other.pending() == 1);
    controls.key(7, false, Action::dismiss);
    CHECK(other.receive(Network::meshcore, "bad\npeer", "body") == Error::none);
    CHECK(controls.rotate(true) == ActionResult::accepted && app.read(incoming) &&
          incoming.network == Network::meshcore);
    CHECK(tap(7, Action::select) == ActionResult::rejected && !app.draft_network());
    CHECK(remove_selected() && other.pending() == 1);
    CHECK(remove_selected() && other.pending() == 0);
    CHECK(other.receive(Network::meshcore, "late", "new") == Error::none);
    CHECK(!app.read(incoming) && tap(7, Action::dismiss) == ActionResult::rejected &&
          other.pending() == 1);
    CHECK(controls.rotate(true) == ActionResult::accepted && app.read(incoming) &&
          incoming.sender.view() == "late");
    // Sender grouping is exact network + decoded sender, never a trust assertion.
    CHECK(other.receive(Network::meshtastic, "late", "other network") == Error::none);
    CHECK(other.receive(Network::meshcore, "late", "another") == Error::none);
    CHECK(other.receive(Network::meshcore, "Late", "case distinct") == Error::none);
    CHECK(app.open(Screen::inbox) && app.type('l') && app.inbox_matches() == 4);
    CHECK(app.read(incoming));
    const auto scoped = incoming.local_id;
    CHECK(tap(7, Action::confirm) == ActionResult::accepted && app.sender_scope() &&
          app.inbox_matches() == 2 && app.inbox_query().empty());
    CHECK(app.read(incoming) && incoming.local_id == scoped && fresh.pending() == 1);
    CHECK(controls.rotate(true) == ActionResult::accepted && app.read(incoming) &&
          incoming.text.view() == "another");
    CHECK(other.receive(Network::meshcore, "late", "new scoped arrival") == Error::none &&
          app.inbox_matches() == 3);
    CHECK(app.read(incoming) && incoming.text.view() == "another");
    CHECK(app.type('z') && !app.read(incoming) && app.inbox_matches() == 0);
    CHECK(tap(7, Action::back) == ActionResult::accepted && !app.sender_scope() &&
          app.inbox_query() == "l" && app.read(incoming) && incoming.local_id == scoped);
    CHECK(tap(7, Action::confirm) == ActionResult::accepted && other.remove(scoped, incoming));
    CHECK(tap(7, Action::select) == ActionResult::rejected &&
          tap(7, Action::dismiss) == ActionResult::rejected);
    CHECK(tap(7, Action::back) == ActionResult::accepted && !app.read(incoming));
    CHECK(controls.rotate(true) == ActionResult::accepted && app.read(incoming));
    CHECK(fresh.pending() == 1 && !app.draft_network() && !fresh.active_network());
    CHECK(app.open(Screen::inbox) && app.read(incoming));
    const auto original = incoming.local_id;
    CHECK(tap(7, Action::dismiss) == ActionResult::accepted && controls.inbox_review_current());
    auto review_frame = make_frame(app, controls, 0);
    CHECK(review_frame.focused[9] && !review_frame.focused[10] && !review_frame.focused[11]);
    CHECK(std::string_view(review_frame.lines[11].data()).find("Archive copies unaffected") !=
          std::string_view::npos);
    CHECK(other.receive(Network::meshtastic, "other", "new arrival") == Error::none &&
          controls.inbox_review_current());
    CHECK(controls.rotate(true) == ActionResult::accepted &&
          tap(7, Action::select) == ActionResult::accepted);
    CHECK(other.find(original, incoming) && !incoming.unread && fresh.pending() == 1);
    CHECK(tap(7, Action::dismiss) == ActionResult::accepted &&
          controls.rotate(true) == ActionResult::accepted);
    CHECK(other.set_unread(original, true) && !controls.inbox_review_current());
    CHECK(tap(7, Action::confirm) == ActionResult::rejected && other.find(original, incoming) &&
          incoming.unread);
    CHECK(tap(7, Action::dismiss) == ActionResult::accepted &&
          controls.rotate(true) == ActionResult::accepted &&
          controls.rotate(true) == ActionResult::accepted);
    CHECK(other.remove(original, incoming));
    const auto left = other.pending();
    CHECK(!controls.inbox_review_current() && tap(7, Action::confirm) == ActionResult::rejected &&
          other.pending() == left);
    CHECK(controls.rotate(true) == ActionResult::accepted &&
          tap(7, Action::dismiss) == ActionResult::accepted);
    CHECK(controls.rotate(true) == ActionResult::accepted &&
          controls.rotate(true) == ActionResult::accepted);
    controls.sleep();
    CHECK(controls.overlay() == Overlay::none &&
          tap(7, Action::confirm) == ActionResult::consumed && other.pending() == left);
    CHECK(tap(7, Action::dismiss) == ActionResult::accepted &&
          controls.rotate(true) == ActionResult::accepted);
    controls.input_fault();
    CHECK(controls.overlay() == Overlay::none &&
          tap(7, Action::confirm) == ActionResult::consumed && controls.recover_input(true) &&
          other.pending() == left);
    CHECK(tap(7, Action::dismiss) == ActionResult::accepted &&
          controls.rotate(true) == ActionResult::accepted);
    CHECK(app.open(Screen::home) && app.open(Screen::inbox) && !controls.inbox_review_current());
    CHECK(tap(7, Action::select) == ActionResult::rejected && other.pending() == left);
    // Unread filter is independent of query and scope; marking the final match
    // leaves a reachable show-all action rather than a trapped empty screen.
    CHECK(app.open(Screen::inbox) && app.read(incoming));
    while (app.read(incoming)) {
        const auto r = app.review_inbox();
        CHECK(r);
        if (incoming.unread) CHECK(app.mark_inbox(*r));
        const auto pos = app.inbox_position();
        if (pos == app.inbox_matches()) break;
        CHECK(app.browse_inbox(true));
    }
    CHECK(app.status().mt_unread == 0 && app.status().mc_unread == 0);
    CHECK(tap(7, Action::dismiss) == ActionResult::accepted &&
          controls.rotate(false) == ActionResult::accepted &&
          tap(7, Action::select) == ActionResult::accepted && app.inbox_unread_only() &&
          app.inbox_matches() == 0);
    CHECK(tap(7, Action::dismiss) == ActionResult::accepted &&
          controls.rotate(false) == ActionResult::accepted &&
          tap(7, Action::select) == ActionResult::accepted && !app.inbox_unread_only() &&
          app.inbox_matches() == left);
    CHECK(app.open(Screen::home));
    auto home = make_frame(app, controls, 0);
    CHECK(std::string_view(home.lines[5].data()).find("Unread MT:") != std::string_view::npos);
    // Real queued outbox view: stable ID, separate review/confirm, no pause of TX.
    CHECK(app.open(Screen::networks));
    auto queued_b = fresh.enqueue(Network::meshcore, "other", "second");
    CHECK(queued_b.error == Error::none && fresh.pending() == 2);
    CHECK(app.open(Screen::outbox));
    dualmesh::Message pending{};
    CHECK(app.read_outbox(pending) && pending.network == Network::meshtastic &&
          app.outbox_position() == 1);
    const auto first_id = pending.id;
    CHECK(tap(7, Action::confirm) == ActionResult::rejected && fresh.pending() == 2);
    CHECK(tap(7, Action::select) == ActionResult::accepted && app.outbox_cancel_armed());
    controls.sleep();
    CHECK(!app.outbox_cancel_armed());
    CHECK(tap(7, Action::confirm) == ActionResult::consumed && fresh.pending() == 2);
    CHECK(tap(7, Action::confirm) == ActionResult::rejected && fresh.pending() == 2);
    CHECK(tap(7, Action::select) == ActionResult::accepted);
    CHECK(fresh.activate(Network::meshtastic) == Error::none && fresh.pump(outcome) &&
          outcome.id == first_id);
    CHECK(!app.read_outbox(pending) && tap(7, Action::confirm) == ActionResult::rejected &&
          fresh.pending() == 1);
    CHECK(controls.rotate(true) == ActionResult::accepted && app.read_outbox(pending) &&
          pending.id == queued_b.id);
    CHECK(tap(7, Action::select) == ActionResult::accepted &&
          tap(7, Action::back) == ActionResult::accepted && !app.outbox_cancel_armed());
    CHECK(tap(7, Action::select) == ActionResult::accepted &&
          tap(7, Action::confirm) == ActionResult::accepted && fresh.pending() == 0);
    CHECK(!app.read_outbox(pending) && !app.outbox_cancel_armed() &&
          fresh.active_network() == Network::meshtastic);
    CHECK(tap(7, Action::back) == ActionResult::accepted &&
          app.status().screen == Screen::networks);
    CHECK(controls.rotate(false) == ActionResult::accepted &&
          controls.rotate(false) == ActionResult::accepted &&
          tap(7, Action::select) == ActionResult::accepted &&
          app.status().screen == Screen::outbox);
    CHECK(fresh.shutdown() == Error::none);
    // Return to draft is a separate Keep-first review. Queue may advance;
    // an exact stale ID must never substitute a later queue item.
    {
        Adapter x(Network::meshtastic), y(Network::meshcore);
        MessagingService queue(x, y);
        Inbox rx;
        Workspace ws;
        ws.set_recording(true);
        CHECK(ws.add_history(HistoryKind::received, Network::meshcore, "p", "old"));
        Shell s(queue, rx, monitor, &ws);
        Controller c(s);
        auto press = [&](Action action) {
            auto result = c.key(8, true, action);
            c.key(8, false, action);
            return result;
        };
        auto old = queue.enqueue(Network::meshtastic, "old-peer", "old body");
        auto next = queue.enqueue(Network::meshcore, "new-peer", "correct me");
        CHECK(old.error == Error::none && next.error == Error::none && s.open(Screen::outbox));
        const auto ws_revision = ws.revision();
        CHECK(press(Action::dismiss) == ActionResult::accepted &&
              c.overlay() == Overlay::outbox_edit_review && c.outbox_edit_current());
        auto frame = make_frame(s, c, 0);
        CHECK(frame.focused[9] && std::string_view(frame.lines[9].data()) == "Keep queued (safe)");
        CHECK(press(Action::confirm) == ActionResult::rejected && queue.pending() == 2);
        CHECK(press(Action::select) == ActionResult::accepted && c.overlay() == Overlay::none &&
              queue.pending() == 2);
        CHECK(press(Action::dismiss) == ActionResult::accepted &&
              c.rotate(true) == ActionResult::accepted);
        CHECK(queue.activate(Network::meshtastic) == Error::none && queue.pump(outcome) &&
              outcome.id == old.id);
        CHECK(!c.outbox_edit_current());
        frame = make_frame(s, c, 0);
        CHECK(std::string_view(frame.lines[3].data()) == "Queue changed; cancel and reopen");
        CHECK(press(Action::select) == ActionResult::rejected && !s.draft_network() &&
              queue.pending() == 1);
        CHECK(c.rotate(true) == ActionResult::accepted && s.read_outbox(pending) &&
              pending.id == next.id);
        CHECK(press(Action::dismiss) == ActionResult::accepted &&
              c.rotate(true) == ActionResult::accepted);
        c.sleep();
        CHECK(c.overlay() == Overlay::none && press(Action::select) == ActionResult::consumed &&
              queue.pending() == 1);
        CHECK(press(Action::dismiss) == ActionResult::accepted &&
              c.rotate(true) == ActionResult::accepted);
        c.input_fault();
        CHECK(c.overlay() == Overlay::none && queue.pending() == 1 && !s.draft_network());
        Controller recovered(s);
        auto key = [&](Action action) {
            auto result = recovered.key(8, true, action);
            recovered.key(8, false, action);
            return result;
        };
        CHECK(key(Action::dismiss) == ActionResult::accepted &&
              key(Action::back) == ActionResult::accepted && queue.pending() == 1);
        const auto stale = s.review_outbox_edit();
        CHECK(stale && s.browse_outbox(true) && !s.outbox_edit_current(*stale));
        CHECK(key(Action::dismiss) == ActionResult::accepted &&
              recovered.rotate(true) == ActionResult::accepted);
        CHECK(key(Action::select) == ActionResult::accepted && queue.pending() == 0 &&
              !queue.find_queued(next.id, pending));
        CHECK(s.status().screen == Screen::compose && s.draft_network() == Network::meshcore &&
              s.destination() == "new-peer" && s.text() == "correct me" &&
              s.field() == Field::body);
        CHECK(!s.return_outbox_to_draft(*stale) && x.submissions == 1 && y.submissions == 0 &&
              ws.revision() == ws_revision);
        CHECK(s.set_text("corrected") && s.review());
        auto replacement = s.confirm();
        CHECK(replacement.error == Error::none && replacement.id > next.id &&
              queue.pending() == 1 && y.submissions == 0);
        CHECK(s.compose(Network::meshtastic) && s.set_destination("p") && s.set_text("paused") &&
              s.pause_draft() && s.open(Screen::outbox));
        CHECK(!s.review_outbox_edit() && key(Action::dismiss) == ActionResult::rejected &&
              queue.pending() == 1 && s.draft_paused());
        s.discard();
        CHECK(queue.cancel(replacement.id));
        auto bad = queue.enqueue(Network::meshtastic, "p", "line\nbreak");
        CHECK(bad.error == Error::none && s.open(Screen::outbox) && !s.review_outbox_edit() &&
              queue.pending() == 1);
        CHECK(queue.shutdown() == Error::none);
    }
    // Read-only results retain exact selection across independent completions.
    {
        Adapter x(Network::meshtastic), y(Network::meshcore);
        MessagingService q(x, y);
        Inbox rx;
        Workspace ws;
        Shell s(q, rx, monitor, &ws);
        Controller c(s);
        auto key = [&](Action a, char ch = 0) {
            auto v = c.key(8, true, a, ch);
            c.key(8, false, a);
            return v;
        };
        const auto a = q.enqueue(Network::meshcore, "private peer", "private body");
        CHECK(s.open(Screen::outbox) && key(Action::select) == ActionResult::accepted);
        CHECK(key(Action::character, 'r') == ActionResult::rejected && s.outbox_cancel_armed());
        CHECK(key(Action::back) == ActionResult::accepted &&
              key(Action::character, 'r') == ActionResult::accepted);
        CHECK(s.status().screen == Screen::tx_results && s.tx_result_count() == 0);
        CHECK(key(Action::confirm) == ActionResult::rejected && q.pending() == 1);
        CHECK(q.cancel(a.id) && s.tx_result_position() == 0 &&
              c.rotate(true) == ActionResult::accepted);
        dualmesh::TerminalRecord t{};
        CHECK(s.read_tx_result(t) && t.id == a.id);
        for (unsigned i = 0; i < terminal_capacity; ++i) {
            auto b = q.enqueue(Network::meshtastic, "private peer", "private body");
            CHECK(q.cancel(b.id));
            if (i + 1 < terminal_capacity) CHECK(s.read_tx_result(t) && t.id == a.id);
        }
        CHECK(!s.read_tx_result(t) && s.tx_result_position() == 0 && s.tx_results_evicted() == 1);
        auto f = make_frame(s, c, 0);
        CHECK(std::string_view(f.lines[4].data()).find("aged out") != std::string_view::npos);
        CHECK(c.rotate(true) == ActionResult::accepted && s.tx_result_position() == 1);
        f = make_frame(s, c, 0);
        CHECK(std::string_view(f.lines[4].data()) == "Removed from local queue");
        for (const auto& row : f.lines) {
            CHECK(std::string_view(row.data()).find("private peer") == std::string_view::npos);
            CHECK(std::string_view(row.data()).find("private body") == std::string_view::npos);
        }
        CHECK(key(Action::select) == ActionResult::rejected &&
              key(Action::dismiss) == ActionResult::rejected && q.pending() == 0);
        c.sleep();
        CHECK(key(Action::back) == ActionResult::consumed &&
              s.status().screen == Screen::tx_results);
        CHECK(key(Action::back) == ActionResult::accepted && s.status().screen == Screen::outbox);
        CHECK(x.submissions == 0 && y.submissions == 0 && ws.history_size() == 0);
    }
    // One RAM draft may pause across inbox/network navigation, with no overwrite,
    // no implicit queue, and fresh review required on resume.
    CHECK(app.compose(Network::meshcore) && app.set_destination("draft-peer") &&
          app.set_text("preserved text") && app.focus(Field::body));
    CHECK(tap(7, Action::back) == ActionResult::accepted && app.draft_paused() &&
          app.status().screen == Screen::home);
    auto paused_frame = make_frame(app, controls, 0);
    CHECK(paused_frame.focused[12] &&
          std::string_view(paused_frame.lines[12].data()).find("Resume MeshCore draft") !=
              std::string_view::npos);
    CHECK(!app.compose(Network::meshtastic) && !app.open(Screen::workspace) &&
          !app.set_text("overwrite") && app.confirm().error == Error::invalid);
    CHECK(app.open(Screen::inbox) &&
          other.receive(Network::meshtastic, "paused-peer", "during draft") == Error::none);
    CHECK(controls.rotate(true) == ActionResult::accepted &&
          tap(7, Action::select) == ActionResult::rejected && app.draft_paused());
    CHECK(app.open(Screen::networks) && app.select(Network::meshtastic) == Error::none &&
          app.open(Screen::home));
    CHECK(tap(7, Action::resume_draft) == ActionResult::accepted && !app.draft_paused() &&
          app.status().screen == Screen::compose);
    CHECK(app.draft_network() == Network::meshcore && app.destination() == "draft-peer" &&
          app.text() == "preserved text" && app.field() == Field::body && fresh.pending() == 0);
    CHECK(tap(7, Action::discard) == ActionResult::accepted &&
          controls.overlay() == Overlay::draft_discard_review && controls.draft_discard_current());
    auto discard_frame = make_frame(app, controls, 0);
    CHECK(discard_frame.focused[9] && !discard_frame.focused[10]);
    CHECK(tap(7, Action::confirm) == ActionResult::rejected &&
          tap(7, Action::select) == ActionResult::accepted && app.text() == "preserved text");
    CHECK(tap(7, Action::discard) == ActionResult::accepted &&
          controls.rotate(true) == ActionResult::accepted && app.set_text("changed after review"));
    CHECK(!controls.draft_discard_current() && tap(7, Action::confirm) == ActionResult::rejected &&
          app.text() == "changed after review");
    CHECK(tap(7, Action::discard) == ActionResult::accepted &&
          controls.rotate(true) == ActionResult::accepted);
    controls.sleep();
    CHECK(tap(7, Action::confirm) == ActionResult::consumed &&
          app.text() == "changed after review");
    CHECK(tap(7, Action::discard) == ActionResult::accepted &&
          controls.rotate(true) == ActionResult::accepted);
    controls.input_fault();
    CHECK(tap(7, Action::confirm) == ActionResult::consumed && controls.recover_input(true) &&
          app.draft_network());
    CHECK(app.review() && tap(7, Action::back) == ActionResult::accepted &&
          app.status().screen == Screen::compose);
    CHECK(tap(7, Action::back) == ActionResult::accepted && app.draft_paused() &&
          tap(7, Action::select) == ActionResult::accepted && !app.draft_paused());
    CHECK(app.review() && app.confirm().error == Error::none &&
          fresh.pending(Network::meshcore) == 1 && !app.draft_network());
    CHECK(app.compose(Network::meshtastic) && app.set_text("unsent") &&
          tap(7, Action::back) == ActionResult::accepted);
    CHECK(tap(7, Action::discard) == ActionResult::accepted &&
          controls.rotate(true) == ActionResult::accepted &&
          tap(7, Action::confirm) == ActionResult::accepted);
    CHECK(!app.draft_network() && !app.draft_paused() && fresh.pending(Network::meshcore) == 1 &&
          fresh.active_network() == Network::meshtastic);
    CHECK(fresh.shutdown() == Error::none);
    // Bulk cleanup is a separate Keep-first review of the exact read set.
    {
        Adapter a(Network::meshtastic), b(Network::meshcore);
        MessagingService m(a, b);
        Inbox in;
        Port p;
        pager_monitor::Monitor mon(p, p);
        Shell sh(m, in, mon);
        Controller c(sh);
        auto press = [&](Action ac) {
            auto v = c.key(7, true, ac);
            c.key(7, false, ac);
            return v;
        };
        CHECK(in.receive(Network::meshcore, "peer", "read one") == Error::none &&
              in.receive(Network::meshcore, "peer", "read two") == Error::none &&
              in.receive(Network::meshtastic, "peer", "other network") == Error::none &&
              in.receive(Network::meshcore, "else", "other sender") == Error::none);
        IncomingMessage msg{};
        std::array<std::uint32_t, 4> id{};
        for (std::size_t i = 0; i < id.size(); ++i) {
            CHECK(in.at(i, msg));
            id[i] = msg.local_id;
            CHECK(in.set_unread(id[i], false));
        }
        CHECK(sh.open(Screen::inbox) && sh.enter_sender_scope() && sh.type('r'));
        CHECK(press(Action::discard) == ActionResult::accepted &&
              c.overlay() == Overlay::inbox_cleanup_review && c.inbox_cleanup_count() == 2 &&
              c.overlay_focus() == 0);
        auto frame = make_frame(sh, c, 0);
        CHECK(frame.focused[9] &&
              std::string_view(frame.lines[3].data()) == "2 read matches in current view" &&
              std::string_view(frame.lines[6].data()).find("MeshCore") != std::string_view::npos);
        CHECK(press(Action::confirm) == ActionResult::rejected && in.pending() == 4 &&
              press(Action::select) == ActionResult::accepted && in.pending() == 4);
        CHECK(press(Action::discard) == ActionResult::accepted &&
              c.rotate(true) == ActionResult::accepted);
        CHECK(in.set_unread(id[1], true) && !c.inbox_cleanup_current() &&
              press(Action::confirm) == ActionResult::rejected && in.pending() == 4 &&
              in.find(id[0], msg));
        CHECK(in.set_unread(id[1], false) && press(Action::discard) == ActionResult::accepted &&
              c.rotate(true) == ActionResult::accepted);
        CHECK(sh.backspace() && sh.type('r') && !c.inbox_cleanup_current() &&
              press(Action::select) == ActionResult::rejected && in.pending() == 4);
        CHECK(press(Action::discard) == ActionResult::accepted &&
              c.rotate(true) == ActionResult::accepted);
        c.sleep();
        CHECK(press(Action::confirm) == ActionResult::consumed && in.pending() == 4);
        CHECK(press(Action::discard) == ActionResult::accepted &&
              c.rotate(true) == ActionResult::accepted);
        c.input_fault();
        CHECK(press(Action::confirm) == ActionResult::consumed && c.recover_input(true) &&
              in.pending() == 4);
        CHECK(press(Action::discard) == ActionResult::accepted &&
              c.rotate(true) == ActionResult::accepted);
        CHECK(in.receive(Network::meshcore, "peer", "read-like new arrival") == Error::none &&
              c.inbox_cleanup_current());
        CHECK(press(Action::select) == ActionResult::accepted && in.pending() == 3 &&
              !in.find(id[0], msg) && !in.find(id[1], msg) && in.find(id[2], msg) &&
              in.find(id[3], msg));
        CHECK(sh.read(msg) && msg.unread && msg.text.view() == "read-like new arrival" &&
              sh.sender_scope() && sh.inbox_query() == "r" && m.pending() == 0);
        CHECK(press(Action::discard) == ActionResult::rejected);
        CHECK(sh.leave_sender_scope() && sh.open(Screen::inbox) && sh.read(msg));
        const auto single = sh.review_inbox();
        CHECK(single && sh.toggle_inbox_filter(*single) && sh.inbox_unread_only() &&
              !sh.review_inbox_cleanup());
    }
    // One exact network/address, label-only contact capture, no implicit TX/save.
    {
        Adapter a(Network::meshtastic), b(Network::meshcore);
        MessagingService m(a, b);
        Inbox in;
        Port p;
        pager_monitor::Monitor mon(p, p);
        Workspace w;
        Shell sh(m, in, mon, &w);
        Controller c(sh);
        auto press = [&](Action ac, char ch = 0) {
            auto v = c.key(7, true, ac, ch);
            c.key(7, false, ac);
            return v;
        };
        CHECK(in.receive(Network::meshcore, "same", "message A") == Error::none &&
              in.receive(Network::meshtastic, "same", "message B") == Error::none);
        CHECK(w.append_history(HistoryKind::received, Network::meshcore, "same", "history A") &&
              w.append_history(HistoryKind::received, Network::meshtastic, "same", "history B"));
        CHECK(sh.open(Screen::inbox) && sh.can_capture_contact());
        auto old = sh.review_inbox();
        CHECK(old && sh.browse_inbox(true) && !sh.capture_contact(*old) && sh.browse_inbox(false));
        CHECK(press(Action::dismiss) == ActionResult::accepted &&
              c.rotate(false) == ActionResult::accepted && c.overlay_focus() == 4);
        auto f = make_frame(sh, c, 0);
        CHECK(f.focused[12] &&
              std::string_view(f.lines[12].data()) == "Add local contact (label only)");
        CHECK(press(Action::select) == ActionResult::accepted && sh.capturing_contact() &&
              sh.contact_field() == ContactField::label && w.contact_size() == 0);
        CHECK(sh.editing_contact().network == Network::meshcore &&
              sh.editing_contact().peer.view() == "same" && !sh.toggle_contact_network() &&
              !sh.next_contact_field(true));
        CHECK(press(Action::confirm) == ActionResult::rejected &&
              press(Action::character, 'X') == ActionResult::accepted &&
              press(Action::back) == ActionResult::accepted && w.contact_size() == 0);
        CHECK(press(Action::dismiss) == ActionResult::accepted &&
              c.rotate(false) == ActionResult::accepted &&
              press(Action::select) == ActionResult::accepted);
        for (char ch : std::string("Trail"))
            CHECK(press(Action::character, ch) == ActionResult::accepted);
        CHECK(press(Action::confirm) == ActionResult::accepted && c.contact_changes_pending() &&
              w.contact_size() == 1 && sh.status().screen == Screen::inbox &&
              !sh.can_capture_contact());
        CHECK(w.find_contact(Network::meshcore, "same") &&
              !w.find_contact(Network::meshtastic, "same"));
        CHECK(sh.contact_label(Network::meshcore, "same", IngressOrigin::public_group_fixture)
                  .empty());
        for (char ch : std::string("tRaIl"))
            CHECK(sh.type(ch));
        IncomingMessage msg{};
        CHECK(sh.inbox_matches() == 1 && sh.read(msg) && msg.network == Network::meshcore &&
              msg.unread);
        f = make_frame(sh, c, 0);
        CHECK(std::string_view(f.lines[2].data()) == "Inbox 1/1 | Local: Trail");
        CHECK(sh.enter_sender_scope() && sh.sender_scope_network() == Network::meshcore &&
              sh.inbox_matches() == 1 && sh.leave_sender_scope());
        CHECK(sh.open(Screen::history));
        for (char ch : std::string("trail"))
            CHECK(sh.type(ch));
        CHECK(sh.history_matches_count() == 1 && sh.read_history()->network == Network::meshcore);
        f = make_frame(sh, c, 0);
        CHECK(std::string_view(f.lines[12].data()) == "Local label (unverified): Trail");
        CHECK(sh.reply_history() && sh.destination() == "same" &&
              sh.draft_network() == Network::meshcore && sh.text().empty() && m.pending() == 0 &&
              !m.active_network());
    }
    // A conversation history visit is a bounded read-only navigation slice.
    {
        Adapter a(Network::meshtastic), b(Network::meshcore);
        MessagingService m(a, b);
        Inbox in;
        Port p;
        pager_monitor::Monitor mon(p, p);
        Workspace w;
        Shell sh(m, in, mon, &w);
        Controller c(sh);
        auto press = [&](Action ac, char ch = 0) {
            auto v = c.key(7, true, ac, ch);
            c.key(7, false, ac);
            return v;
        };
        CHECK(in.receive(Network::meshcore, "same", "first message") == Error::none &&
              in.receive(Network::meshtastic, "same", "other network") == Error::none);
        CHECK(
            w.append_history(HistoryKind::received, Network::meshcore, "same", "retained RX") &&
            w.append_history(HistoryKind::queued, Network::meshcore, "same", "retained queued") &&
            w.append_history(HistoryKind::received, Network::meshtastic, "same", "wrong network") &&
            w.append_history(HistoryKind::received, Network::meshcore, "other", "wrong peer"));
        CHECK(sh.open(Screen::inbox) && sh.type('f') &&
              press(Action::confirm) == ActionResult::accepted && sh.sender_scope());
        CHECK(sh.type('m') && sh.can_open_sender_history());
        IncomingMessage before{};
        CHECK(sh.read(before));
        auto rev = w.revision();
        auto review = sh.review_inbox();
        CHECK(review);
        CHECK(press(Action::confirm) == ActionResult::accepted && sh.history_from_inbox() &&
              sh.history_matches_count() == 2 && sh.history_scope_network() == Network::meshcore &&
              sh.history_scope_peer() == "same");
        CHECK(sh.read_history() && sh.read_history()->kind == HistoryKind::received &&
              !sh.inbox_review_current(*review));
        CHECK(press(Action::dismiss) == ActionResult::rejected && w.revision() == rev);
        CHECK(c.rotate(true) == ActionResult::accepted &&
              sh.read_history()->kind == HistoryKind::queued &&
              press(Action::select) == ActionResult::rejected);
        CHECK(press(Action::back) == ActionResult::accepted &&
              sh.status().screen == Screen::inbox && sh.sender_scope() && sh.inbox_query() == "m");
        IncomingMessage after{};
        CHECK(sh.read(after) && after.local_id == before.local_id && after.unread == before.unread);
        CHECK(press(Action::back) == ActionResult::accepted && !sh.sender_scope() &&
              sh.inbox_query() == "f");
        CHECK(press(Action::confirm) == ActionResult::accepted &&
              press(Action::confirm) == ActionResult::accepted);
        CHECK(
            w.append_history(HistoryKind::received, Network::meshcore, "same", "new retained RX") &&
            !sh.read_history() && press(Action::select) == ActionResult::rejected);
        CHECK(c.rotate(true) == ActionResult::accepted &&
              sh.read_history()->kind == HistoryKind::received);
        CHECK(press(Action::select) == ActionResult::accepted &&
              sh.draft_network() == Network::meshcore && sh.destination() == "same" &&
              sh.text().empty() && m.pending() == 0 && !m.active_network());
        sh.discard();
        CHECK(sh.open(Screen::inbox) && !sh.history_from_inbox());
        CHECK(sh.browse_inbox(true) && sh.enter_sender_scope() && sh.open_sender_history() &&
              sh.history_matches_count() == 1 && sh.read_history()->network == Network::meshtastic);
        CHECK(sh.return_to_sender_inbox() && sh.leave_sender_scope());
    }
    // Contact actions bind exact reviewed selection and retained conversation.
    {
        Adapter a(Network::meshtastic), b(Network::meshcore);
        MessagingService m(a, b);
        Inbox in;
        Port p;
        pager_monitor::Monitor mon(p, p);
        Workspace w;
        Shell sh(m, in, mon, &w);
        Controller c(sh);
        auto press = [&](Action ac) {
            auto v = c.key(7, true, ac);
            c.key(7, false, ac);
            return v;
        };
        CHECK(w.put_contact(Network::meshcore, "same", "Trail") &&
              w.put_contact(Network::meshtastic, "same", "Other"));
        CHECK(
            w.append_history(HistoryKind::received, Network::meshcore, "same", "retained RX") &&
            w.append_history(HistoryKind::queued, Network::meshcore, "same", "old queued") &&
            w.append_history(HistoryKind::received, Network::meshtastic, "same", "other network"));
        CHECK(sh.open(Screen::contacts) && press(Action::confirm) == ActionResult::accepted &&
              c.overlay() == Overlay::contact_actions && c.contact_action_current());
        CHECK(c.rotate(true) == ActionResult::accepted &&
              std::string_view(make_frame(sh, c, 0).lines[10].data()) ==
                  "Open retained conversation");
        CHECK(w.put_contact(Network::meshcore, "same", "Changed") && !c.contact_action_current() &&
              press(Action::select) == ActionResult::rejected && !sh.history_from_contact() &&
              !sh.contact_view_current());
        CHECK(c.rotate(true) == ActionResult::accepted &&
              press(Action::confirm) == ActionResult::accepted &&
              c.rotate(true) == ActionResult::accepted &&
              press(Action::select) == ActionResult::accepted);
        CHECK(sh.history_from_contact() && sh.history_matches_count() == 2 &&
              sh.history_scope_network() == Network::meshcore && sh.history_scope_peer() == "same");
        CHECK(press(Action::dismiss) == ActionResult::rejected &&
              c.rotate(true) == ActionResult::accepted &&
              sh.read_history()->kind == HistoryKind::queued &&
              press(Action::select) == ActionResult::rejected);
        CHECK(press(Action::confirm) == ActionResult::accepted &&
              sh.draft_network() == Network::meshcore && sh.destination() == "same" &&
              sh.text().empty() && m.pending() == 0 && !m.active_network());
        sh.discard();
        CHECK(sh.open(Screen::contacts) && press(Action::confirm) == ActionResult::accepted &&
              c.rotate(true) == ActionResult::accepted &&
              press(Action::select) == ActionResult::accepted);
        CHECK(w.remove_contact(Network::meshcore, "same") && !sh.history_contact_current() &&
              press(Action::confirm) == ActionResult::rejected &&
              press(Action::select) == ActionResult::rejected);
        CHECK(press(Action::back) == ActionResult::accepted &&
              sh.status().screen == Screen::contacts && c.focus_index() > w.contact_size() &&
              press(Action::select) == ActionResult::rejected);
        CHECK(c.rotate(true) == ActionResult::accepted && c.focus_index() == 0 &&
              press(Action::confirm) == ActionResult::accepted &&
              c.rotate(true) == ActionResult::accepted &&
              press(Action::select) == ActionResult::accepted && sh.history_matches_count() == 1 &&
              sh.read_history()->network == Network::meshtastic);
        CHECK(press(Action::back) == ActionResult::accepted && c.focus_index() == 0 &&
              press(Action::confirm) == ActionResult::accepted &&
              c.rotate(false) == ActionResult::accepted &&
              press(Action::select) == ActionResult::accepted && sh.renaming_contact());
        CHECK(press(Action::back) == ActionResult::accepted && m.pending() == 0 &&
              !c.workspace_save_requested());
        CHECK(w.put_contact(Network::meshcore, "empty", "Empty") &&
              c.rotate(true) == ActionResult::accepted &&
              c.rotate(true) == ActionResult::accepted &&
              press(Action::confirm) == ActionResult::accepted &&
              c.rotate(true) == ActionResult::accepted &&
              press(Action::select) == ActionResult::accepted && sh.history_matches_count() == 0 &&
              sh.history_contact_current());
        CHECK(press(Action::confirm) == ActionResult::accepted && sh.destination() == "empty" &&
              sh.text().empty() && m.pending() == 0);
        sh.discard();
        CHECK(sh.open(Screen::contacts));
        CHECK(sh.type('o') && sh.type('T') && sh.contact_matches_count() == 1 &&
              sh.contact_item_count() == 1 && sh.contact_index_at(0) == 0);
        CHECK(w.append_history(HistoryKind::received, Network::meshtastic, "same", "another RX") &&
              sh.contact_view_current());
        CHECK(press(Action::confirm) == ActionResult::accepted &&
              c.rotate(true) == ActionResult::accepted &&
              press(Action::select) == ActionResult::accepted && sh.history_from_contact());
        CHECK(press(Action::back) == ActionResult::accepted && sh.contact_query() == "oT" &&
              sh.contact_index_at(0) == 0);
        CHECK(w.remove_contact(Network::meshtastic, "same") && !sh.contact_view_current() &&
              press(Action::select) == ActionResult::rejected &&
              press(Action::dismiss) == ActionResult::rejected);
        CHECK(c.rotate(true) == ActionResult::rejected && sh.contact_view_current() &&
              sh.contact_item_count() == 0 && press(Action::select) == ActionResult::rejected);
        CHECK(sh.backspace() && sh.backspace() && sh.contact_item_count() == 2 &&
              sh.contact_index_at(0) == 0);
        CHECK(sh.type('z') && sh.contact_item_count() == 0 && !sh.contact_index_at(0));
        for (unsigned i = 1; i < 32; ++i)
            CHECK(sh.type('z'));
        CHECK(!sh.type('z') && sh.contact_query().size() == 32);
    }
    // Reopen only an explicitly reviewed matching conversation draft.
    {
        Adapter a(Network::meshtastic), b(Network::meshcore);
        MessagingService m(a, b);
        Inbox in;
        Port p;
        pager_monitor::Monitor mon(p, p);
        Workspace w;
        Shell sh(m, in, mon, &w);
        Controller c(sh);
        auto press = [&](Action ac) {
            auto v = c.key(7, true, ac);
            c.key(7, false, ac);
            return v;
        };
        CHECK(w.put_contact(Network::meshcore, "peer", "Trail") &&
              w.save_draft(Network::meshtastic, "peer", "wrong network"));
        CHECK(sh.open(Screen::contacts) && sh.open_contact_history(0) &&
              !sh.matching_conversation_draft() &&
              press(Action::resume_draft) == ActionResult::rejected);
        CHECK(w.save_draft(Network::meshcore, "other", "wrong peer") &&
              !sh.matching_conversation_draft());
        CHECK(w.save_draft(Network::meshcore, "peer", "unfinished message") &&
              sh.matching_conversation_draft());
        CHECK(press(Action::resume_draft) == ActionResult::accepted &&
              c.overlay() == Overlay::conversation_draft_review && c.conversation_draft_current());
        CHECK(std::string_view(make_frame(sh, c, 0).lines[9].data()) == "Cancel (safe)");
        CHECK(press(Action::select) == ActionResult::accepted && !sh.draft_network());
        CHECK(press(Action::resume_draft) == ActionResult::accepted &&
              c.rotate(true) == ActionResult::accepted);
        CHECK(w.save_draft(Network::meshcore, "peer", "changed draft") &&
              !c.conversation_draft_current() && press(Action::select) == ActionResult::rejected &&
              !sh.draft_network());
        CHECK(press(Action::resume_draft) == ActionResult::accepted &&
              c.rotate(true) == ActionResult::accepted);
        CHECK(w.append_history(HistoryKind::received, Network::meshcore, "peer",
                               "arrival during review") &&
              c.conversation_draft_current());
        CHECK(press(Action::select) == ActionResult::accepted);
        CHECK(sh.status().screen == Screen::compose && sh.field() == Field::body &&
              sh.destination() == "peer" && sh.text() == "changed draft" &&
              sh.draft_network() == Network::meshcore && m.pending() == 0 && !m.active_network() &&
              !c.workspace_save_requested());
        CHECK(w.draft()->body.view() == "changed draft");
        sh.discard();
        CHECK(in.receive(Network::meshcore, "peer", "hello") == Error::none &&
              sh.open(Screen::inbox) && sh.enter_sender_scope() && sh.open_sender_history());
        CHECK(press(Action::resume_draft) == ActionResult::accepted &&
              c.rotate(true) == ActionResult::accepted);
        c.storage_unavailable();
        CHECK(c.overlay() == Overlay::none && !sh.draft_network());
        CHECK(press(Action::resume_draft) == ActionResult::accepted &&
              c.rotate(true) == ActionResult::accepted);
        Workspace same = w;
        w = same;
        CHECK(!c.conversation_draft_current() && press(Action::select) == ActionResult::rejected);
        CHECK(press(Action::resume_draft) == ActionResult::accepted &&
              c.rotate(true) == ActionResult::accepted);
        c.sleep();
        CHECK(c.overlay() == Overlay::none && !sh.draft_network());
    }
    // A full bounded recorder never evicts existing messages; the visible
    // loss indicator remains available in a linked view and no-match filter.
    {
        Adapter a(Network::meshtastic), b(Network::meshcore);
        MessagingService m(a, b);
        Inbox in;
        Port p;
        pager_monitor::Monitor mon(p, p);
        Workspace w;
        Shell sh(m, in, mon, &w);
        Controller c(sh);
        w.set_recording(true);
        for (unsigned i = 0; i < history_capacity; ++i)
            CHECK(w.add_history(HistoryKind::received, Network::meshcore, "peer", "retained"));
        CHECK(w.put_contact(Network::meshcore, "peer", "Trail") && sh.open(Screen::contacts) &&
              sh.open_contact_history(0));
        CHECK(!w.add_history(HistoryKind::received, Network::meshcore, "peer", "overflow") &&
              w.dropped() == 1 && sh.read_history()->body.view() == "retained");
        CHECK(std::string_view(make_frame(sh, c, 0).lines[3].data()).find("FULL | Lost 1") !=
              std::string_view::npos);
        CHECK(sh.type('z') && !sh.read_history() &&
              std::string_view(make_frame(sh, c, 0).lines[3].data()).find("FULL | Lost 1") !=
                  std::string_view::npos);
        CHECK(w.history_size() == history_capacity && m.pending() == 0 &&
              sh.open(Screen::workspace));
        CHECK(std::string_view(make_frame(sh, c, 0).lines[6].data()).find("FULL 16/16 | Lost 1") !=
              std::string_view::npos);
    }
    // Explicit selected copy and deletion are separate from recording and disk.
    {
        Adapter a(Network::meshtastic), b(Network::meshcore);
        MessagingService m(a, b);
        Inbox in;
        Port p;
        pager_monitor::Monitor mon(p, p);
        Workspace w;
        Shell sh(m, in, mon, &w);
        Controller c(sh);
        auto press = [&](Action action) {
            const auto result = c.key(4, true, action);
            c.key(4, false, action);
            return result;
        };
        CHECK(in.receive(Network::meshcore, "same", "keep") == Error::none &&
              in.receive(Network::meshtastic, "same", "other") == Error::none &&
              sh.open(Screen::inbox));
        IncomingMessage msg{};
        CHECK(sh.read(msg));
        const auto original = msg.local_id;
        CHECK(press(Action::save_draft) == ActionResult::accepted && c.history_capture_current() &&
              c.overlay_focus() == 0);
        CHECK(press(Action::select) == ActionResult::accepted && w.history_size() == 0);
        CHECK(press(Action::save_draft) == ActionResult::accepted &&
              c.rotate(true) == ActionResult::accepted);
        CHECK(in.set_unread(original, false) && !c.history_capture_current() &&
              press(Action::select) == ActionResult::rejected && w.history_size() == 0);
        CHECK(in.set_unread(original, true) &&
              press(Action::save_draft) == ActionResult::accepted &&
              c.rotate(true) == ActionResult::accepted);
        CHECK(w.put_contact(Network::meshcore, "same", "label") && !c.history_capture_current() &&
              press(Action::select) == ActionResult::rejected);
        CHECK(press(Action::save_draft) == ActionResult::accepted &&
              c.rotate(true) == ActionResult::accepted &&
              press(Action::select) == ActionResult::accepted);
        CHECK(w.history_size() == 1 && !w.recording() && w.history(0)->body.view() == "keep" &&
              w.history(0)->network == Network::meshcore && in.find(original, msg) && msg.unread &&
              c.workspace_changes_pending() && !c.workspace_save_requested());
        CHECK(sh.browse_inbox(true) && press(Action::save_draft) == ActionResult::accepted &&
              c.rotate(true) == ActionResult::accepted &&
              press(Action::select) == ActionResult::accepted && w.history_size() == 2);
        CHECK(in.receive(Network::meshtastic, pki_fixture_label, "fixture",
                         IngressOrigin::public_pki_fixture) == Error::none &&
              sh.browse_inbox(true));
        CHECK(press(Action::save_draft) == ActionResult::accepted &&
              c.rotate(true) == ActionResult::accepted &&
              press(Action::select) == ActionResult::accepted &&
              w.history(2)->kind == HistoryKind::public_pki);
        CHECK(sh.open(Screen::history) && sh.read_history()->body.view() == "keep" &&
              press(Action::discard) == ActionResult::accepted &&
              sh.remove_kind() == RemoveKind::history_entry && c.focus_index() == 0);
        CHECK(press(Action::select) == ActionResult::accepted && w.history_size() == 3 &&
              sh.status().screen == Screen::history);
        CHECK(press(Action::discard) == ActionResult::accepted &&
              c.rotate(true) == ActionResult::accepted);
        CHECK(w.append_history(HistoryKind::received, Network::meshcore, "same", "arrived") &&
              !sh.remove_current() && press(Action::select) == ActionResult::rejected &&
              w.history_size() == 4);
        CHECK(press(Action::back) == ActionResult::accepted && sh.open(Screen::history) &&
              sh.enter_history_scope() && sh.history_matches_count() == 2);
        CHECK(press(Action::discard) == ActionResult::accepted &&
              c.rotate(true) == ActionResult::accepted &&
              press(Action::confirm) == ActionResult::accepted);
        CHECK(w.history_size() == 3 && w.history(0)->network == Network::meshtastic &&
              w.history(1)->kind == HistoryKind::public_pki && sh.history_scope() &&
              sh.read_history()->body.view() == "arrived" && in.pending() == 3 &&
              w.contact_size() == 1 && m.pending() == 0);
        CHECK(press(Action::discard) == ActionResult::accepted &&
              c.rotate(true) == ActionResult::accepted);
        c.sleep();
        CHECK(sh.status().screen == Screen::history && w.history_size() == 3);
        CHECK(press(Action::select) == ActionResult::consumed && sh.open(Screen::inbox));
        CHECK(press(Action::save_draft) == ActionResult::accepted &&
              c.rotate(true) == ActionResult::accepted);
        c.input_fault();
        CHECK(c.overlay() == Overlay::none && w.history_size() == 3 && c.recover_input(true));
        w.set_recording(true);
        while (w.history_size() < history_capacity)
            CHECK(w.append_history(HistoryKind::received, Network::meshcore, "fill", "row"));
        CHECK(!w.add_history(HistoryKind::received, Network::meshcore, "fill", "miss") &&
              w.dropped() == 1 && press(Action::save_draft) == ActionResult::rejected);
        CHECK(sh.open(Screen::history) && press(Action::discard) == ActionResult::accepted &&
              c.rotate(true) == ActionResult::accepted &&
              press(Action::confirm) == ActionResult::accepted && w.dropped() == 1 &&
              w.recording() && w.history_size() == history_capacity - 1);
        CHECK(!c.workspace_save_requested() && m.pending() == 0 && a.submissions == 0 &&
              b.submissions == 0);
    }
    // Independent network triage: navigation and reviewed actions remain exact.
    {
        Adapter mt2(Network::meshtastic), mc2(Network::meshcore);
        MessagingService service(mt2, mc2);
        Inbox in;
        Port io;
        pager_monitor::Monitor mon(io, io);
        Workspace ws;
        Shell sh(service, in, mon, &ws);
        Controller c(sh);
        auto key = [&](Action action, char ch = 0) {
            auto result = c.key(1, true, action, ch);
            c.key(1, false, action, ch);
            return result;
        };
        CHECK(in.receive(Network::meshtastic, "same", "keep mt") == Error::none &&
              in.receive(Network::meshcore, "same", "keep mc") == Error::none);
        CHECK(sh.open(Screen::inbox) && sh.inbox_matches() == 2 &&
              key(Action::control_center) == ActionResult::accepted &&
              c.rotate(false) == ActionResult::accepted && c.overlay_focus() == 7);
        CHECK(std::string_view(make_frame(sh, c, 0).lines[10].data()).find("View network: All") !=
              std::string_view::npos);
        CHECK(key(Action::select) == ActionResult::accepted && c.overlay() == Overlay::none &&
              sh.view_network() == Network::meshtastic && sh.inbox_matches() == 1);
        IncomingMessage msg{};
        CHECK(sh.read(msg) && msg.network == Network::meshtastic &&
              in.set_unread(msg.local_id, false));
        CHECK(sh.type('k') && sh.inbox_matches() == 1);
        const auto review = sh.review_inbox_cleanup();
        CHECK(review && review->count == 1);
        CHECK(in.receive(Network::meshcore, "other", "keep other") == Error::none &&
              sh.inbox_cleanup_current(*review));
        CHECK(key(Action::view_network) == ActionResult::accepted &&
              sh.view_network() == Network::meshcore && sh.inbox_matches() == 2 &&
              !sh.cleanup_inbox(*review));
        CHECK(sh.read(msg) && msg.network == Network::meshcore &&
              in.set_unread(msg.local_id, false));
        const auto cleanup = sh.review_inbox_cleanup();
        CHECK(cleanup && cleanup->count == 1 && sh.cleanup_inbox(*cleanup) && in.pending() == 2);
        CHECK(sh.enter_sender_scope() && !sh.cycle_view_network() && sh.leave_sender_scope());
        CHECK(sh.open(Screen::networks) && sh.select(Network::meshtastic) == Error::none);
        auto a = service.enqueue(Network::meshtastic, "same", "mt"),
             b = service.enqueue(Network::meshcore, "same", "mc");
        CHECK(a.error == Error::none && b.error == Error::none);
        CHECK(sh.open(Screen::outbox) && sh.outbox_count() == 2 &&
              key(Action::view_network) == ActionResult::accepted && sh.outbox_count() == 1);
        Message m{};
        CHECK(sh.read_outbox(m) && m.id == a.id && sh.review_outbox_cancel() &&
              !sh.cycle_view_network());
        Outcome o{};
        CHECK(service.pump(o) && !sh.confirm_outbox_cancel() && service.pending() == 1 &&
              !sh.read_outbox(m));
        CHECK(key(Action::character, 'r') == ActionResult::accepted &&
              sh.view_network() == Network::meshtastic && sh.tx_result_count() == 1);
        TerminalRecord t{};
        CHECK(sh.read_tx_result(t) && t.id == a.id &&
              key(Action::view_network) == ActionResult::accepted && sh.tx_result_count() == 0 &&
              !sh.read_tx_result(t));
        CHECK(key(Action::back) == ActionResult::accepted &&
              sh.view_network() == Network::meshcore && sh.read_outbox(m) && m.id == b.id);
        CHECK(ws.append_history(HistoryKind::received, Network::meshtastic, "same", "mt") &&
              ws.append_history(HistoryKind::received, Network::meshcore, "same", "mc"));
        CHECK(sh.open(Screen::history) && key(Action::view_network) == ActionResult::accepted &&
              sh.history_matches_count() == 1 && sh.read_history()->network == Network::meshtastic);
        CHECK(!sh.begin_remove(RemoveKind::history) && sh.enter_history_scope() &&
              !sh.cycle_view_network() && sh.leave_history_scope());
        CHECK(ws.put_contact(Network::meshtastic, "same", "MT label") &&
              ws.put_contact(Network::meshcore, "same", "MC label"));
        CHECK(sh.open(Screen::contacts) && sh.contact_item_count() == 3 &&
              key(Action::view_network) == ActionResult::accepted && sh.contact_item_count() == 1 &&
              sh.contact_index_at(0) == 0 && !sh.contact_index_at(1));
        CHECK(!sh.compose_contact(1) && !sh.begin_remove(RemoveKind::contact, 1) &&
              !sh.begin_contact_edit(1) && !sh.open_contact_history(1));
        CHECK(key(Action::view_network) == ActionResult::accepted && sh.contact_index_at(0) == 1 &&
              sh.open_contact_history(1) && sh.history_matches_count() == 1 &&
              sh.read_history()->network == Network::meshcore);
        CHECK(!sh.cycle_view_network() && sh.return_to_history_contact() == 0 &&
              sh.view_network() == Network::meshcore);
        CHECK(service.active_network() == Network::meshtastic && service.pending() == 1 &&
              mt2.submissions == 1 && mc2.submissions == 0 && !c.workspace_save_requested());
    }
    // Contextual conversation editing: fixed recipient, stable return, and
    // no automatic delivery, save, replay, or substitution of a stale row.
    {
        Adapter a(Network::meshtastic), b(Network::meshcore);
        MessagingService m(a, b);
        Inbox in;
        Port io;
        pager_monitor::Monitor mon(io, io);
        Workspace w;
        Shell sh(m, in, mon, &w);
        Controller c(sh);
        auto key = [&](Action action, char ch = 0) {
            auto result = c.key(1, true, action, ch);
            c.key(1, false, action, ch);
            return result;
        };
        CHECK(in.receive(Network::meshtastic, "same", "mt message") == Error::none &&
              in.receive(Network::meshcore, "same", "mc message") == Error::none);
        CHECK(sh.open(Screen::inbox) && sh.cycle_view_network() && sh.cycle_view_network() &&
              sh.type('m') && sh.enter_sender_scope());
        IncomingMessage row{};
        CHECK(sh.read(row) && row.network == Network::meshcore);
        const auto id = row.local_id;
        CHECK(key(Action::select) == ActionResult::accepted && sh.recipient_locked() &&
              sh.draft_return() == Screen::inbox && sh.destination() == "same" &&
              sh.draft_network() == Network::meshcore);
        CHECK(!sh.focus(Field::destination) && !sh.set_destination("other") && sh.text().empty());
        CHECK(std::string_view(make_frame(sh, c, 0).lines[3].data()).find("Locked recipient") !=
              std::string_view::npos);
        CHECK(key(Action::character, 'x') == ActionResult::accepted &&
              key(Action::back) == ActionResult::accepted && sh.draft_paused());
        CHECK(key(Action::resume_draft) == ActionResult::accepted && sh.recipient_locked() &&
              sh.draft_return() == Screen::inbox);
        CHECK(key(Action::select) == ActionResult::accepted &&
              key(Action::confirm) == ActionResult::accepted &&
              sh.status().screen == Screen::inbox && sh.sender_scope() && sh.read(row) &&
              row.local_id == id && row.unread);
        Message queued{};
        CHECK(m.queued_at(0, queued) && queued.network == Network::meshcore &&
              queued.destination.view() == "same" && queued.text.view() == "x" && m.pending() == 1);
        CHECK(key(Action::select) == ActionResult::accepted && in.remove(id, row));
        CHECK(key(Action::discard) == ActionResult::accepted &&
              c.rotate(true) == ActionResult::accepted &&
              key(Action::confirm) == ActionResult::accepted &&
              sh.status().screen == Screen::inbox && !sh.read(row));
        CHECK(sh.leave_sender_scope() && sh.open(Screen::contacts) &&
              w.put_contact(Network::meshcore, "same", "MC") &&
              w.put_contact(Network::meshtastic, "same", "MT"));
        sh.refresh_contact_view();
        CHECK(sh.compose_contact(1) && sh.recipient_locked() &&
              sh.draft_network() == Network::meshtastic);
        CHECK(w.remove_contact(Network::meshtastic, "same") &&
              key(Action::discard) == ActionResult::accepted &&
              c.rotate(true) == ActionResult::accepted &&
              key(Action::confirm) == ActionResult::accepted &&
              sh.status().screen == Screen::contacts && !sh.contact_view_current() &&
              !sh.contact_index_at(c.focus_index()));
        CHECK(sh.open(Screen::contacts) && sh.open_contact_history(0) &&
              sh.history_matches_count() == 0 && key(Action::confirm) == ActionResult::accepted &&
              sh.recipient_locked());
        w.set_recording(true);
        CHECK(sh.set_text("new") && key(Action::select) == ActionResult::accepted &&
              key(Action::confirm) == ActionResult::accepted && sh.history_from_contact() &&
              sh.read_history() && sh.read_history()->kind == HistoryKind::queued &&
              sh.read_history()->body.view() == "new");
        CHECK(key(Action::confirm) == ActionResult::accepted && sh.text().empty() &&
              sh.destination() == "same" && sh.draft_network() == Network::meshcore);
        CHECK(key(Action::back) == ActionResult::accepted && sh.open(Screen::inbox) &&
              sh.open(Screen::home) && key(Action::resume_draft) == ActionResult::accepted &&
              sh.recipient_locked() && !sh.draft_return());
        CHECK(!sh.set_destination("retarget") && key(Action::discard) == ActionResult::accepted &&
              c.rotate(true) == ActionResult::accepted &&
              key(Action::confirm) == ActionResult::accepted && sh.status().screen == Screen::home);
        CHECK(sh.compose(Network::meshtastic) && !sh.recipient_locked() &&
              sh.set_destination("editable"));
        sh.discard();
        CHECK(m.pending() == 2 && a.submissions == 0 && b.submissions == 0 && !m.active_network() &&
              !c.workspace_save_requested());
    }
    return meshable_test::summary("pager_shell");
}
