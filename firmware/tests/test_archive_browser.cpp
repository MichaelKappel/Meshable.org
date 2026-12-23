#include "app/frame.hpp"
#include <cstdlib>
#include <iostream>
#include <string>
#include "check.hpp"
using namespace meshable;
using namespace pager_app;
using namespace dualmesh;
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
    ServiceState service(DecodedMessage&) noexcept override { return ServiceState::idle; }
    unsigned starts{}, submits{};

private:
    Network n_;
};
class Power final : public pager_power::RegisterIo, public pager_gauge::WordReader {
public:
    bool read(std::uint8_t, std::uint8_t&) noexcept override { return false; }
    bool write(std::uint8_t, std::uint8_t) noexcept override { return false; }
    bool read(std::uint8_t, std::uint8_t&, std::uint8_t&) noexcept override { return false; }
};
static Workspace segment(unsigned s) {
    Workspace w;
    for (unsigned i = 0; i < history_capacity; ++i) {
        auto n = i % 2 ? Network::meshcore : Network::meshtastic;
        auto kind = i == 0   ? HistoryKind::public_pki
                    : i == 1 ? HistoryKind::public_group
                    : i == 2 ? HistoryKind::queued
                             : HistoryKind::received;
        const auto peer = i == 0   ? pki_fixture_label
                          : i == 1 ? group_fixture_label
                          : i == 3 ? "Peer"
                                   : "peer";
        CHECK(
            w.append_history(kind, n, peer, "Item " + std::to_string(s) + ":" + std::to_string(i)));
    }
    return w;
}
static void fill(ArchiveBrowser& a) {
    for (unsigned s = 0; s < shelf_segments; ++s)
        CHECK(a.append_segment(segment(s)));
    a.finish();
}
int main() {
    ArchiveBrowser a;
    CHECK(!a.ready() && !a.selected() && !a.filter({}, "") && !a.move(true) && !a.enter_scope());
    CHECK(!a.append_segment(Workspace{}));
    Workspace bad;
    CHECK(bad.append_history(HistoryKind::received, Network::meshcore, "peer", "\n"));
    CHECK(!a.append_segment(bad));
    const auto source = segment(0);
    CHECK(!a.append_segment_rows(2, [&](unsigned i, HistoryEntry& row) {
        row = *source.history(i);
        return i == 0;
    }));
    CHECK(!a.append_segment_rows(17, [&](unsigned, HistoryEntry&) {
        std::abort();
        return false;
    }));
    fill(a);
    CHECK(a.ready() && a.entries() == 128 && a.segments() == 8 && a.matches() == 128 &&
          a.position() == 1);
    CHECK(!a.append_segment(segment(0)));
    // Independent coordinate oracle across all entries, then cyclic moves.
    for (unsigned i = 0; i < 128; ++i) {
        const auto* row = a.selected();
        CHECK(row && row->segment == i / 16 && row->entry == i % 16 &&
              row->message.body.view() ==
                  "Item " + std::to_string(i / 16) + ":" + std::to_string(i % 16));
        CHECK(a.move(true));
    }
    CHECK(a.position() == 1 && a.move(false) && a.position() == 128);
    CHECK(a.filter(Network::meshtastic, "PEER") && a.matches() == 56);
    CHECK(a.filter(Network::meshcore, "ITEM 7:") && a.matches() == 8);
    CHECK(a.filter({}, "missing") && a.matches() == 0 && !a.selected() && !a.move(true));
    CHECK(a.filter({}, "Item 4:") && a.matches() == 16 && a.move(true));
    const auto selected = *a.selected();
    CHECK(selected.message.kind == HistoryKind::public_group);
    CHECK(a.enter_scope() && a.scoped() && a.matches() == 8 && a.network() == Network::meshcore &&
          !a.cycle_network() && !a.filter({}, ""));
    CHECK(a.type('7') && a.matches() == 1 && a.selected()->segment == 7 && a.erase() &&
          a.matches() == 8);
    CHECK(a.leave_scope() && a.position() == 2 && a.query() == "Item 4:" &&
          a.selected()->segment == 4 && a.selected()->entry == 1);
    CHECK(!a.filter(static_cast<Network>(255), "") && !a.filter({}, std::string(33, 'x')) &&
          !a.filter({}, "\n") && a.query() == "Item 4:");
    CHECK(a.filter({}, std::string(32, 'x')) && !a.type('x') && !a.type('\n'));
    for (unsigned i = 0; i < 32; ++i)
        CHECK(a.erase());
    CHECK(!a.erase() && a.matches() == 128);
    CHECK(a.cycle_network() && a.network() == Network::meshtastic && a.matches() == 64);
    CHECK(a.cycle_network() && a.network() == Network::meshcore && a.matches() == 64);
    CHECK(a.cycle_network() && !a.network() && a.matches() == 128);
    // Case-insensitive text filtering is not case-folded peer identity.
    CHECK(a.filter(Network::meshcore, "peer") && a.matches() == 56 &&
          a.selected()->message.peer.view() == "Peer");
    CHECK(a.enter_scope() && a.matches() == 8 && a.leave_scope());
    CHECK(a.filter(Network::meshtastic, "peer") &&
          a.selected()->message.kind == HistoryKind::queued);
    CHECK(a.enter_scope() && a.matches() == 8 && a.leave_scope() && a.filter({}, ""));
    // UI uses the same frozen model, never live history or a reply/TX route.
    Radio mt(Network::meshtastic), mc(Network::meshcore);
    MessagingService service(mt, mc);
    Inbox inbox;
    Power power;
    pager_monitor::Monitor monitor(power, power);
    Workspace w;
    Shell shell(service, inbox, monitor, &w);
    Controller c(shell, true);
    auto tap = [&](Action k) {
        const auto r = c.key(1, true, k);
        c.key(1, false, k);
        return r;
    };
    using R = ActionResult;
    CHECK(w.append_history(HistoryKind::received, Network::meshcore, "live", "unrelated"));
    const auto rev = w.revision();
    CHECK(!shell.open(Screen::archive_shelf) && shell.open_archive(a));
    CHECK(!shell.open_archive(a));
    CHECK(std::string_view(make_frame(shell, c, 0).lines[2].data()) ==
          "Disk shelf snapshot | read-only, public test");
    CHECK(tap(Action::dismiss) == R::rejected && tap(Action::discard) == R::rejected &&
          tap(Action::save_draft) == R::rejected && !shell.draft_network());
    CHECK(tap(Action::select) == R::accepted && a.network() == Network::meshtastic &&
          tap(Action::confirm) == R::accepted && a.scoped());
    CHECK(tap(Action::back) == R::accepted && !a.scoped() && a.ready());
    CHECK(tap(Action::back) == R::accepted && !a.ready() &&
          shell.status().screen == Screen::workspace);
    CHECK(w.matches_revision(rev) && !service.pending() && !mt.starts && !mc.starts);
    fill(a);
    CHECK(shell.open_archive(a));
    c.sleep();
    CHECK(!a.ready() && shell.status().screen == Screen::workspace &&
          make_frame(shell, c, 0).blank);
    CHECK(tap(Action::select) == R::consumed);
    fill(a);
    CHECK(shell.open_archive(a));
    c.input_fault();
    CHECK(!a.ready() && c.recover_input(true));
    fill(a);
    CHECK(shell.open_archive(a));
    c.storage_unavailable();
    CHECK(!a.ready());
    fill(a);
    CHECK(shell.open_archive(a));
    CHECK(shell.compose(Network::meshcore) && !a.ready());
    shell.discard();
    fill(a);
    CHECK(shell.open_archive(a));
    CHECK(shell.reviewed_network(shell.network_revision(), Network::meshcore) == Error::none &&
          !a.ready());
    CHECK(!shell.open_archive(a));
    CHECK(service.shutdown() == Error::none);
    fill(a);
    CHECK(shell.open_archive(a));
    CHECK(service.activate(Network::meshtastic) == Error::none && !shell.archive_view());
    c.tick(0);
    CHECK(!a.ready() && service.shutdown() == Error::none);
    fill(a);
    CHECK(shell.open_archive(a));
    CHECK(shell.open(Screen::home) && !a.ready());
    a.finish();
    CHECK(shell.open_archive(a) && !a.selected() &&
          std::string_view(make_frame(shell, c, 0).lines[5].data()) == "No matching entries");
    shell.close_archive();
    // Menu is capability-gated; capture is a request, not disk I/O inside key handling.
    CHECK(shell.open(Screen::workspace) && c.workspace_item_count() == 8 &&
          std::string_view(make_frame(shell, c, 0).lines[10].data()).find("Browse disk shelf") !=
              std::string_view::npos);
    for (unsigned i = 0; i < 8 && c.focus_index() != 7; ++i)
        CHECK(c.rotate(true) == R::accepted);
    CHECK(c.focus_index() == 7 && tap(Action::select) == R::accepted && c.archive_request());
    auto first = *c.archive_request();
    CHECK(c.archive_request_current(first) && !a.ready() &&
          shell.status().screen == Screen::workspace);
    CHECK(c.rotate(true) == R::accepted && !c.archive_request() &&
          !c.finish_archive_browse(first, a, true));
    CHECK(c.request_archive_browse());
    auto next = *c.archive_request();
    CHECK(next.id != first.id && !c.finish_archive_browse(first, a, true) &&
          c.archive_request_current(next));
    fill(a);
    CHECK(c.finish_archive_browse(next, a, true) &&
          shell.status().screen == Screen::archive_shelf && !c.archive_request() &&
          !c.finish_archive_browse(next, a, true));
    CHECK(tap(Action::back) == R::accepted && !a.ready());
    CHECK(c.request_archive_browse());
    auto failed = *c.archive_request();
    CHECK(!c.finish_archive_browse(failed, a, false) && !c.archive_request());
    CHECK(c.request_archive_browse());
    auto stale = *c.archive_request();
    CHECK(service.activate(Network::meshcore) == Error::none && service.shutdown() == Error::none &&
          !c.archive_request_current(stale) && !c.finish_archive_browse(stale, a, true));
    CHECK(c.request_archive_browse());
    c.sleep();
    CHECK(!c.archive_request() && tap(Action::select) == R::consumed);
    CHECK(c.request_archive_browse());
    c.storage_unavailable();
    CHECK(!c.archive_request());
    Controller unbound(shell);
    CHECK(unbound.workspace_item_count() == 7 && !unbound.request_archive_browse());
    CHECK(w.matches_revision(rev) && !service.pending() && !mt.submits && !mc.submits);
    std::cout
        << "Archive browser: 128 coordinate oracle, indexed filter and exact kind/network/peer "
           "scope, UI navigation, lifecycle clearing and no reply/delete/TX passed; model bytes="
        << sizeof(ArchiveBrowser) << '\n';
    return meshable_test::summary("archive_browser");
}
