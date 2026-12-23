// A real Linux shelf behind a deterministic task rendezvous. No hardware.
#include "archive_shelf.hpp"
#include "storage/storage_worker.hpp"
#include "storage_executor.hpp"
#include "app/runtime.hpp"
#include "app/frame.hpp"
#include <condition_variable>
#include <mutex>
#include <thread>
#include <cstdlib>
#include <iostream>
#include "check.hpp"
using namespace meshable;
using namespace pager_app;
using namespace pager_storage;
using namespace dualmesh;
namespace fs = std::filesystem;
class Gate {
public:
    void arm() {
        std::lock_guard<std::mutex> lock(m_);
        armed_ = true;
        entered_ = released_ = false;
    }
    void visit() {
        std::unique_lock<std::mutex> lock(m_);
        if (!armed_) return;
        armed_ = false;
        entered_ = true;
        cv_.notify_all();
        cv_.wait(lock, [&] { return released_; });
    }
    void wait() {
        std::unique_lock<std::mutex> lock(m_);
        CHECK(cv_.wait_for(lock, std::chrono::seconds(5), [&] { return entered_; }));
    }
    void release() {
        std::lock_guard<std::mutex> lock(m_);
        released_ = true;
        cv_.notify_all();
    }

private:
    std::mutex m_;
    std::condition_variable cv_;
    bool armed_{}, entered_{}, released_{};
};
class GatedArchive final : public ArchiveCapturePort {
public:
    explicit GatedArchive(ArchiveCapturePort& shelf) : shelf_(shelf) {}
    ArchiveRead capture_closed(ArchiveBrowser& b) noexcept override {
        ++calls;
        before.visit();
        const auto result = shelf_.capture_closed(b);
        after.visit();
        return result;
    }
    ArchiveSeal seal_history(const Workspace& w) noexcept override {
        ++seals;
        CHECK(w.history_size() && !w.contact_size() && !w.draft() && !w.recording());
        before.visit();
        const auto result = shelf_.seal_history(w);
        after.visit();
        return result;
    }
    Gate before, after;
    unsigned calls{}, seals{};

private:
    ArchiveCapturePort& shelf_;
};
class Radio final : public IProtocol {
public:
    explicit Radio(Network n) : n_(n) {}
    Network network() const noexcept override { return n_; }
    bool start() noexcept override { return true; }
    bool stop() noexcept override { return true; }
    Error submit(const Message&) noexcept override {
        ++submits;
        return Error::none;
    }
    ServiceState service(DecodedMessage& d) noexcept override {
        ++ticks;
        if (!rx) return ServiceState::idle;
        rx = false;
        d.sender.assign("peer");
        d.text.assign("during archive capture");
        return ServiceState::received;
    }
    bool rx{};
    unsigned ticks{}, submits{};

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
static int seal_contract() {
    char tmp[] = "/tmp/meshable-seal-task-XXXXXX";
    CHECK(::mkdtemp(tmp));
    const fs::path base(tmp), root = base / "state", old = base / "old";
    struct Cleanup {
        fs::path p;
        ~Cleanup() {
            std::error_code ec;
            fs::remove_all(p, ec);
        }
    } cleanup{base};
    CHECK(fs::create_directory(root));
    simulator::MountedDirectory owner(root);
    CHECK(owner.ready());
    SessionAccess access(owner, owner.identity());
    simulator::archive::Shelf shelf(owner, access);
    GatedArchive port(shelf);
    ArchiveBrowser browser;
    Radio mt(Network::meshtastic), mc(Network::meshcore);
    MessagingService messages(mt, mc);
    Inbox inbox;
    Power power;
    Alert alert;
    pager_monitor::Monitor monitor(power, power);
    Workspace live;
    live.set_recording(true);
    CHECK(
        live.append_history(HistoryKind::received, Network::meshcore, "peer", "original snapshot"));
    CHECK(live.put_contact(Network::meshcore, "contact", "never export"));
    CHECK(live.save_draft(Network::meshtastic, "draft", "never export"));
    Shell shell(messages, inbox, monitor, &live);
    Controller c(shell, true);
    Runtime runtime(shell, c, messages, inbox, alert);
    StorageWorker worker(nullptr, nullptr, &port, &browser, &access);
    using Phase = StorageWorker::Phase;
    auto tap = [&](Action a) {
        const auto r = c.key(1, true, a);
        c.key(1, false, a);
        return r;
    };
    CHECK(shell.open(Screen::workspace));
    for (unsigned i = 0; i < 7; ++i)
        CHECK(c.rotate(true) == ActionResult::accepted);
    CHECK(tap(Action::confirm) == ActionResult::accepted &&
          c.overlay() == Overlay::archive_seal_review && c.overlay_focus() == 0);
    CHECK(tap(Action::confirm) == ActionResult::rejected && !c.archive_request());
    CHECK(tap(Action::select) == ActionResult::accepted && c.overlay() == Overlay::none &&
          !c.archive_request());
    CHECK(tap(Action::confirm) == ActionResult::accepted &&
          c.rotate(true) == ActionResult::accepted);
    CHECK(live.append_history(HistoryKind::received, Network::meshcore, "peer",
                              "changed during review"));
    CHECK(tap(Action::confirm) == ActionResult::rejected && !c.archive_request() &&
          c.overlay() == Overlay::none);
    CHECK(tap(Action::confirm) == ActionResult::accepted &&
          c.rotate(true) == ActionResult::accepted &&
          tap(Action::confirm) == ActionResult::accepted && c.archive_request()->seal &&
          worker.capture(c));
    CHECK(live.append_history(HistoryKind::received, Network::meshcore, "peer",
                              "changed before dispatch"));
    CHECK(worker.dispatch(c));
    auto result = worker.publish(c);
    CHECK(result && !result->verified && !result->published &&
          result->seal == ArchiveSeal::canceled && !port.seals && fs::is_empty(root));
    CHECK(c.request_archive_seal() && worker.capture(c) && worker.authorize(c));
    const auto revoked = *worker.authorized_ticket();
    CHECK(worker.discard() && !worker.execute(revoked));
    c.storage_unavailable();
    CHECK(!port.seals && fs::is_empty(root));
    CHECK(c.request_archive_seal() && worker.capture(c) && worker.authorize(c));
    const auto ticket = *worker.authorized_ticket();
    port.before.arm();
    port.after.arm();
    simulator::StorageExecutor executor(worker);
    CHECK(executor.launch(ticket));
    port.before.wait();
    CHECK(worker.phase() == Phase::executing && !worker.execute(ticket) && !worker.publish(c));
    CHECK(messages.activate(Network::meshcore) == Error::none);
    c.sleep();
    mc.rx = true;
    CHECK(runtime.tick(1).receive_error == Error::none);
    for (unsigned i = 2; i <= 100; ++i)
        runtime.tick(i);
    CHECK(!c.awake() && live.history_size() == 4 && alert.requests == 1 && mc.ticks == 100);
    port.before.release();
    port.after.wait();
    CHECK(!worker.publish(c));
    port.after.release();
    CHECK(executor.wait_and_collect()->executed);
    CHECK(owner.poll());
    result = worker.publish(c);
    CHECK(result && !result->published && result->verified && result->seal == ArchiveSeal::ok &&
          c.last_archive_seal()->result == ArchiveSeal::ok && !c.last_archive_seal()->current &&
          live.history_size() == 4 && c.workspace_changes_pending());
    CHECK(shelf.capture_closed(browser) == ArchiveRead::verified && browser.entries() == 3);
    CHECK(browser.filter({}, "during archive capture") && browser.matches() == 0);
    browser.close();
    CHECK(messages.shutdown() == Error::none && tap(Action::select) == ActionResult::consumed &&
          c.awake());
    CHECK(c.request_archive_seal() && worker.capture(c) && worker.dispatch(c));
    result = worker.publish(c);
    CHECK(result && result->published && result->verified && live.history_size() == 4 &&
          c.workspace_changes_pending());
    CHECK(c.request_archive_seal() && worker.capture(c) && worker.dispatch(c));
    result = worker.publish(c);
    CHECK(result && result->published && !result->verified &&
          result->seal == ArchiveSeal::duplicate);
    CHECK(shelf.capture_closed(browser) == ArchiveRead::verified && browser.entries() == 7);
    browser.close();
    CHECK(live.append_history(HistoryKind::received, Network::meshcore, "peer", "third snapshot"));
    CHECK(c.request_archive_seal() && worker.capture(c) && worker.authorize(c));
    port.after.arm();
    const auto moved = *worker.authorized_ticket();
    CHECK(executor.launch(moved));
    port.after.wait();
    fs::rename(root, old);
    CHECK(fs::create_directory(root));
    port.after.release();
    CHECK(executor.wait_and_collect()->executed);
    CHECK(!worker.publish(c) && worker.retired() && c.storage_retired() && !owner.ready() &&
          !c.last_archive_seal() && fs::is_empty(root) &&
          fs::exists(old / simulator::MountedDirectory::archive_leaves[2]));
    CHECK(live.history_size() == 5 && live.contact_size() == 1 && live.draft() && !mt.submits &&
          !mc.submits);
    std::cout << "Archive seal task: persistent executor, cancel-first review, stale revision, "
                 "revocation, exact history-only snapshot, 100 RX ticks, no undo/clear, duplicate "
                 "and media replacement passed\n";
    return 0;
}
int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--seal") return seal_contract();
    CHECK(argc == 1);
    char tmp[] = "/tmp/meshable-archive-task-XXXXXX";
    CHECK(::mkdtemp(tmp));
    const fs::path base(tmp), root = base / "state", old = base / "old";
    struct Cleanup {
        fs::path p;
        ~Cleanup() {
            std::error_code ec;
            fs::remove_all(p, ec);
        }
    } cleanup{base};
    CHECK(fs::create_directory(root));
    simulator::MountedDirectory owner(root);
    CHECK(owner.ready());
    SessionAccess access(owner, owner.identity());
    simulator::archive::Shelf shelf(owner, access);
    GatedArchive port(shelf);
    ArchiveBrowser browser;
    CHECK(shelf.capture_closed(browser) == ArchiveRead::empty && browser.ready() &&
          !browser.entries());
    browser.close();
    Workspace source;
    for (unsigned i = 0; i < shelf_segments; ++i) {
        source.reset();
        for (unsigned j = 0; j < history_capacity; ++j)
            CHECK(source.append_history(HistoryKind::received, Network::meshcore, "peer",
                                        std::to_string(i) + ":" + std::to_string(j)));
        CHECK(shelf.seal(source) == simulator::archive::Status::ok);
    }
    Radio mt(Network::meshtastic), mc(Network::meshcore);
    MessagingService messages(mt, mc);
    Inbox inbox;
    Power power;
    Alert alert;
    pager_monitor::Monitor monitor(power, power);
    Workspace live;
    live.set_recording(true);
    Shell shell(messages, inbox, monitor, &live);
    Controller c(shell, true);
    Runtime runtime(shell, c, messages, inbox, alert);
    StorageWorker worker(nullptr, nullptr, &port, &browser, &access);
    using Phase = StorageWorker::Phase;
    CHECK(shell.open(Screen::workspace));
    // Direct away/back invalidates even when final screen equals original.
    CHECK(c.request_archive_browse() && worker.capture(c));
    const auto stale = *c.archive_request();
    CHECK(shell.open(Screen::home) && shell.open(Screen::workspace) &&
          !c.archive_request_current(stale));
    CHECK(worker.dispatch(c) && !worker.authorized_ticket());
    auto result = worker.publish(c);
    CHECK(result && !result->published && !browser.ready() && !port.calls && !c.archive_request());
    // A revoked ticket cannot capture, and a later ticket cannot be stolen.
    CHECK(c.request_archive_browse() && worker.capture(c) && worker.authorize(c));
    const auto revoked = *worker.authorized_ticket();
    c.storage_unavailable();
    CHECK(worker.discard() && !worker.execute(revoked) && !browser.ready());
    CHECK(c.request_archive_browse() && worker.capture(c) && worker.authorize(c));
    const auto ticket = *worker.authorized_ticket();
    CHECK(ticket > revoked && !worker.execute(revoked));
    port.before.arm();
    port.after.arm();
    simulator::StorageExecutor executor(worker);
    CHECK(executor.launch(ticket));
    port.before.wait();
    CHECK(worker.phase() == Phase::executing && !worker.publish(c) && !worker.execute(ticket) &&
          !worker.capture(c) && !shell.archive_view());
    CHECK(std::string_view(make_frame(shell, c, 0).lines[11].data()).find("capture pending") !=
          std::string_view::npos);
    // Active networking and screen-off service while the capture is outstanding.
    CHECK(messages.activate(Network::meshcore) == Error::none);
    c.sleep();
    mc.rx = true;
    CHECK(runtime.tick(1).receive_error == Error::none);
    for (unsigned i = 2; i <= 100; ++i)
        runtime.tick(i);
    CHECK(!c.awake() && alert.requests == 1 && alert.services == 100 && mc.ticks == 100 &&
          live.history_size() == 1);
    port.before.release();
    port.after.wait();
    CHECK(!shell.archive_view() && !worker.publish(c));
    port.after.release();
    CHECK(executor.wait_and_collect()->executed);
    result = worker.publish(c);
    CHECK(result && !result->published && !result->verified && !browser.ready() &&
          !worker.execute(ticket) && !c.archive_request());
    CHECK(messages.shutdown() == Error::none);
    CHECK(c.key(1, true, Action::select) == ActionResult::consumed);
    c.key(1, false, Action::select);
    CHECK(c.awake());
    // Successful threaded capture publishes only after join and exact validation.
    CHECK(shell.open(Screen::workspace) && c.request_archive_browse() && worker.capture(c) &&
          worker.authorize(c));
    const auto good = *worker.authorized_ticket();
    port.after.arm();
    CHECK(executor.launch(good));
    port.after.wait();
    CHECK(!shell.archive_view() && !worker.publish(c));
    port.after.release();
    CHECK(executor.wait_and_collect()->executed);
    CHECK(owner.poll());
    result = worker.publish(c);
    CHECK(result && result->published && result->verified &&
          result->archive == ArchiveRead::verified && shell.archive_view() == &browser &&
          browser.entries() == 128);
    CHECK(browser.filter({}, "7:15") && browser.matches() == 1 &&
          browser.selected()->segment == 7 && browser.selected()->entry == 15);
    shell.close_archive();
    CHECK(!browser.ready() && live.history_size() == 1 && !mt.submits && !mc.submits);
    // Capture succeeded on old directory but media lost before publication.
    CHECK(c.request_archive_browse() && worker.capture(c) && worker.authorize(c));
    const auto moved = *worker.authorized_ticket();
    port.after.arm();
    CHECK(executor.launch(moved));
    port.after.wait();
    fs::rename(root, old);
    CHECK(fs::create_directory(root));
    port.after.release();
    CHECK(executor.wait_and_collect()->executed);
    CHECK(!worker.publish(c) && worker.retired() && c.storage_retired() && !owner.ready() &&
          !browser.ready() && !shell.archive_view() && fs::is_empty(root));
    // A missing optional port cannot leave a stuck browse request.
    StorageWorker unbound(nullptr, nullptr);
    Controller another(shell, true);
    CHECK(another.request_archive_browse() && !unbound.capture(another) &&
          !another.archive_request());
    CHECK(live.history_size() == 1 && alert.requests == 1 && !mt.submits && !mc.submits);
    std::cout << "Archive task: persistent executor, streamed 128 entries; stale screen/revoked "
                 "ticket; 100 ticks; checked publication and media replacement; no replay\n";
    return meshable_test::summary("archive_task");
}
