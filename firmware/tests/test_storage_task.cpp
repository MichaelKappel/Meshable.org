// Real Linux filesystem, deterministic rendezvous at existing VFS operations.
// The only concurrent application access is to the owned mailbox/controller.
#include "../../simulator/mounted_state.hpp"
#include "storage/storage_worker.hpp"
#include "../native-idf/main/idf_storage_dispatch.hpp"
#include "../../simulator/storage_executor.hpp"
#include "app/runtime.hpp"
#include <condition_variable>
#include <mutex>
#include <thread>
#include <cstdlib>
#include <iostream>
#include <fstream>
#include <iterator>
#include "check.hpp"
using namespace dualmesh;
using namespace meshable;
using namespace pager_app;
using namespace pager_storage;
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
template <class Port, class Blob>
class GatedSlots final : public Port {
public:
    explicit GatedSlots(Port& inner) : inner_(inner) {}
    bool begin() noexcept override { return inner_.begin(); }
    bool end() noexcept override { return inner_.end(); }
    SlotState read(unsigned slot, Blob& blob) noexcept override {
        read_gate.visit();
        return inner_.read(slot, blob);
    }
    bool replace(unsigned slot, const Blob& blob) noexcept override {
        write_gate.visit();
        return inner_.replace(slot, blob);
    }
    void commit_uncertain() noexcept override { inner_.commit_uncertain(); }
    Gate read_gate, write_gate;

private:
    Port& inner_;
};
class Radio final : public IProtocol {
public:
    explicit Radio(Network n) : n_(n) {}
    Network network() const noexcept override { return n_; }
    bool start() noexcept override { return true; }
    bool stop() noexcept override { return true; }
    Error submit(const Message&) noexcept override { return Error::none; }
    ServiceState service(DecodedMessage& d) noexcept override {
        ++ticks;
        if (!rx) return ServiceState::idle;
        rx = false;
        d.sender.assign("peer");
        d.text.assign("during blocked write");
        return ServiceState::received;
    }
    bool rx{};
    unsigned ticks{};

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
int main() {
    char tmp[] = "/tmp/meshable-task-XXXXXX";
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
    VfsSdSlots pref_slots(access, 1, owner.path());
    VfsWorkspaceSlots work_slots(access, 1, owner.path());
    GatedSlots<SlotIo, Record> ps(pref_slots);
    GatedSlots<WorkspaceSlots, WorkspaceRecord> ws(work_slots);
    SdSettings prefs(ps);
    SdWorkspace disk(ws);
    Radio mt(Network::meshtastic), mc(Network::meshcore);
    MessagingService messages(mt, mc);
    Inbox inbox;
    Power power;
    Alert alert;
    pager_monitor::Monitor monitor(power, power);
    Workspace w;
    Shell shell(messages, inbox, monitor, &w);
    Controller c(shell);
    Runtime runtime(shell, c, messages, inbox, alert);
    StorageWorker worker(&prefs, &disk, nullptr, nullptr, &access);
    using Phase = StorageWorker::Phase;
    CHECK(!c.settings().load(prefs) && c.settings().status() == SettingsStatus::missing);
    CHECK(disk.load(w) == StorageRead::missing);
    c.workspace_loaded(StorageRead::missing);
    CHECK(!worker.execute(1) && !worker.authorize(c) && !worker.publish(c));
    // Exercise the actual portable task boundary before starting the persistent
    // host executor. A revoked offer still requires an exact return, and an old
    // notification cannot consume the new ticket. No media write on revocation.
    TaskHandoff handoff(worker);
    CHECK(c.settings().request_save() && worker.capture(c) && worker.authorize(c));
    const auto old_ticket = *worker.authorized_ticket();
    CHECK(!handoff.offer(0) && !handoff.offer(old_ticket + 1) && handoff.offer(old_ticket) &&
          !handoff.offer(old_ticket));
    CHECK(handoff.outstanding() && handoff.offered() == old_ticket && !handoff.returned() &&
          !handoff.collect() && !worker.execute(old_ticket));
    c.storage_unavailable();
    CHECK(worker.discard() && !fs::exists(root / "meshable-prefs-a.bin"));
    CHECK(c.settings().request_load() && !worker.capture(c));
    CHECK(!handoff.execute(old_ticket + 1) && handoff.execute(old_ticket) && handoff.returned() &&
          handoff.outstanding());
    const auto retired = handoff.collect();
    CHECK(retired && retired->ticket == old_ticket && !retired->executed &&
          !handoff.outstanding() && !handoff.collect());
    CHECK(worker.capture(c) && worker.authorize(c));
    const auto next_ticket = *worker.authorized_ticket();
    CHECK(next_ticket > old_ticket && handoff.offer(next_ticket));
    CHECK(!handoff.execute(old_ticket) && handoff.execute(next_ticket) &&
          !handoff.execute(next_ticket));
    CHECK(handoff.outstanding() && handoff.returned() && worker.phase() == Phase::completed &&
          !worker.publish(c) && !worker.capture(c));
    const auto returned = handoff.collect();
    CHECK(returned && returned->executed && returned->ticket == next_ticket);
    const auto loaded = worker.publish(c);
    CHECK(loaded && loaded->published && !loaded->verified &&
          !fs::exists(root / "meshable-prefs-a.bin"));
    // A revoked authorization cannot write even when the executor runs later.
    CHECK(c.settings().request_save() && worker.capture(c) && !worker.execute(1) &&
          worker.authorize(c) && worker.phase() == Phase::authorized);
    const auto revoked = *worker.authorized_ticket();
    c.storage_unavailable();
    CHECK(worker.discard() && !worker.execute(revoked) && worker.phase() == Phase::idle &&
          !fs::exists(root / "meshable-prefs-a.bin"));
    CHECK(!c.settings().load(prefs) && c.settings().status() == SettingsStatus::missing);
    CHECK(disk.load(w) == StorageRead::missing);
    c.workspace_loaded(StorageRead::missing);
    auto state = c.settings().value();
    state.volume = 80;
    CHECK(c.settings().replace(state) && c.settings().request_save() && worker.capture(c) &&
          worker.dispatch(c) && worker.publish(c)->verified);
    // Explicitly stall within the real workspace VFS transaction. Controller
    // service, RX and alert activity are not merely between completed operations.
    w.set_recording(true);
    CHECK(c.request_workspace_save() && worker.capture(c) && worker.authorize(c));
    const auto first = *worker.authorized_ticket();
    CHECK(first > revoked && !worker.execute(revoked) && !worker.execute(0) &&
          !worker.execute(UINT32_MAX) && worker.phase() == Phase::authorized);
    ws.write_gate.arm();
    simulator::StorageExecutor executor(worker);
    CHECK(executor.launch(first) && !executor.launch(first));
    ws.write_gate.wait();
    CHECK(executor.outstanding() && !executor.returned());
    CHECK(worker.phase() == Phase::executing && !worker.execute(first) && !worker.capture(c) &&
          !worker.dispatch(c) && !worker.publish(c));
    CHECK(messages.activate(Network::meshcore) == Error::none);
    c.sleep();
    mc.rx = true;
    CHECK(runtime.tick(1).receive_error == Error::none);
    for (unsigned i = 2; i <= 100; ++i)
        runtime.tick(i);
    CHECK(!c.awake() && alert.requests == 1 && alert.services == 100 && mc.ticks == 100 &&
          w.history_size() == 1 && c.workspace_changes_pending());
    ws.write_gate.release();
    const auto first_return = executor.wait_and_collect();
    CHECK(first_return && first_return->ticket == first && first_return->executed &&
          !executor.outstanding() && worker.phase() == Phase::completed);
    auto done = worker.publish(c);
    CHECK(done && done->verified && c.workspace_changes_pending());
    Workspace saved;
    CHECK(disk.load(saved) == StorageRead::ok && saved.recording() && saved.history_size() == 0);
    CHECK(c.request_workspace_save() && worker.capture(c) && worker.dispatch(c) &&
          worker.publish(c)->verified && !c.workspace_changes_pending());
    CHECK(disk.load(saved) == StorageRead::ok && saved.history_size() == 1);
    // Stale settings load in flight: newer RAM and request survive; discarded
    // observation does not authorize the later save.
    CHECK(c.settings().request_load() && worker.capture(c) && worker.authorize(c));
    const auto second = *worker.authorized_ticket();
    CHECK(second > first && !worker.execute(first));
    ps.read_gate.arm();
    CHECK(!executor.launch(first) && executor.launch(second));
    ps.read_gate.wait();
    state.volume = 40;
    CHECK(c.settings().replace(state) && c.settings().request_save());
    ps.read_gate.release();
    const auto second_return = executor.wait_and_collect();
    CHECK(second_return && second_return->ticket == second && second_return->executed);
    done = worker.publish(c);
    CHECK(done && !done->published && c.settings().value().volume == 40 &&
          c.settings().changes_pending());
    CHECK(worker.capture(c) && worker.dispatch(c) && !worker.publish(c)->verified);
    CHECK(c.settings().request_load() && worker.capture(c) && worker.dispatch(c) &&
          worker.publish(c)->verified && c.settings().value().volume == 80);
    // Same-pair recheck runs on the existing executor without touching RAM.
    // A later edit while its read is blocked suppresses completion/authority.
    CHECK(c.settings().request_revalidation() && worker.capture(c) && worker.authorize(c));
    const auto verify_ticket = *worker.authorized_ticket();
    ps.read_gate.arm();
    CHECK(executor.launch(verify_ticket));
    ps.read_gate.wait();
    state = c.settings().value();
    state.volume = 20;
    CHECK(c.settings().replace(state));
    ps.read_gate.release();
    const auto verify_return = executor.wait_and_collect();
    CHECK(verify_return && verify_return->ticket == verify_ticket && verify_return->executed);
    done = worker.publish(c);
    CHECK(done && !done->published && c.settings().changes_pending() &&
          c.settings().value().volume == 20);
    CHECK(c.settings().request_save() && worker.capture(c) && worker.dispatch(c) &&
          !worker.publish(c)->verified);
    CHECK(c.settings().request_revalidation() && worker.capture(c) && worker.authorize(c));
    const auto recheck = *worker.authorized_ticket();
    CHECK(executor.launch(recheck));
    const auto recheck_return = executor.wait_and_collect();
    CHECK(recheck_return && recheck_return->ticket == recheck && recheck_return->executed);
    done = worker.publish(c);
    CHECK(done && done->verified && done->baseline == BaselineCheck::matched &&
          c.settings().changes_pending() && c.settings().value().volume == 20);
    CHECK(c.settings().request_save() && worker.capture(c) && worker.dispatch(c) &&
          worker.publish(c)->verified && !c.settings().changes_pending());
    // Competing cancellation/acquisition on actual settings A/B files. Both
    // linearizations are legal: a revoked ticket writes nothing, an acquired
    // ticket may commit its owned snapshot, but neither publishes stale RAM.
    std::thread task;
    unsigned acquired = 0, revoked_races = 0;
    for (unsigned i = 0; i < 128; ++i) {
        CHECK(c.settings().load(prefs));
        const auto before = c.settings().value();
        auto next = before;
        next.volume = before.volume == 80 ? 40 : 80;
        CHECK(c.settings().replace(next) && c.settings().request_save() && worker.capture(c) &&
              worker.authorize(c));
        const auto ticket = *worker.authorized_ticket();
        CHECK(executor.launch(ticket));
        c.storage_unavailable();
        const bool drained = worker.discard();
        const auto returned_race = executor.wait_and_collect();
        CHECK(returned_race && returned_race->ticket == ticket);
        const bool executed = returned_race->executed;
        if (!drained) CHECK(!worker.publish(c));
        CHECK(worker.phase() == Phase::idle && !worker.execute(ticket) &&
              c.settings().changes_pending() && !c.settings().request());
        SettingsBlob exact{};
        CHECK(prefs.read(exact) == StorageRead::ok);
        PreferencesState observed{};
        CHECK(decode_settings(exact, observed));
        CHECK(observed == (executed ? next : before));
        if (executed)
            ++acquired;
        else
            ++revoked_races;
        CHECK(disk.load(saved) == StorageRead::ok);
    }
    CHECK(acquired + revoked_races == 128);
    CHECK(disk.load(saved) == StorageRead::ok);
    // Discard after acquisition is deferred. A pathname change while the write
    // is stalled must not redirect the actual VFS operation to a new directory.
    CHECK(w.put_contact(Network::meshcore, "new", "label") && c.request_workspace_save() &&
          worker.capture(c) && worker.authorize(c));
    const auto third = *worker.authorized_ticket();
    CHECK(third > second && !worker.execute(second));
    ws.write_gate.arm();
    CHECK(executor.launch(third));
    ws.write_gate.wait();
    CHECK(!worker.retire_media(c) && worker.retired() && !worker.discard() && !worker.publish(c) &&
          !worker.capture(c));
    fs::rename(root, old);  // replaced below; no owner method called concurrently
    CHECK(fs::create_directory(root));
    ws.write_gate.release();
    const auto third_return = executor.wait_and_collect();
    CHECK(third_return && third_return->ticket == third && third_return->executed);
    CHECK(!worker.publish(c) && worker.phase() == Phase::idle && !owner.ready() &&
          fs::is_empty(root) && c.workspace_changes_pending());
    CHECK(fs::exists(old / "meshable-workspace-a.bin") &&
          fs::exists(old / "meshable-workspace-b.bin"));
    CHECK(!c.request_workspace_save() && !c.settings().request_save() && !worker.capture(c) &&
          !c.workspace_save_requested() && c.storage_retired());
    // A separate prepared graph: actual I/O completed under the old lease,
    // then path identity changes before publication. Suppress the stale ack.
    const auto late = base / "late", displaced = base / "displaced";
    CHECK(fs::create_directory(late));
    simulator::MountedDirectory next_owner(late);
    CHECK(next_owner.ready());
    SessionAccess next_access(next_owner, next_owner.identity());
    VfsWorkspaceSlots next_slots(next_access, 1, next_owner.path());
    SdWorkspace next_disk(next_slots);
    StorageWorker next_worker(nullptr, &next_disk, nullptr, nullptr, &next_access);
    Controller fresh(shell);
    CHECK(next_disk.load(saved) == StorageRead::missing);
    fresh.workspace_loaded(StorageRead::missing);
    CHECK(fresh.request_workspace_save() && next_worker.capture(fresh) &&
          next_worker.dispatch(fresh) && next_worker.phase() == Phase::completed);
    CHECK(fs::exists(late / "meshable-workspace-a.bin"));
    fs::rename(late, displaced);
    CHECK(fs::create_directory(late));
    CHECK(!next_worker.publish(fresh) && next_worker.retired() &&
          next_worker.phase() == Phase::idle && !next_owner.ready() &&
          fresh.workspace_changes_pending() && fresh.storage_retired());
    CHECK(fs::is_empty(late) && fs::exists(displaced / "meshable-workspace-a.bin"));
    CHECK(!fresh.request_workspace_save() && !fresh.settings().request_load() &&
          !next_worker.capture(fresh) && !fresh.workspace_save_requested());
    // A delayed settings reload cannot replace live values after lease loss.
    const auto settings_root = base / "late-settings", settings_old = base / "old-settings";
    CHECK(fs::create_directory(settings_root));
    simulator::MountedDirectory prefs_owner(settings_root);
    CHECK(prefs_owner.ready());
    SessionAccess prefs_access(prefs_owner, prefs_owner.identity());
    VfsSdSlots late_slots(prefs_access, 1, prefs_owner.path());
    SdSettings late_prefs(late_slots);
    SettingsBlob initial{};
    CHECK(late_prefs.read(initial) == StorageRead::missing);
    PreferencesState saved_pref{};
    saved_pref.volume = 80;
    CHECK(late_prefs.write(encode_settings(saved_pref)));
    Controller reload(shell);
    StorageWorker reload_worker(&late_prefs, nullptr, nullptr, nullptr, &prefs_access);
    CHECK(reload.settings().request_load() && reload_worker.capture(reload) &&
          reload_worker.dispatch(reload));
    fs::rename(settings_root, settings_old);
    CHECK(fs::create_directory(settings_root));
    CHECK(!reload_worker.publish(reload) && reload_worker.retired() &&
          reload.settings().value().volume == 60 && !reload.settings().request_load());
    CHECK(fs::is_empty(settings_root) && fs::exists(settings_old / "meshable-prefs-a.bin"));
    CHECK(messages.shutdown() == Error::none);
    // Real mounted-directory reload: the existing executor owns the read;
    // the coordinator can navigate away while the journal is stalled.
    const auto reload_root = base / "workspace-reload", reload_old = base / "workspace-reload-old";
    CHECK(fs::create_directory(reload_root));
    simulator::MountedDirectory reload_owner(reload_root);
    CHECK(reload_owner.ready());
    SessionAccess reload_access(reload_owner, reload_owner.identity());
    VfsWorkspaceSlots reload_slots(reload_access, 1, reload_owner.path());
    GatedSlots<WorkspaceSlots, WorkspaceRecord> gated_reload(reload_slots);
    SdWorkspace work_reload(gated_reload);
    Workspace live;
    Shell reload_shell(messages, inbox, monitor, &live);
    Controller reload_controls(reload_shell);
    StorageWorker reload_job(nullptr, &work_reload, nullptr, nullptr, &reload_access);
    CHECK(work_reload.load(live) == StorageRead::missing);
    reload_controls.workspace_loaded(StorageRead::missing);
    CHECK(live.put_contact(Network::meshcore, "public", "Before"));
    CHECK(reload_controls.request_workspace_save() && reload_job.capture(reload_controls) &&
          reload_job.dispatch(reload_controls) && reload_job.publish(reload_controls)->verified &&
          reload_shell.open(Screen::workspace));
    CHECK(reload_controls.request_workspace_reload() && reload_job.capture(reload_controls) &&
          reload_job.authorize(reload_controls));
    auto read_ticket = *reload_job.authorized_ticket();
    gated_reload.read_gate.arm();
    task = std::thread([&] { CHECK(reload_job.execute(read_ticket)); });
    gated_reload.read_gate.wait();
    CHECK(reload_controls.rotate(true) == ActionResult::accepted &&
          !reload_job.publish(reload_controls));
    gated_reload.read_gate.release();
    task.join();
    CHECK(!reload_job.publish(reload_controls)->verified &&
          live.contact(0)->label.view() == "Before");
    CHECK(reload_controls.request_workspace_reload() && reload_job.capture(reload_controls) &&
          reload_job.dispatch(reload_controls) && reload_job.publish(reload_controls)->verified);
    CHECK(reload_controls.request_workspace_reload() && reload_job.capture(reload_controls) &&
          reload_job.dispatch(reload_controls));
    fs::rename(reload_root, reload_old);
    CHECK(fs::create_directory(reload_root));
    CHECK(!reload_job.publish(reload_controls) && reload_controls.storage_retired() &&
          live.contact(0)->label.view() == "Before" &&
          !reload_controls.request_workspace_reload() && fs::is_empty(reload_root));
    // Actual gated POSIX read: a UI-reviewed dirty reload cannot change mute
    // or Saver while the display has gone off. The executor drains normally.
    const auto review_root = base / "reviewed-settings";
    CHECK(fs::create_directory(review_root));
    simulator::MountedDirectory review_owner(review_root);
    CHECK(review_owner.ready());
    SessionAccess review_access(review_owner, review_owner.identity());
    VfsSdSlots review_slots(review_access, 1, review_owner.path());
    GatedSlots<SlotIo, Record> review_gate(review_slots);
    SdSettings review_disk(review_gate);
    Radio review_mt(Network::meshtastic), review_mc(Network::meshcore);
    MessagingService review_messages(review_mt, review_mc);
    Inbox review_inbox;
    pager_monitor::Monitor review_monitor(power, power);
    Alert review_alert;
    Shell review_shell(review_messages, review_inbox, review_monitor);
    Controller review_controls(review_shell);
    Runtime review_runtime(review_shell, review_controls, review_messages, review_inbox,
                           review_alert);
    StorageWorker review_worker(&review_disk, nullptr, nullptr, nullptr, &review_access);
    CHECK(!review_controls.settings().load(review_disk));
    auto stored = review_controls.settings().value();
    stored.volume = 80;
    CHECK(review_controls.settings().replace(stored) && review_controls.settings().request_save() &&
          review_worker.capture(review_controls) && review_worker.dispatch(review_controls) &&
          review_worker.publish(review_controls)->verified);
    const auto prefs_file = review_root / "meshable-prefs-a.bin";
    const auto stamp = fs::last_write_time(prefs_file);
    std::ifstream in(prefs_file, std::ios::binary);
    const std::string original{std::istreambuf_iterator<char>(in), {}};
    in.close();
    auto edited = stored;
    edited.mute = true;
    edited.saver = true;
    CHECK(review_controls.settings().replace(edited) && review_shell.open(Screen::settings) &&
          review_controls.request_settings_reload());
    CHECK(review_controls.rotate(true) == ActionResult::accepted &&
          review_controls.key(1, true, Action::select) == ActionResult::accepted);
    review_controls.key(1, false, Action::select);
    simulator::StorageExecutor reviewed_executor(review_worker);
    review_gate.read_gate.arm();
    CHECK(review_worker.capture(review_controls) && review_worker.authorize(review_controls));
    const auto ui_ticket = *review_worker.authorized_ticket();
    CHECK(reviewed_executor.launch(ui_ticket));
    review_gate.read_gate.wait();
    CHECK(!reviewed_executor.returned() && !review_worker.publish(review_controls));
    review_controls.sleep();
    CHECK(review_messages.activate(Network::meshcore) == Error::none);
    review_mc.rx = true;
    for (unsigned i = 1; i <= 100; ++i) {
        const auto tick = review_runtime.tick(i);
        if (i == 1) CHECK(tick.receive_error == Error::none && tick.receive_alert_suppressed);
        CHECK(!reviewed_executor.returned());
    }
    CHECK(review_inbox.pending() == 1 && review_alert.services == 100 &&
          review_alert.requests == 0 && review_mc.ticks == 100);
    review_gate.read_gate.release();
    const auto task_return = reviewed_executor.wait_and_collect();
    CHECK(task_return && task_return->ticket == ui_ticket && task_return->executed);
    const auto reviewed = review_worker.publish(review_controls);
    CHECK(reviewed && !reviewed->verified && review_controls.settings().value() == edited &&
          !review_controls.awake() && review_controls.settings().changes_pending());
    CHECK(review_messages.shutdown() == Error::none);
    std::ifstream after(prefs_file, std::ios::binary);
    const std::string current{std::istreambuf_iterator<char>(after), {}};
    CHECK(current == original && fs::last_write_time(prefs_file) == stamp);
    std::cout << "128 competing cancellation/acquisition outcomes: " << acquired << " acquired, "
              << revoked_races << " revoked\n";
    std::cout << "Storage task: exact notification and return, persistent executor reuse, revoked "
                 "authorization, 100 live runtime ticks during real gated VFS write, stale load, "
                 "deferred discard, delayed save/reload publication and replaced-directory "
                 "inhibition passed\n";
    return meshable_test::summary("storage_task");
}
