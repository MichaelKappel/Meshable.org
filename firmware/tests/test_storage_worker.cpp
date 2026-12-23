#include "storage/storage_worker.hpp"
#include "app/runtime.hpp"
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
    bool start() noexcept override { return true; }
    bool stop() noexcept override { return true; }
    Error submit(const Message&) noexcept override { return Error::none; }
    ServiceState service(DecodedMessage& decoded) noexcept override {
        ++services;
        if (!rx) return ServiceState::idle;
        rx = false;
        (void)decoded.sender.assign("peer");
        (void)decoded.text.assign("during storage");
        return ServiceState::received;
    }
    unsigned services{};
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
template <class Port, class Blob>
class Slots final : public Port {
public:
    bool begin() noexcept override {
        ++claims;
        if (busy) return false;
        held = true;
        return true;
    }
    bool end() noexcept override {
        held = false;
        ++releases;
        return !release_fail;
    }
    SlotState read(unsigned i, Blob& out) noexcept override {
        ++reads;
        if (!held) return SlotState::unavailable;
        if (states[i] == SlotState::ok) out = records[i];
        return states[i];
    }
    bool replace(unsigned i, const Blob& in) noexcept override {
        ++writes;
        if (!held || fail) return false;
        records[i] = in;
        states[i] = SlotState::ok;
        return true;
    }
    void commit_uncertain() noexcept override { ++uncertain; }
    Blob records[2]{};
    SlotState states[2]{SlotState::missing, SlotState::missing};
    unsigned claims{}, releases{}, reads{}, writes{}, uncertain{};
    bool held{}, busy{}, fail{}, release_fail{};
};
int main() {
    Radio mt(Network::meshtastic), mc(Network::meshcore);
    MessagingService messages(mt, mc);
    Inbox inbox;
    Power power;
    Alert alert;
    pager_monitor::Monitor monitor(power, power);
    Workspace w;
    Slots<WorkspaceSlots, WorkspaceRecord> ws;
    SdWorkspace disk(ws);
    Slots<SlotIo, Record> ps;
    SdSettings prefs(ps);
    Shell shell(messages, inbox, monitor, &w);
    Controller c(shell);
    Runtime runtime(shell, c, messages, inbox, alert);
    StorageWorker worker(&prefs, &disk);
    using Phase = StorageWorker::Phase;
    using Kind = StorageWorker::Kind;
    CHECK(!c.settings().load(prefs) && c.settings().status() == SettingsStatus::missing);
    CHECK(disk.load(w) == StorageRead::missing);
    c.workspace_loaded(StorageRead::missing);
    auto run = [&]() {
        return worker.capture(c) && worker.dispatch(c) && worker.publish(c).value().verified;
    };
    CHECK(!worker.dispatch(c) && !worker.publish(c) && !worker.capture(c));
    auto state = c.settings().value();
    state.volume = 80;
    CHECK(c.settings().replace(state) && c.settings().request_save());
    const auto first = *c.settings().request();
    auto altered = first;
    altered.blob[4] ^= 1;
    CHECK(!c.settings().current(altered));
    CHECK(!c.settings().request_load() && !c.settings().request_save());
    CHECK(worker.capture(c) && worker.phase() == Phase::captured && !worker.capture(c) &&
          !worker.publish(c) && ps.writes == 0);
    // Edits invalidate captured preferences before dispatch, even if values return.
    state.volume = 100;
    CHECK(c.settings().replace(state));
    state.volume = 80;
    CHECK(c.settings().replace(state));
    CHECK(c.settings().request_save() && c.settings().request()->id > first.id);
    CHECK(worker.dispatch(c) && ps.writes == 0 && !worker.dispatch(c));
    auto done = worker.publish(c);
    CHECK(done && !done->published && c.settings().changes_pending() && c.settings().request());
    CHECK(run() && ps.writes == 1 && !c.settings().changes_pending());
    // Completed save cannot clear a newer RAM edit; newer request not consumed.
    state.volume = 40;
    CHECK(c.settings().replace(state) && c.settings().request_save() && worker.capture(c) &&
          worker.dispatch(c));
    CHECK(ps.writes == 2);
    state.volume = 20;
    CHECK(c.settings().replace(state) && c.settings().request_save());
    done = worker.publish(c);
    CHECK(done && !done->published && c.settings().changes_pending() &&
          c.settings().value().volume == 20);
    CHECK(run() && ps.writes == 3);
    // A completed reload cannot overwrite live changes.
    CHECK(c.settings().request_load() && worker.capture(c) && worker.dispatch(c));
    state.volume = 60;
    CHECK(c.settings().replace(state));
    done = worker.publish(c);
    CHECK(done && !done->published && c.settings().changes_pending() &&
          c.settings().value().volume == 60);
    CHECK(c.settings().request_save() && !run() && ps.writes == 3 &&
          c.settings().changes_pending());
    CHECK(c.settings().request_load() && run() && c.settings().value().volume == 20 &&
          !c.settings().changes_pending());
    // Two request classes share one slot, with alternate priority.
    w.set_recording(true);
    CHECK(c.request_workspace_save() && c.settings().request_save());
    CHECK(worker.capture(c) && worker.dispatch(c));
    done = worker.publish(c);
    CHECK(done && done->kind == Kind::workspace_save && done->verified && ws.writes == 1);
    CHECK(run() && ps.writes == 3);
    // Receive between snapshot and dispatch: no stale workspace commit.
    CHECK(w.put_contact(Network::meshcore, "peer", "label") && c.request_workspace_save() &&
          worker.capture(c));
    CHECK(messages.activate(Network::meshcore) == Error::none);
    c.sleep();
    mc.rx = true;
    const auto tick = runtime.tick(1);
    CHECK(tick.receive_error == Error::none && inbox.pending() == 1 && alert.requests == 1 &&
          alert.services == 1 && w.history_size() == 1 && !c.awake());
    CHECK(worker.dispatch(c) && ws.writes == 1);
    done = worker.publish(c);
    CHECK(done && done->published && !done->verified && c.workspace_changes_pending());
    // Receive after the disk commit but before completion: disk contains only the captured image.
    CHECK(c.request_workspace_save() && worker.capture(c) && worker.dispatch(c) && ws.writes == 2);
    mc.rx = true;
    runtime.tick(2);
    CHECK(w.history_size() == 2);
    done = worker.publish(c);
    CHECK(done && done->verified && c.workspace_changes_pending());
    Workspace restart;
    SdWorkspace reader(ws);
    CHECK(reader.load(restart) == StorageRead::ok && restart.history_size() == 1 &&
          restart.contact_size() == 1);
    CHECK(c.request_workspace_save() && run() && !c.workspace_changes_pending() && ws.writes == 3);
    CHECK(reader.load(restart) == StorageRead::ok && restart.history_size() == 2);
    // Media invalidation between commit and publication: no live clean state.
    state = c.settings().value();
    state.mute = true;
    CHECK(c.settings().replace(state) && c.settings().request_save() && worker.capture(c) &&
          worker.dispatch(c));
    c.observe_media({MediaKind::io_error, 1});
    worker.discard();
    CHECK(!worker.publish(c) && !c.settings().request() && c.settings().changes_pending() &&
          c.settings().status() == SettingsStatus::unavailable);
    CHECK(c.settings().request_save());
    ps.busy = true;
    CHECK(!run() && c.settings().changes_pending() &&
          c.settings().status() == SettingsStatus::failed);
    ps.busy = false;
    CHECK(c.settings().request_load() && run());
    CHECK(disk.load(w) == StorageRead::ok);
    c.workspace_loaded(StorageRead::ok);
    CHECK(w.put_contact(Network::meshtastic, "other", "label") && c.request_workspace_save());
    ws.fail = true;
    CHECK(!run() && c.workspace_changes_pending() && ws.uncertain == 1);
    // Missing ports fail without changing live values.
    StorageWorker absent(nullptr, nullptr);
    CHECK(c.settings().request_load() && absent.capture(c) && absent.dispatch(c));
    done = absent.publish(c);
    CHECK(done && done->published && !done->verified &&
          c.settings().status() == SettingsStatus::unavailable);
    CHECK(c.request_workspace_save() && absent.capture(c) && absent.dispatch(c));
    done = absent.publish(c);
    CHECK(done && done->published && !done->verified && c.workspace_changes_pending());
    // Unknown intact schemas fail closed before salvage, independent of slot order or generation.
    for (unsigned slot = 0; slot < 2; ++slot)
        for (std::uint8_t version : {0, 3, 255}) {
            Slots<SlotIo, Record> a;
            SdSettings j(a);
            SettingsBlob b = encode_settings(PreferencesState{}), live = b;
            CHECK(j.read(live) == StorageRead::missing && j.write(b));
            a.records[1] = a.records[0];
            a.states[1] = SlotState::ok;
            a.records[slot][3] = version;
            put_word(a.records[slot], 16, slot ? 2 : 1);
            put_word(a.records[slot], 20, record_crc(a.records[slot]));
            live.fill(0xA5);
            const auto old = live;
            CHECK(j.read(live) == StorageRead::unsupported && live == old && !j.write(b) &&
                  a.writes == 1);
            DeviceSettings current;
            CHECK(!current.load(j) && current.status() == SettingsStatus::unsupported);
            a.records[slot][20] ^= 1;
            CHECK(j.read(live) == StorageRead::recovered && live == b && !j.write(b));
            Slots<WorkspaceSlots, WorkspaceRecord> q;
            SdWorkspace j2(q);
            Workspace seed;
            seed.set_recording(true);
            CHECK(j2.load(seed) == StorageRead::missing && j2.save(seed));
            q.records[1] = q.records[0];
            q.states[1] = SlotState::ok;
            q.records[slot][3] = version;
            workspace_put_word(q.records[slot], 8, slot ? 2 : 1);
            workspace_put_word(q.records[slot], workspace_size - 4, workspace_crc(q.records[slot]));
            Workspace untouched;
            CHECK(untouched.put_contact(Network::meshcore, "sentinel", "old"));
            const auto revision = untouched.revision();
            CHECK(j2.load(untouched) == StorageRead::unsupported &&
                  untouched.matches_revision(revision) && untouched.contact_size() == 1 &&
                  !j2.save(seed) && q.writes == 1);
            q.records[slot][workspace_size - 4] ^= 1;
            CHECK(j2.load(untouched) == StorageRead::recovered && !untouched.recording() &&
                  !j2.save(seed));
        }
    // Independent UI/worker workflow: a recheck can restore write eligibility
    // only for the accepted old pair and cannot clear a dirty RAM revision.
    {
        Workspace live;
        Slots<WorkspaceSlots, WorkspaceRecord> q;
        SdWorkspace wd(q);
        Slots<SlotIo, Record> a;
        SdSettings sd(a);
        Shell sh(messages, inbox, monitor, &live);
        Controller co(sh);
        StorageWorker job(&sd, &wd);
        auto go = [&]() {
            if (!job.capture(co) || !job.dispatch(co)) std::abort();
            return job.publish(co).value();
        };
        CHECK(!co.settings().load(sd) && wd.load(live) == StorageRead::missing);
        co.workspace_loaded(StorageRead::missing);
        auto edited = co.settings().value();
        edited.volume = 80;
        CHECK(co.settings().replace(edited));
        CHECK(co.settings().request_save() && go().verified && a.writes == 1);
        // Stale reload sees a different valid pair. It must not become a new baseline.
        CHECK(co.settings().request_load() && job.capture(co));
        auto replacement = edited;
        replacement.volume = 20;
        a.records[1] = encode(encode_settings(replacement), 2);
        a.states[1] = SlotState::ok;
        CHECK(job.dispatch(co));
        edited.volume = 40;
        CHECK(co.settings().replace(edited));
        CHECK(!job.publish(co)->published);
        CHECK(co.settings().request_revalidation());
        auto check = go();
        CHECK(check.published && !check.verified && check.baseline == BaselineCheck::changed &&
              co.settings().changes_pending());
        CHECK(co.settings().request_save() && !go().verified && a.writes == 1 &&
              co.settings().value().volume == 40);
        a.states[1] = SlotState::missing;
        CHECK(co.settings().request_revalidation() && go().verified &&
              co.settings().changes_pending() && a.writes == 1);
        CHECK(co.settings().request_save() && go().verified && a.writes == 2 &&
              !co.settings().changes_pending());
        // Stale result cannot authorize the next save, even with a matching pair.
        CHECK(co.settings().request_revalidation() && job.capture(co) && job.dispatch(co));
        edited.volume = 60;
        CHECK(co.settings().replace(edited));
        CHECK(!job.publish(co)->published);
        CHECK(co.settings().request_save() && !go().verified && a.writes == 2);
        CHECK(co.settings().request_revalidation() && go().verified &&
              co.settings().changes_pending());
        CHECK(live.put_contact(Network::meshcore, "peer", "label") && co.request_workspace_save() &&
              go().verified);
        CHECK(co.request_workspace_save(true));
        auto forged = *co.workspace_save_request();
        forged.revalidate = false;
        CHECK(!co.workspace_save_current(forged));
        CHECK(job.capture(co) && job.dispatch(co) &&
              live.put_contact(Network::meshtastic, "new", "label"));
        check = *job.publish(co);
        CHECK(!check.published && !check.verified &&
              co.workspace_baseline_check() == BaselineCheck::stale &&
              co.workspace_changes_pending() && q.writes == 1);
        CHECK(co.request_workspace_save() && !go().verified && q.writes == 1);
        CHECK(co.request_workspace_save(true) && go().verified && co.workspace_changes_pending() &&
              q.writes == 1);
        CHECK(co.request_workspace_save() && go().verified && q.writes == 2 &&
              !co.workspace_changes_pending());
        // An unexecuted revoked media session may not revalidate old anchors.
        co.storage_unavailable();
        CHECK(job.discard());
        CHECK(co.settings().request_revalidation() && !go().verified &&
              co.settings().baseline_check() == BaselineCheck::no_baseline);
        CHECK(co.request_workspace_save(true) && !go().verified &&
              co.workspace_baseline_check() == BaselineCheck::no_baseline);
    }
    // Offline clean-RAM reload is explicit, tentative and read-only. A stale
    // load must not install the newly observed pair as write authority.
    {
        Radio a_mt(Network::meshtastic), a_mc(Network::meshcore);
        MessagingService m(a_mt, a_mc);
        Inbox in;
        Workspace live;
        Slots<WorkspaceSlots, WorkspaceRecord> q;
        SdWorkspace journal(q);
        Shell sh(m, in, monitor, &live);
        Controller co(sh);
        StorageWorker job(nullptr, &journal);
        auto run_reload = [&]() {
            if (!job.capture(co) || !job.dispatch(co)) std::abort();
            return job.publish(co).value();
        };
        CHECK(journal.load(live) == StorageRead::missing);
        co.workspace_loaded(StorageRead::missing);
        CHECK(!co.request_workspace_reload() && sh.open(Screen::workspace));
        CHECK(co.request_workspace_reload());
        auto completion = run_reload();
        CHECK(completion.published && !completion.verified &&
              co.workspace_status() == WorkspaceStatus::reload_missing && q.writes == 0);
        CHECK(journal.load(live) == StorageRead::missing);
        co.workspace_loaded(StorageRead::missing);
        CHECK(live.put_contact(Network::meshcore, "old", "Old") && !co.request_workspace_reload());
        CHECK(co.request_workspace_save() && run_reload().verified && q.writes == 1);
        Workspace replacement;
        CHECK(replacement.put_contact(Network::meshtastic, "new", "New") &&
              replacement.save_draft(Network::meshcore, "peer", "public draft"));
        CHECK(encode_workspace(replacement, 2, q.records[1]));
        q.states[1] = SlotState::ok;
        CHECK(co.key(1, true, Action::character, 'R') == ActionResult::accepted);
        co.key(1, false, Action::character, 'R');
        const auto token = *co.workspace_save_request();
        auto forged = token;
        forged.reload = false;
        CHECK(!co.workspace_save_current(forged));
        CHECK(job.capture(co) && job.dispatch(co) && live.contact(0)->peer.view() == "old");
        CHECK(co.rotate(true) == ActionResult::accepted);
        completion = *job.publish(co);
        CHECK(!completion.published && !completion.verified &&
              live.contact(0)->peer.view() == "old" && !live.draft());
        CHECK(co.request_workspace_save(true));
        completion = run_reload();
        CHECK(completion.baseline == BaselineCheck::changed && !completion.verified);
        CHECK(co.request_workspace_save() && !run_reload().verified && q.writes == 1);
        CHECK(co.request_workspace_reload() && job.capture(co) && job.dispatch(co));
        co.input_fault();
        CHECK(!job.publish(co)->verified && live.contact(0)->peer.view() == "old");
        CHECK(co.recover_input(true));
        CHECK(co.request_workspace_reload() && job.capture(co) && job.dispatch(co));
        co.sleep();
        CHECK(!job.publish(co)->verified && live.contact(0)->peer.view() == "old");
        co.key(1, true, Action::select);
        co.key(1, false, Action::select);
        CHECK(co.awake());
        CHECK(co.request_workspace_reload() && job.capture(co) && job.dispatch(co));
        CHECK(m.activate(Network::meshcore) == Error::none);
        CHECK(m.shutdown() == Error::none);
        CHECK(!job.publish(co)->verified && live.contact(0)->peer.view() == "old");
        CHECK(co.request_workspace_reload() && job.capture(co) && job.dispatch(co));
        CHECK(live.put_contact(Network::meshcore, "dirty", "RAM"));
        CHECK(!job.publish(co)->verified && live.contact_size() == 2 &&
              !co.request_workspace_reload());
        // Only this explicit test reset restores the original persisted RAM; a
        // dirty live product workspace never gets overwritten by reload.
        q.states[1] = SlotState::missing;
        CHECK(journal.load(live) == StorageRead::ok);
        co.workspace_loaded(StorageRead::ok);
        q.states[1] = SlotState::ok;
        CHECK(co.request_workspace_reload() && run_reload().verified && live.contact_size() == 1 &&
              live.contact(0)->peer.view() == "new" &&
              live.draft()->body.view() == "public draft" && q.writes == 1 &&
              !co.workspace_changes_pending() && m.pending() == 0);
        CHECK(co.request_workspace_reload() && job.capture(co));
        q.release_fail = true;
        CHECK(job.dispatch(co) && !job.publish(co)->verified &&
              live.contact(0)->peer.view() == "new");
        q.release_fail = false;
        // Missing/invalid/future peers cannot replace RAM, and failed reloads
        // cannot acquire a new missing-pair write baseline.
        q.states[0] = q.states[1] = SlotState::missing;
        CHECK(co.request_workspace_reload() && !run_reload().verified && live.draft() &&
              co.workspace_status() == WorkspaceStatus::reload_missing);
        CHECK(co.request_workspace_save() && !run_reload().verified && q.writes == 1);
        q.states[0] = q.states[1] = SlotState::ok;
        q.records[1][3] = 3;
        workspace_put_word(q.records[1], workspace_size - 4, workspace_crc(q.records[1]));
        CHECK(co.request_workspace_reload() && !run_reload().verified &&
              co.workspace_status() == WorkspaceStatus::unsupported && live.draft());
        q.records[1][workspace_size - 4] ^= 1;
        CHECK(co.request_workspace_reload() && run_reload().verified &&
              co.workspace_status() == WorkspaceStatus::recovered &&
              live.contact(0)->peer.view() == "old" && !live.draft() && !live.recording());
        CHECK(co.request_workspace_save() && !run_reload().verified && q.writes == 1);
        // Direct tentative API cannot scan/write again until the coordinator
        // finishes. A rejected read retains no candidate write authority.
        Workspace staged;
        CHECK(journal.read_candidate(staged) == StorageRead::recovered);
        const auto reads = q.reads;
        CHECK(journal.read_candidate(staged) == StorageRead::unavailable &&
              journal.load(staged) == StorageRead::unavailable && !journal.save(staged) &&
              journal.revalidate() == BaselineCheck::no_baseline && q.reads == reads);
        journal.finish_candidate(false);
        CHECK(!journal.save(staged) && q.writes == 1);
    }
    // UI settings reload: dirty discard requires an exact Keep-first review.
    // No load before approval, and canceled reads cannot adopt a new pair.
    {
        Radio a_mt(Network::meshtastic), a_mc(Network::meshcore);
        MessagingService m(a_mt, a_mc);
        Inbox i;
        Workspace live;
        Slots<SlotIo, Record> a;
        SdSettings j(a);
        Shell sh(m, i, monitor, &live);
        Controller co(sh);
        StorageWorker job(&j, nullptr);
        auto tap = [&](Action action) {
            auto r = co.key(1, true, action);
            co.key(1, false, action);
            return r == ActionResult::accepted;
        };
        auto execute = [&]() {
            if (!job.capture(co) || !job.dispatch(co)) std::abort();
            return job.publish(co).value();
        };
        auto approve = [&]() {
            return co.overlay() == Overlay::settings_reload_review &&
                   co.rotate(true) == ActionResult::accepted && tap(Action::select);
        };
        CHECK(!co.settings().load(j) && co.settings().status() == SettingsStatus::missing);
        auto saved = co.settings().value();
        saved.volume = 80;
        CHECK(co.settings().replace(saved) && co.settings().request_save() && execute().verified);
        CHECK(sh.open(Screen::settings));
        auto ram = saved;
        ram.mute = true;
        ram.saver = true;
        CHECK(co.settings().replace(ram));
        const auto initial_reads = a.reads;
        CHECK(co.request_settings_reload() && co.overlay() == Overlay::settings_reload_review &&
              co.overlay_focus() == 0 && co.settings_reload_review_current());
        CHECK(!job.capture(co) && !tap(Action::confirm) && tap(Action::select) &&
              co.overlay() == Overlay::none && co.settings().value() == ram &&
              a.reads == initial_reads);
        // ABA edit changes the revision even when the final values are identical.
        CHECK(co.request_settings_reload());
        auto changed = ram;
        changed.volume = 20;
        CHECK(co.settings().replace(changed) && co.settings().replace(ram));
        CHECK(!co.settings_reload_review_current() && !approve() && !co.settings().request() &&
              a.reads == initial_reads);
        CHECK(co.request_settings_reload() && approve() && job.capture(co) && job.dispatch(co));
        co.sleep();
        auto result = job.publish(co);
        CHECK(result && !result->published && !result->verified && co.settings().value() == ram &&
              co.settings().changes_pending());
        CHECK(co.settings().status() == SettingsStatus::reload_canceled && !co.awake());
        tap(Action::select);
        CHECK(co.awake());
        CHECK(co.request_settings_reload() && approve() && job.capture(co));
        co.input_fault();
        CHECK(job.dispatch(co) && !job.publish(co)->verified && co.settings().value() == ram);
        CHECK(co.recover_input(true));
        CHECK(co.request_settings_reload() && approve() && job.capture(co) && job.dispatch(co));
        CHECK(sh.open(Screen::home));
        CHECK(sh.open(Screen::settings));
        CHECK(!job.publish(co)->verified && co.settings().value() == ram &&
              !co.settings().request());
        CHECK(co.request_settings_reload() && approve() && job.capture(co) && job.dispatch(co));
        CHECK(m.activate(Network::meshcore) == Error::none && m.shutdown() == Error::none);
        CHECK(!job.publish(co)->verified && co.settings().value() == ram);
        // Missing slots cannot become a new write baseline through UI reload.
        a.states[0] = a.states[1] = SlotState::missing;
        CHECK(co.request_settings_reload() && approve() && !execute().verified &&
              co.settings().value() == ram);
        CHECK(co.settings().status() == SettingsStatus::missing && co.settings().request_save() &&
              !execute().verified && a.writes == 1);
        // Recover existing verified data, explicitly. No write or message replay.
        a.states[0] = SlotState::ok;
        CHECK(co.request_settings_reload() && approve() && execute().verified &&
              co.settings().value() == saved && !co.settings().changes_pending() && a.writes == 1 &&
              m.pending() == 0);
        // Clean reload remains a single request; navigation before dispatch revokes it.
        CHECK(co.request_settings_reload() && co.settings().request() && job.capture(co));
        CHECK(co.rotate(true) == ActionResult::accepted && job.dispatch(co) &&
              !job.publish(co)->verified);
        CHECK(co.settings().status() == SettingsStatus::reload_canceled &&
              co.settings().value() == saved);
        CHECK(co.request_settings_reload() && execute().verified && a.writes == 1);
    }
    std::cout << "Storage worker capture/dispatch/publication, interleaved RX, stale tokens, media "
                 "and failure contracts passed\n";
    return meshable_test::summary("storage_worker");
}
