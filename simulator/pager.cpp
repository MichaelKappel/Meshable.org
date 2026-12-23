// Terminal renderer of the actual flagship Shell. All I/O and adapters synthetic.
#include "app/shell.hpp"
#include "app/runtime.hpp"
#include "app/frame.hpp"
#include "app/alert_queue.hpp"
#include <iostream>
#include <string>
#include <sstream>
#include <limits>
#include <filesystem>
#include <thread>
#include <functional>
#include <charconv>
#if defined(__linux__)
#include "mounted_state.hpp"
#include "archive_shelf.hpp"
#else
#include "sd_directory.hpp"
#endif
#include "storage/sd_initialize.hpp"
#include "storage/storage_worker.hpp"
#include "storage_executor.hpp"
#ifdef MESHABLE_HOST_PKI_FIXTURE
#include "mt_pki_fixture.hpp"
#include "pki_replay_file.hpp"
#include "fixture_vault_file.hpp"
#include "mc_group_fixture.hpp"
#include "fixture_scheduler.hpp"
#include "direct_fixture_session.hpp"
#endif
using namespace dualmesh;
using namespace meshable;
using namespace pager_app;
const char* name(Network n) {
    return n == Network::meshcore ? "MeshCore" : "Meshtastic";
}
std::optional<Network> parse_network(std::string_view s) {
    if (s == "mt") return Network::meshtastic;
    if (s == "mc") return Network::meshcore;
    return {};
}
// Render untrusted incoming bytes visibly, without terminal control sequences.
void print_safe(std::string_view s) {
    for (unsigned char c : s)
        std::cout << (c >= 32 && c <= 126 ? static_cast<char>(c) : '?');
}
class SimAdapter final : public IProtocol {
public:
    // Explicit synthetic admission: this adapter cannot emit RF.
    std::uint32_t tx_epoch() const noexcept override { return epoch; }
    std::uint32_t epoch{1};
    bool drift_on_submit{};
    Error admit_tx(const Message&) noexcept override { return Error::none; }

    Network n_;
    bool active_{};

public:
    bool fail_stop{}, track_next{};
    // Explicit host-only destination; never fall through to unencoded acceptance.
    static constexpr std::string_view fixture_destination = "public-fixture-peer";
#ifdef MESHABLE_HOST_PKI_FIXTURE
    std::function<Error(const Message&, SubmissionTag, std::uint64_t&)> fixture_submit;
    std::optional<ProtocolReport> fixture_report;
#endif
    std::optional<ProtocolReport> tracked, pending_report;
    bool stage_report(ReportKind kind) noexcept {
        if (!active_ || !tracked || pending_report) return false;
        pending_report = *tracked;
        pending_report->kind = kind;
        return true;
    }
    Error next_submit{Error::none};
    explicit SimAdapter(Network n) : n_(n) {}
    Network network() const noexcept override { return n_; }
    bool start() noexcept override { return active_ = true; }
    bool stop() noexcept override {
        pending_rx_.reset();
        pending_report.reset();
        tracked.reset();
        track_next = false;
#ifdef MESHABLE_HOST_PKI_FIXTURE
        fixture_report.reset();
#endif
        if (fail_stop) return false;
        active_ = false;
        return true;
    }
    bool can_stage() const noexcept { return active_ && !pending_rx_; }
    bool stage(const DecodedMessage& decoded) noexcept {
        if (!can_stage() || !decoded.sender.valid_nonempty() || !decoded.text.valid_nonempty() ||
            !valid_ingress_origin(n_, decoded.sender.view(), decoded.origin))
            return false;
        pending_rx_ = decoded;
        return true;
    }
    void advance_epoch() noexcept {
        if (epoch && epoch != UINT32_MAX)
            ++epoch;
        else
            epoch = 0;
    }
    void clear_receive() noexcept { pending_rx_.reset(); }

private:
    std::optional<DecodedMessage> pending_rx_;

public:
    ServiceState service(DecodedMessage& out) noexcept override {
        if (!active_ || !pending_rx_) return ServiceState::idle;
        out = *pending_rx_;
        pending_rx_.reset();
        return ServiceState::received;
    }  // synthetic adapter
    ServiceState service_with_report(DecodedMessage& out,
                                     ProtocolReport& report) noexcept override {
        const auto rx = service(out);
        if (rx != ServiceState::idle) return rx;
#ifdef MESHABLE_HOST_PKI_FIXTURE
        if (active_ && fixture_report) {
            report = *fixture_report;
            fixture_report.reset();
            return ServiceState::reported;
        }
#endif
        if (!active_ || !pending_report) return ServiceState::idle;
        report = *pending_report;
        pending_report.reset();
        return ServiceState::reported;
    }
    Error submit_tracked(const Message& m, SubmissionTag tag,
                         SubmissionTracking& tracking) noexcept override {
        tracking = {};
        auto& key = tracking.key;
        key = 0;
        if (m.destination.view() == fixture_destination) {
            if (!active_) return Error::offline;
            if (drift_on_submit) {
                drift_on_submit = false;
                advance_epoch();
                return Error::uncertain;
            }
            if (next_submit != Error::none) {
                const auto e = next_submit;
                next_submit = Error::none;
                return e;
            }
#ifdef MESHABLE_HOST_PKI_FIXTURE
            if (fixture_submit) {
                const auto result = fixture_submit(m, tag, key);
                if (result == Error::none && key) tracking.origin = ReportOrigin::public_mt_fixture;
                return result;
            }
#endif
            return Error::invalid;
        }
        auto e = submit(m);
        if (track_next && e == Error::none) {
            track_next = false;
            key = std::uint64_t(m.id) + 100;
            tracked = ProtocolReport{tag, key, ReportKind::response};
        }
        return e;
    }
    Error submit(const Message& m) noexcept override {
        if (!active_) return Error::offline;
        if (m.destination.view() == fixture_destination) return Error::invalid;
        if (drift_on_submit) {
            drift_on_submit = false;
            advance_epoch();
            std::cout << "SIMULATED grant changed during submission\n";
            return Error::none;
        }
        if (next_submit != Error::none) {
            const auto e = next_submit;
            next_submit = Error::none;
            return e;
        }
        std::cout << "SIMULATED adapter accepted " << name(n_) << " #" << m.id << '\n';
        return Error::none;
    }
};
class SimPower final : public pager_power::RegisterIo, public pager_gauge::WordReader {
public:
    bool gauge_fail{}, charger_fail{};
    bool read(std::uint8_t reg, std::uint8_t& value) noexcept override {
        if (charger_fail) return false;
        value = reg == 0x14 ? 2 : reg == 4 ? 10 : 0;
        return true;
    }
    bool write(std::uint8_t, std::uint8_t) noexcept override { return false; }
    bool read(std::uint8_t reg, std::uint8_t& lo, std::uint8_t& hi) noexcept override {
        if (gauge_fail) return false;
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
            case 0x0c:
                value = 65436;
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
            case 0x16:
                value = 420;
                break;
            case 0x3c:
                value = 1500;
                break;
            case 0x18:
                value = 65535;
                break;
        }
        lo = value & 255;
        hi = value >> 8;
        return true;
    }
};
const char* screen_name(Screen s) {
    switch (s) {
        case Screen::home:
            return "HOME";
        case Screen::networks:
            return "NETWORKS";
        case Screen::compose:
            return "COMPOSE";
        case Screen::review:
            return "REVIEW (queue only)";
        case Screen::inbox:
            return "INBOX";
        case Screen::power:
            return "POWER";
        case Screen::diagnostics:
            return "DIAGNOSTICS";
        case Screen::settings:
            return "SETTINGS";
        case Screen::workspace:
            return "WORKSPACE";
        case Screen::history:
            return "HISTORY";
        case Screen::archive_shelf:
            return "ARCHIVE SNAPSHOT";
        case Screen::contacts:
            return "CONTACTS";
        case Screen::contact_edit:
            return "CONTACT EDIT";
        case Screen::sd_initialize:
            return "SD INITIALIZATION REVIEW";
        case Screen::outbox:
            return "OUTBOX";
        case Screen::tx_results:
            return "TX RESULTS";
        case Screen::countdown:
            return "COUNTDOWN";
        case Screen::workspace_remove:
            return "LOCAL REMOVE REVIEW";
        case Screen::draft_replace:
            return "SAVED DRAFT REPLACEMENT REVIEW";
    }
    return "UNKNOWN";
}
void render(Shell& ui, pager_monitor::Millis now) {
    auto s = ui.status();
    auto p = ui.battery(now);
    std::cout << "\nmeshable. [SIMULATION] " << screen_name(s.screen) << " | "
              << (s.release_pending ? "RADIO RELEASE PENDING"
                  : s.active        ? name(*s.active)
                                    : "OFFLINE")
              << " | Battery ";
    if (p.battery)
        std::cout << unsigned(p.battery->percent) << "% (synthetic)";
    else
        std::cout << "unknown";
    std::cout << "\nQueued MT:" << s.meshtastic_pending << " MC:" << s.meshcore_pending
              << " | Inbox pending:" << s.inbox_pending << " | Unread MT:" << s.mt_unread
              << " MC:" << s.mc_unread << '\n';
    if (s.screen == Screen::inbox || s.screen == Screen::outbox || s.screen == Screen::tx_results ||
        s.screen == Screen::history || s.screen == Screen::contacts)
        std::cout << "View network: " << (ui.view_network() ? name(*ui.view_network()) : "All")
                  << " (view-network; not active network)\n";
    if (ui.draft_paused())
        std::cout << "Draft paused (RAM only); return home to resume\n";
    else if (ui.draft_network()) {
        std::cout << "Draft " << name(*ui.draft_network()) << " to ";
        print_safe(ui.destination());
        std::cout << "\n";
        print_safe(ui.text());
        std::cout << '\n';
    }
    if (s.screen == Screen::inbox) {
        IncomingMessage m{};
        std::cout << "Matches " << ui.inbox_position() << "/" << ui.inbox_matches()
                  << " | Filter: ";
        print_safe(ui.inbox_query());
        std::cout << '\n';
        if (ui.read(m)) {
            std::cout << name(m.network) << " from ";
            print_safe(m.sender.view());
            std::cout << ": ";
            print_safe(m.text.view());
            std::cout << (m.unread ? " [Unread]" : " [Read]") << '\n';
        } else
            std::cout << (s.inbox_pending ? "No selected match\n" : "Inbox empty\n");
    }
    if (s.screen == Screen::power || s.screen == Screen::diagnostics) {
        if (p.battery)
            std::cout << "Synthetic gauge: " << p.battery->millivolts << " mV, "
                      << p.battery->milliamps << " mA, " << p.battery->remaining_mah << '/'
                      << p.battery->full_mah << " mAh\n";
        else
            std::cout << "Gauge unavailable or expired\n";
        if (const auto c = p.charger_display())
            std::cout << "Charger (synthetic): "
                      << (c->external_power() ? pager_power::label(c->input) : "on battery") << ", "
                      << pager_power::label(c->phase) << '\n';
        else
            std::cout << "Charger (synthetic): not responding\n";
    }
}
class SimTone final : public TonePort {
public:
    bool fail{};
    bool start(Network n) noexcept override {
        std::cout << "SIMULATED tone start " << name(n) << (fail ? " rejected" : " accepted")
                  << '\n';
        return !fail;
    }
    bool start_timer() noexcept override {
        std::cout << "SIMULATED timer tone " << (fail ? "rejected" : "accepted") << '\n';
        return !fail;
    }
    ToneState poll() noexcept override { return ToneState::finished; }
    bool cancel() noexcept override { return true; }
};
void help() {
    std::cout
        << "Commands: view-network (cycle All/MT/MC in message and contact views), home, timer, "
           "control-center, networks, mt, mc, offline, compose mt|mc, to ADDRESS, text MESSAGE, "
           "focus to|text, type CHAR, backspace, review, edit, confirm (inbox: sender scope then "
           "retained history; contacts: actions; fixed replyable history: blank draft), back "
           "(pause editor / return to inbox), resume, discard (review), inbox, dismiss (review "
           "inbox or queued-to-draft actions), discard (review draft, read-inbox cleanup or one "
           "history entry), receive mt|mc SENDER TEXT, pki-fixture HEX (Linux public test identity "
           "only), mc-group-fixture HEX, mc-group-schedule DELAY_MS TIMESTAMP NAME: TEXT, "
           "mc-group-status, mc-group-cancel (public local loopback only), mt-direct-schedule "
           "DELAY_MS ID TEXT, mt-direct-next DELAY_MS TEXT, mt-direct-id-init INITIALIZE PUBLIC "
           "OUTGOING, mt-direct-id-status, mt-direct-status, mt-direct-cancel (public local "
           "fixture only), fixture-sink-reject, fixture-sink-uncertain (one-shot local test "
           "fault), pki-provider, vault-status, vault-init INITIALIZE PUBLIC VAULT, vault-open "
           "PUBLIC FIXTURE, vault-edit mt|mc NUMBER, vault-save, vault-lock [DISCARD PUBLIC "
           "EDITS], pki-ledger-status, pki-ledger-init INITIALIZE PUBLIC FIXTURE, power, "
           "diagnostics, poll, advance MS, pump, gauge-fail, charger-fail, outbox, stop-fail "
           "mt|mc, tx-busy mt|mc, tx-uncertain mt|mc, tx-grant-change mt|mc, tx-grant-drift mt|mc, "
           "tx-track mt|mc, tx-fixture LOCAL_ID WIRE_ID (public MT fixture), tx-report mt|mc "
           "response|negative|timeout (synthetic only), saver, screen-off, wake, tick, frame, "
           "alert-fail, settings, previous, next, select, back, save, reload, settings-recheck, "
           "workspace-recheck, workspace-reload, storage-hold, storage-step, storage-run, "
           "storage-status, storage-launch, storage-join, storage-task-on, storage-task-off, "
           "storage-loss, archive-on, archive-off, archive-seal SEAL HISTORY, archive-browse, "
           "archive-find all|mt|mc PAGE [QUERY], history, contact mt|mc PEER LABEL, contacts, "
           "draft-save, draft-open, draft-clear, workspace, history-view, contacts-view, "
           "draft-save-key (inbox: review copy to history), workspace-save, workspace-status, "
           "history-clear, sd-demo unsupported|unformatted|error|corrupt|ready|absent, sd-review, "
           "sd-cancel, sd-confirm ERASE SD, quit\n";
}
int main(int argc, char** argv) {
    if (argc != 1 && (argc != 3 || std::string_view(argv[1]) != "--state-dir" ||
                      !std::filesystem::is_directory(argv[2]))) {
        std::cerr << "Use --state-dir EXISTING_PRIVATE_DIRECTORY\n";
        return 2;
    }
#if defined(__linux__)
    std::optional<meshable::simulator::MountedDirectory> owner;
    std::optional<pager_storage::SessionAccess> session;
    std::optional<meshable::simulator::archive::Shelf> shelf;
    ArchiveBrowser archive_browser;
    std::optional<pager_storage::VfsSdSlots> slots;
    std::optional<pager_storage::VfsWorkspaceSlots> workspace_slots;
    if (argc == 3) {
        owner.emplace(argv[2]);
        if (!owner->ready()) {
            std::cerr << "State directory ownership unavailable; no fallback\n";
            return 2;
        }
        session.emplace(*owner, owner->identity());
        shelf.emplace(*owner, *session);
        slots.emplace(*session, owner->identity().generation, owner->path());
        workspace_slots.emplace(*session, owner->identity().generation, owner->path());
    }
#else
    std::optional<meshable::simulator::DirectorySlots> slots;
    std::optional<meshable::simulator::DirectoryWorkspaceSlots> workspace_slots;
    if (argc == 3) {
        slots.emplace(argv[2]);
        workspace_slots.emplace(argv[2]);
    }
#endif
    std::optional<pager_storage::SdSettings> storage;
    if (slots) storage.emplace(*slots);
    Workspace workspace;
    std::optional<pager_storage::SdWorkspace> workspace_disk;
    StorageRead workspace_status = StorageRead::missing;
    bool workspace_save_failed = false;
    if (workspace_slots) {
        workspace_disk.emplace(*workspace_slots);
        workspace_status = workspace_disk->load(workspace);
    }
    SimAdapter mt(Network::meshtastic), mc(Network::meshcore);
    MessagingService messages(mt, mc);
    Inbox inbox;
    SimPower ports;
    pager_monitor::Monitor monitor(ports, ports);
    Shell ui(messages, inbox, monitor, &workspace);
    Controller controls(ui,
#if defined(__linux__)
                        shelf.has_value()
#else
                        false
#endif
    );
    SimTone tone;
    AlertQueue alert(tone);
    Runtime runtime(ui, controls, messages, inbox, alert);
    pager_monitor::Millis now = 0;
    if (storage) controls.settings().load(*storage);
    controls.workspace_loaded(workspace_disk ? workspace_status : StorageRead::unavailable);
    pager_storage::StorageWorker worker(
        storage ? &*storage : nullptr, workspace_disk ? &*workspace_disk : nullptr
#if defined(__linux__)
        ,
        shelf ? &*shelf : nullptr, &archive_browser, session ? &*session : nullptr
#endif
    );
    using Worker = pager_storage::StorageWorker;
    bool hold_storage = false, task_mode = false;
#if defined(__linux__)
    bool loss_pending = false, loss_reported = false;
#endif
    meshable::simulator::StorageExecutor storage_executor(worker);
    auto tap = [&](Action action) {
        auto r = controls.key(1, true, action);
        controls.key(1, false, action);
        return r;
    };
    std::cout << "Meshable Pager application simulator; no device access or RF.\n";
    help();
    auto sample_power = [&] {
        auto result = ui.poll(now);
        for (unsigned i = 1;
             i < pager_monitor::capture_steps && result == pager_monitor::Poll::sampling; ++i)
            result = ui.poll(now);
        return result;
    };
    sample_power();
    render(ui, now);
    pager_storage::InitializeOffer initialize;
    pager_storage::MediaObservation media{};
    std::uint64_t lease = 0;
#ifdef MESHABLE_HOST_PKI_FIXTURE
    std::optional<meshable::simulator::pki::ReplayFile> replay_file;
    if (owner) replay_file.emplace(*owner, *session);
    meshable::simulator::pki::Receiver pki_receiver(replay_file ? &*replay_file : nullptr);
    std::optional<meshable::simulator::vault::File> fixture_vault;
    if (owner) fixture_vault.emplace(*owner, *session);
    meshable::simulator::mc_group::Receiver mc_group_receiver;
    // One modeled radio ledger across both public fixture paths. Legacy
    // unencoded application submission remains a separate synthetic contract.
    meshable::simulator::FixtureScheduler scheduler(meshable::simulator::group_rule(),
                                                    Network::meshtastic);
    std::optional<meshable::simulator::pki::OutgoingIdFile> outgoing_file;
    if (owner) outgoing_file.emplace(*owner, *session);
    meshable::simulator::DirectFixtureSession direct(scheduler, pki_receiver,
                                                     outgoing_file ? &*outgoing_file : nullptr);
    using LocalSink = meshable::simulator::FixtureScheduler::SinkResult;
    LocalSink next_sink = LocalSink::accepted;
    auto take_sink_fault = [&]() noexcept {
        const auto fault = next_sink;
        next_sink = LocalSink::accepted;
        return fault;
    };
    // One explicit queue-to-wire mapping at a time, sharing the existing
    // scheduler, authenticated receiver, ID custody and checked local sink.
    struct FixtureArm {
        SubmissionTag tag;
        std::uint32_t wire_id;
    };
    std::optional<FixtureArm> fixture_arm, fixture_wait;
    auto fixture_current = [&](const FixtureArm& a) noexcept {
        return messages.active_network() == Network::meshtastic &&
               messages.matches_lifecycle(a.tag.lifecycle) && mt.tx_epoch() != 0 &&
               mt.tx_epoch() == a.tag.epoch;
    };
    auto direct_sink = [&](const meshable::simulator::FixtureScheduler::Attempt& a) noexcept {
        const auto fault = take_sink_fault();
        if (fault != LocalSink::accepted) return fault;
        std::cout << "Public MT encoded fixture: ";
        constexpr char hex[] = "0123456789abcdef";
        for (std::size_t i = 0; i < a.frame.length; ++i) {
            auto b = a.frame.bytes[i];
            std::cout << hex[b >> 4] << hex[b & 15];
        }
        std::cout << '\n' << std::flush;
        return std::cout.good() ? LocalSink::accepted : LocalSink::uncertain;
    };
    auto finish_fixture = [&](ReportKind kind) noexcept {
        if (!fixture_wait) return;
        if (fixture_current(*fixture_wait) && !mt.fixture_report) {
            mt.fixture_report = ProtocolReport{fixture_wait->tag, fixture_wait->wire_id, kind,
                                               ReportOrigin::public_mt_fixture};
            std::cout << "Public MT queue fixture report staged; no delivery proof\n";
        }
        fixture_wait.reset();
    };
    auto retire_fixture = [&]() noexcept {
        fixture_arm.reset();
        if (fixture_wait) {
            direct.cancel();
            fixture_wait.reset();
        }
        mt.fixture_report.reset();
    };
    mt.fixture_submit = [&](const Message& m, SubmissionTag tag, std::uint64_t& key) noexcept {
        using D = meshable::simulator::DirectFixtureSession;
        key = 0;
        if (!fixture_arm || fixture_arm->tag.id != m.id ||
            fixture_arm->tag.lifecycle != tag.lifecycle || fixture_arm->tag.epoch != tag.epoch ||
            !fixture_current(*fixture_arm))
            return Error::invalid;
        // A joined storage executor is a prerequisite for persistent ID custody.
        // Busy is safe here: no ID or sink has been touched.
        if (storage_executor.outstanding()) return Error::busy;
        const auto arm = *fixture_arm;
        fixture_arm.reset();
        if (fixture_wait || mt.fixture_report || direct.busy() || now > UINT64_MAX / 1000)
            return Error::invalid;
        if (!direct.schedule(arm.wire_id, m.text.view(), messages.active_network(), tag.lifecycle,
                             now * 1000, 0))
            return Error::transport;
        meshable::simulator::FixtureScheduler::Attempt attempt{};
        if (!direct.service(messages.active_network(), tag.lifecycle, now * 1000, true, attempt,
                            direct_sink)) {
            const auto state = direct.state();
            direct.cancel();
            return state == D::State::sink_uncertain ? Error::uncertain : Error::transport;
        }
        fixture_wait = arm;
        key = arm.wire_id;
        std::cout << "Public MT queue fixture admitted | local #" << m.id << " | request " << key
                  << "; no RF\n";
        return Error::none;
    };
    auto stage_mc_group = [&](const wire::Frame& frame) {
        meshable::simulator::mc_group::Result result{};
        const auto status = mc_group_receiver.accept(frame, result);
        std::cout << "MC group fixture: " << meshable::simulator::mc_group::status_name(status)
                  << '\n';
        if (status != meshable::simulator::mc_group::Status::accepted) return false;
        return mc.stage(result.message);
    };

#endif
    auto poll_state = [&] {
        // Every mounted-media client remains excluded until the executor joins.
        if (storage_executor.outstanding()) return;
#if defined(__linux__)
        if (owner && loss_pending) {
            owner->recovery_required();
            loss_pending = false;
        }
        if (owner && !owner->poll() && !loss_reported) {
            loss_reported = true;
#ifdef MESHABLE_HOST_PKI_FIXTURE
            pki_receiver.inhibit();
            mt.clear_receive();
            mc.clear_receive();
            if (fixture_wait || mt.fixture_report) mt.advance_epoch();
            retire_fixture();
            direct.inhibit_ids();
            scheduler.cancel();
            if (fixture_vault) {
                if (fixture_vault->dirty())
                    std::cout << "Public vault edits discarded on storage loss\n";
                fixture_vault->block();
            }
#endif
            std::cout << "Storage session retired; RAM retained; disk outcome may be uncertain\n";
            worker.retire_media(controls);
            workspace_status = StorageRead::unavailable;
            media = {pager_storage::MediaKind::io_error, owner->identity().generation};
            initialize.observe(media);
            controls.observe_media(media);
            std::cout
                << "State directory inhibited; restart after inspection; no automatic recovery\n";
        }
#endif
    };
    auto publish_storage = [&]() {
        const auto c = worker.publish(controls);
        if (!c) return false;
        if (c->kind == Worker::Kind::archive_seal) {
            std::cout << "Archive seal: " << pager_app::archive_seal_text(c->seal)
                      << " | RAM unchanged; plaintext diagnostic copy"
                      << (!c->published ? " | original request no longer current" : "") << '\n';
            return c->verified;
        }
        if (c->kind == Worker::Kind::archive_capture) {
            using R = pager_app::ArchiveRead;
            std::cout << "Archive snapshot: "
                      << (!c->published               ? "stale; discarded"
                          : c->archive == R::verified ? "verified"
                          : c->archive == R::empty    ? "empty shelf"
                          : c->archive == R::invalid  ? "invalid shelf; inspect offline"
                                                      : "unavailable")
                      << " | frozen read-only diagnostic view\n";
            return c->verified;
        }
        if (!c->published) {
            std::cout << "Storage completion stale; live RAM retained\n";
            return false;
        }
        if (c->kind == Worker::Kind::settings_revalidate ||
            c->kind == Worker::Kind::workspace_revalidate) {
            std::cout << baseline_check_text(c->baseline) << '\n';
        } else if (c->kind == Worker::Kind::workspace_load) {
            if (c->verified)
                workspace_status = controls.workspace_status() == WorkspaceStatus::recovered
                                       ? StorageRead::recovered
                                       : StorageRead::ok;
            std::cout << (c->verified ? "Workspace reloaded; no disk write"
                                      : "Workspace reload not applied; RAM retained")
                      << '\n';
        } else if (c->kind == Worker::Kind::workspace_save) {
            workspace_save_failed = !c->verified;
            if (c->verified) workspace_status = StorageRead::ok;
            std::cout << (c->verified ? (controls.workspace_changes_pending()
                                             ? "Workspace snapshot saved; newer RAM edits retained"
                                             : "Workspace saved and read back")
                                      : "Workspace not saved; RAM data retained")
                      << '\n';
        } else
            std::cout << (c->verified ? "Settings storage operation verified"
                                      : "Settings storage operation not applied")
                      << '\n';
        return c->verified;
    };
    auto launch_storage = [&]() {
        if (storage_executor.outstanding() || !worker.authorize(controls)) return false;
        const auto ticket = worker.authorized_ticket();
        if (!ticket) {
            std::cout << "Storage request stale before launch\n";
            return false;
        }
        try {
            if (!storage_executor.launch(*ticket)) {
                worker.retire_media(controls);
                std::cout << "Storage executor unavailable; no fallback\n";
                return false;
            }
        } catch (const std::system_error&) {
            worker.retire_media(controls);
            std::cout << "Storage executor unavailable; no fallback\n";
            return false;
        }
        std::cout << "Storage executor launched; join required before media access\n";
        return true;
    };
    auto join_storage = [&]() {
        if (!storage_executor.outstanding()) return false;
        (void)storage_executor.wait_and_collect();
        poll_state();
        std::cout << "Storage executor joined; publication remains explicit\n";
        return true;
    };
    auto collect_storage = [&]() {
        // Only collect automatically after the executor return, not just journal completion. The
        // host still services ticks at input boundaries; this is not a timer task.
        if (task_mode && !hold_storage && storage_executor.returned()) {
            (void)join_storage();
            (void)publish_storage();
        }
    };
    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.size() > 512 &&
            !(line.size() <= 527 &&
              (line.rfind("pki-fixture ", 0) == 0 || line.rfind("mc-group-fixture ", 0) == 0))) {
            std::cout << "Rejected: command too long\n";
            continue;
        }
        std::istringstream input(line);
        std::string cmd, arg;
        input >> cmd;
        bool ok = false;
        if (cmd == "quit") break;
        if (cmd == "help") {
            help();
            continue;
        }
        collect_storage();
        poll_state();
        // Public vault/replay and simulated media maintenance share the owner.
        // They cannot access it until the exact outstanding executor is joined.
        if (storage_executor.outstanding() &&
            (cmd.rfind("vault-", 0) == 0 || cmd.rfind("pki-", 0) == 0 ||
             cmd.rfind("mt-direct-", 0) == 0 || cmd == "tx-fixture" || cmd.rfind("sd-", 0) == 0 ||
             cmd == "archive-seal" || cmd == "archive-find" || cmd == "archive-browse" ||
             cmd == "storage-step" || cmd == "storage-run" || cmd == "storage-launch" ||
             cmd == "storage-task-on" || cmd == "storage-task-off")) {
            std::cout << "Storage executor owns media; join first\n";
            continue;
        }
        // UI commands cannot bypass the wake guard. Synthetic background inputs
        // and service calls remain available while display is off.
        if (!controls.awake() && cmd != "wake" && cmd != "receive" && cmd != "pki-fixture" &&
            cmd != "mc-group-fixture" && cmd != "tick" && cmd != "poll" && cmd != "advance" &&
            cmd != "pump" && cmd != "frame" && cmd != "gauge-fail" && cmd != "charger-fail" &&
            cmd != "alert-fail" && cmd != "stop-fail" && cmd != "tx-busy" &&
            cmd != "tx-uncertain" && cmd != "tx-grant-change" && cmd != "tx-grant-drift" &&
            cmd != "tx-report" && cmd != "storage-step" && cmd != "storage-run" &&
            cmd != "storage-status" && cmd != "storage-loss" && cmd != "storage-join") {
            std::cout << "Screen off: wake first\n";
            continue;
        }
        if (controls.overlay() != Overlay::none && cmd != "select" && cmd != "confirm" &&
            cmd != "next" && cmd != "previous" && cmd != "back" && cmd != "control-center" &&
            cmd != "saver" && cmd != "screen-off" && cmd != "wake" && cmd != "frame" &&
            cmd != "tick" && cmd != "receive" && cmd != "pki-fixture" &&
            cmd != "mc-group-fixture" && cmd != "advance" && cmd != "pump" && cmd != "poll" &&
            cmd != "stop-fail" && cmd != "tx-busy" && cmd != "tx-uncertain" &&
            cmd != "tx-grant-change" && cmd != "tx-grant-drift" && cmd != "tx-report" &&
            cmd != "alert-fail" && cmd != "gauge-fail" && cmd != "charger-fail" &&
            cmd != "storage-loss" && cmd != "storage-join") {
            std::cout << "Close overlay before direct diagnostic command\n";
            continue;
        }
#ifdef MESHABLE_HOST_PKI_FIXTURE
        const auto prior_lifecycle = messages.lifecycle_revision();
#endif
        if (cmd == "confirm" && controls.overlay() != Overlay::none)
            ok = tap(Action::confirm) == ActionResult::accepted;
        else if (cmd == "sd-demo") {
            input >> arg;
            using K = pager_storage::MediaKind;
            auto kind = arg == "unsupported"   ? K::unsupported
                        : arg == "unformatted" ? K::unformatted
                        : arg == "error"       ? K::io_error
                        : arg == "corrupt"     ? K::corrupt_state
                        : arg == "ready"       ? K::supported
                                               : K::absent;
            worker.discard();
            media = {kind, ++lease};
            initialize.observe(media);
            controls.observe_media(media);
            ok = true;
#ifdef MESHABLE_HOST_PKI_FIXTURE
            if (fixture_wait || mt.fixture_report) mt.advance_epoch();
            retire_fixture();
            direct.inhibit_ids();
            scheduler.cancel();
#endif
            std::cout << (initialize.offered() ? "SIMULATED SD: Initialize card? (erases data)"
                                               : "SIMULATED SD: No initialization offered")
                      << '\n';
        } else if (cmd == "sd-review") {
            ok = initialize.review();
            if (ok)
                std::cout << "Back up first. Initialization erases ALL card data. Type sd-confirm "
                             "ERASE SD or sd-cancel. No physical formatter enabled.\n";
        } else if (cmd == "sd-cancel") {
            initialize.cancel();
            ok = true;
        } else if (cmd == "sd-confirm") {
            std::getline(input >> std::ws, arg);
            ok = initialize
                     .confirm(arg, media, controls.awake(),
                              !messages.active_network() && !messages.release_pending())
                     .has_value();
            if (ok)
                std::cout
                    << "SIMULATED initialization request accepted; no card or files changed\n";
        } else if (cmd == "home")
            ok = ui.open(Screen::home);
        else if (cmd == "timer")
            ok = ui.open(Screen::countdown);
        else if (cmd == "networks")
            ok = ui.open(Screen::networks);
        else if (cmd == "mt" || cmd == "mc")
            ok = ui.select(*parse_network(cmd)) == Error::none;
        else if (cmd == "offline")
            ok = ui.offline() == Error::none;
        else if (cmd == "compose") {
            input >> arg;
            auto n = parse_network(arg);
            ok = n && ui.compose(*n);
        } else if (cmd == "to" || cmd == "text") {
            std::getline(input >> std::ws, arg);
            ok = cmd == "to" ? ui.set_destination(arg) : ui.set_text(arg);
        } else if (cmd == "focus") {
            input >> arg;
            ok = (arg == "to" || arg == "text") &&
                 ui.focus(arg == "to" ? Field::destination : Field::body);
        } else if (cmd == "type") {
            std::getline(input >> std::ws, arg);
            if (ui.status().screen == Screen::sd_initialize) {
                ok = true;
                for (char c : arg) {
                    auto r = controls.key(1, true, Action::character, c);
                    controls.key(1, false, Action::character, c);
                    if (r != ActionResult::accepted) ok = false;
                }
            } else if (ui.status().screen == Screen::contacts ||
                       ui.status().screen == Screen::outbox ||
                       ui.status().screen == Screen::workspace) {
                if (arg.size() == 1) {
                    auto r = controls.key(1, true, Action::character, arg[0]);
                    controls.key(1, false, Action::character);
                    ok = r == ActionResult::accepted;
                }
            } else
                ok = arg.size() == 1 && ui.type(arg[0]);
        } else if (cmd == "backspace")
            ok = ui.status().screen == Screen::contacts
                     ? tap(Action::erase) == ActionResult::accepted
                     : ui.backspace();
        else if (cmd == "review")
            ok = ui.review();
        else if (cmd == "edit")
            ok = ui.edit();
        else if (cmd == "confirm" &&
                 ((ui.status().screen == Screen::workspace && controls.focus_index() == 7) ||
                  ui.status().screen == Screen::sd_initialize ||
                  ui.status().screen == Screen::inbox || ui.status().screen == Screen::contacts ||
                  ui.status().screen == Screen::contact_edit ||
                  ui.status().screen == Screen::outbox || ui.status().screen == Screen::countdown ||
                  ui.status().screen == Screen::history ||
                  ui.status().screen == Screen::archive_shelf ||
                  ui.status().screen == Screen::workspace_remove ||
                  ui.status().screen == Screen::draft_replace))
            ok = tap(Action::confirm) == ActionResult::accepted;
        else if (cmd == "confirm") {
            ok = tap(Action::confirm) == ActionResult::accepted;
            if (ok) {
                Message item{};
                if (messages.pending() && messages.queued_at(messages.pending() - 1, item))
                    std::cout << "Queued #" << item.id << " (not delivered)\n";
            }
        } else if (cmd == "discard")
            ok = tap(Action::discard) == ActionResult::accepted;
        else if (cmd == "view-network")
            ok = tap(Action::view_network) == ActionResult::accepted;
        else if (cmd == "resume")
            ok = tap(Action::resume_draft) == ActionResult::accepted;
        else if (cmd == "inbox")
            ok = ui.open(Screen::inbox);
        else if (cmd == "outbox")
            ok = ui.open(Screen::outbox);
        else if (cmd == "dismiss")
            ok = tap(Action::dismiss) == ActionResult::accepted;
        else if (cmd == "receive") {
            std::string peer, body;
            input >> arg >> peer;
            std::getline(input >> std::ws, body);
            auto n = parse_network(arg);
            if (n && !reserved_fixture_label(peer)) {
                auto r = runtime.receive(*n, peer, body);
                ok = r.error == Error::none;
                if (ok || r.error == Error::full || r.error == Error::exhausted)
                    std::cout << "SIMULATED alert request " << name(*n)
                              << (r.alert_suppressed ? " suppressed"
                                  : r.alert_accepted ? " accepted"
                                                     : " rejected")
                              << '\n';
            }
        }
#ifdef MESHABLE_HOST_PKI_FIXTURE
        else if (cmd == "vault-status" || cmd == "vault-init" || cmd == "vault-open" ||
                 cmd == "vault-edit" || cmd == "vault-save" || cmd == "vault-lock") {
            using namespace meshable::simulator::vault;
            const auto screen = ui.status().screen;
            const bool offline = !messages.active_network() && !messages.release_pending() &&
                                 screen != Screen::sd_initialize &&
                                 screen != Screen::workspace_remove &&
                                 screen != Screen::draft_replace && screen != Screen::review;
            if (!fixture_vault)
                std::cout << "Public vault unavailable: mounted state directory required\n";
            else if (cmd == "vault-status") {
                std::cout << "Public vault: "
                          << (fixture_vault->blocked()    ? "blocked"
                              : fixture_vault->unlocked() ? "unlocked"
                                                          : "locked");
                if (fixture_vault->unlocked()) {
                    const auto p = fixture_vault->profile();
                    std::cout << " | generation " << fixture_vault->generation() << " | MT fixture "
                              << p.mt << " | MC fixture " << p.mc
                              << (fixture_vault->dirty() ? " | unsaved" : " | saved");
                }
                std::cout << " | production disabled\n";
                ok = true;
            } else if (!offline)
                std::cout << "Public vault maintenance requires awake offline non-review state\n";
            else if (cmd == "vault-init" || cmd == "vault-open" || cmd == "vault-lock") {
                std::getline(input >> std::ws, arg);
                if (cmd == "vault-init")
                    ok = arg == "INITIALIZE PUBLIC VAULT" && fixture_vault->initialize();
                else if (cmd == "vault-open")
                    ok = fixture_vault->unlock(arg);
                else if ((arg.empty() && !fixture_vault->dirty()) ||
                         arg == "DISCARD PUBLIC EDITS") {
                    fixture_vault->lock();
                    ok = true;
                }
            } else if (cmd == "vault-edit") {
                std::string number, extra;
                input >> arg >> number;
                const auto network = parse_network(arg);
                if (network && !number.empty() && number.size() <= 4 &&
                    number.find_first_not_of("0123456789") == std::string::npos &&
                    !(input >> extra)) {
                    unsigned n = 0;
                    for (char c : number)
                        n = n * 10 + static_cast<unsigned>(c - '0');
                    auto profile = fixture_vault->profile();
                    if (*network == Network::meshtastic)
                        profile.mt = n;
                    else
                        profile.mc = n;
                    ok = fixture_vault->edit(profile);
                }
            } else {
                std::string extra;
                if (!(input >> extra)) {
                    ok = fixture_vault->save();
                    if (!ok && fixture_vault->blocked())
                        std::cout
                            << "Public vault save rejected; locked and blocked, inspect offline\n";
                }
            }
        } else if (cmd == "pki-provider") {
            using namespace meshable::simulator::pki;
            std::cout << "PKI provider headers: " << provider_headers()
                      << " | loaded: " << provider_runtime() << " | "
                      << (provider_versions_match() ? "version numbers match" : "version mismatch")
                      << " | public fixtures only; production disabled\n";
            ok = true;
        } else if (cmd == "pki-ledger-status") {
            std::cout << "PKI fixture ledger: " << pki_receiver.storage_status() << " | accepted "
                      << pki_receiver.accepted() << "/64\n";
            ok = true;
        } else if (cmd == "pki-ledger-init") {
            std::getline(input >> std::ws, arg);
            if (arg == "INITIALIZE PUBLIC FIXTURE" && !messages.active_network() &&
                !messages.release_pending())
                ok = pki_receiver.initialize();
            std::cout << "PKI fixture ledger: " << pki_receiver.storage_status()
                      << "; no production trust or rollback protection\n";
        } else if (cmd == "fixture-sink-reject" || cmd == "fixture-sink-uncertain") {
            next_sink = cmd == "fixture-sink-reject" ? LocalSink::rejected : LocalSink::uncertain;
            ok = true;
        } else if (cmd == "mc-group-status") {
            std::cout << "MC group fixture ledger: volatile | accepted "
                      << mc_group_receiver.count() << "/64 | local schedule "
                      << (scheduler.pending_for(Network::meshcore) ? "pending" : "empty")
                      << " | sender unverified; no RF\n";
            ok = true;
        } else if (cmd == "mc-group-cancel")
            ok = scheduler.pending_for(Network::meshcore) && scheduler.cancel();
        else if (cmd == "mc-group-fixture") {
            std::string extra;
            input >> arg;
            wire::Frame f{};
            if (messages.active_network() != Network::meshcore || !mc.can_stage() ||
                (input >> extra))
                std::cout
                    << "MC group fixture blocked: active MC and empty receive slot required\n";
            else if (wire::decode_hex(Network::meshcore, arg, f) != wire::Status::ok)
                std::cout << "MC group fixture rejected: invalid frame\n";
            else
                ok = stage_mc_group(f);
        } else if (cmd == "mc-group-schedule") {
            std::string delay_arg, stamp_arg, body;
            input >> delay_arg >> stamp_arg;
            std::getline(input >> std::ws, body);
            auto number = [](const std::string& str, std::uint64_t max, std::uint64_t& out) {
                if (str.empty()) return false;
                std::uint64_t n = 0;
                for (char c : str) {
                    if (c < '0' || c > '9' || n > (max - static_cast<unsigned>(c - '0')) / 10)
                        return false;
                    n = n * 10 + static_cast<unsigned>(c - '0');
                }
                out = n;
                return true;
            };
            std::uint64_t delay = 0, stamp = 0;
            wire::Frame f{};
            if (messages.active_network() == Network::meshcore && now <= UINT64_MAX / 1000 &&
                number(delay_arg, 60000, delay) && number(stamp_arg, UINT32_MAX, stamp) &&
                meshable::simulator::mc_group::encode(static_cast<std::uint32_t>(stamp), body, f) ==
                    meshable::simulator::mc_group::Status::accepted) {
                ok = scheduler.schedule(f, EmissionIntent::user, messages.lifecycle_revision(),
                                        now * 1000, delay * 1000, 5000000);
            }
            if (ok) std::cout << "Public MC local loopback scheduled; no RF or delivery promise\n";
        } else if (cmd == "mt-direct-id-status" || cmd == "mt-direct-id-init") {
            if (cmd == "mt-direct-id-status")
                ok = true;
            else {
                std::getline(input >> std::ws, arg);
                const auto screen = ui.status().screen;
                if (arg == "INITIALIZE PUBLIC OUTGOING" && !messages.active_network() &&
                    !messages.release_pending() && screen != Screen::sd_initialize &&
                    screen != Screen::workspace_remove && screen != Screen::draft_replace &&
                    screen != Screen::review)
                    ok = direct.initialize_ids();
            }
            std::cout << "MT outgoing ID ledger: " << direct.id_status() << " | highest "
                      << direct.highest_id() << " | reserved " << direct.reserved_ids()
                      << "/64 | next " << direct.next_id()
                      << "; public fixtures only; no rollback protection\n";
        } else if (cmd == "mt-direct-status") {
            std::cout << "MT direct fixture: " << direct.status() << " | request "
                      << direct.request() << " | reason " << unsigned(direct.reason())
                      << " | no RF or delivery\n";
            ok = true;
        } else if (cmd == "mt-direct-cancel")
            ok = !fixture_wait && direct.cancel();
        else if (cmd == "mt-direct-schedule" || cmd == "mt-direct-next") {
            std::string delay_arg, id_arg, body;
            input >> delay_arg;
            if (cmd == "mt-direct-schedule")
                input >> id_arg;
            else
                id_arg = std::to_string(direct.next_id());
            std::getline(input >> std::ws, body);
            auto number = [](const std::string& str, std::uint64_t max, std::uint64_t& out) {
                if (str.empty()) return false;
                std::uint64_t n = 0;
                for (char c : str) {
                    if (c < '0' || c > '9' || n > (max - static_cast<unsigned>(c - '0')) / 10)
                        return false;
                    n = n * 10 + static_cast<unsigned>(c - '0');
                }
                out = n;
                return true;
            };
            std::uint64_t delay = 0, id = 0;
            if (!fixture_wait && !fixture_arm && now <= UINT64_MAX / 1000 &&
                number(delay_arg, 60000, delay) && number(id_arg, UINT32_MAX, id))
                ok =
                    direct.schedule(static_cast<std::uint32_t>(id), body, messages.active_network(),
                                    messages.lifecycle_revision(), now * 1000, delay * 1000);
            if (ok)
                std::cout << "Public MT direct fixture scheduled; no RF or delivery promise\n";
            else
                std::cout << "Public MT direct fixture not scheduled | " << direct.id_status()
                          << " | highest " << direct.highest_id()
                          << "; committed IDs are not reused\n";
        } else if (cmd == "tx-fixture") {
            std::string local, wire_id, extra;
            input >> local >> wire_id;
            auto number = [](const std::string& v, std::uint32_t& n) {
                const auto r = std::from_chars(v.data(), v.data() + v.size(), n);
                return r.ec == std::errc{} && r.ptr == v.data() + v.size() && n;
            };
            std::uint32_t id{}, request{};
            Message queued{};
            if (!(input >> extra) && number(local, id) && number(wire_id, request) &&
                !fixture_arm && !fixture_wait && !mt.fixture_report && !direct.busy() &&
                messages.active_network() == Network::meshtastic && mt.tx_epoch() &&
                messages.lifecycle_revision() != UINT64_MAX && messages.find_queued(id, queued) &&
                queued.network == Network::meshtastic && queued.tx_epoch == mt.tx_epoch() &&
                queued.destination.view() == SimAdapter::fixture_destination && direct.next_id() &&
                request >= direct.next_id()) {
                fixture_arm =
                    FixtureArm{{id, messages.lifecycle_revision(), mt.tx_epoch()}, request};
                ok = true;
                std::cout << "Public MT queue fixture armed | local #" << id << " | request "
                          << request << "; no RF\n";
            }
        } else if (cmd == "pki-fixture") {
            using namespace meshable::simulator::pki;
            std::string extra;
            input >> arg;
            wire::Frame frame{};
            Result result{};
            if (messages.active_network() != Network::meshtastic || !mt.can_stage() ||
                (input >> extra))
                std::cout << "PKI fixture blocked: active MT and empty fixture slot required\n";
            else if (wire::decode_hex(Network::meshtastic, arg, frame) != wire::Status::ok)
                std::cout << "PKI fixture rejected: invalid frame\n";
            else {
                const auto ingress = now <= UINT64_MAX / 1000
                                         ? direct.receive(frame, result, messages.active_network(),
                                                          messages.lifecycle_revision(), now * 1000)
                                         : meshable::simulator::DirectFixtureSession::Ingress{
                                               meshable::simulator::pki::Status::bad_frame, false};
                const auto status = ingress.status;
                std::cout << "PKI fixture: " << status_name(status) << '\n';
                if (status == meshable::simulator::pki::Status::text) {
                    ok = mt.stage(result.text);
                } else if (status == meshable::simulator::pki::Status::routing) {
                    std::cout << "Request " << result.routing.request_id << " | reason "
                              << unsigned(result.routing.reason) << " | no delivery update\n";
                    if (ingress.matched) {
                        std::cout << "Matched public MT fixture routing; no delivery update\n";
                        if (fixture_wait && fixture_wait->wire_id == result.routing.request_id)
                            finish_fixture(result.routing.reason == 0 ? ReportKind::response
                                                                      : ReportKind::negative);
                    }
                    ok = true;
                }
            }
        }
#endif
        else if (cmd == "control-center")
            ok = tap(Action::control_center) == ActionResult::accepted;
        else if (cmd == "saver")
            ok = tap(Action::toggle_saver) == ActionResult::accepted;
        else if (cmd == "screen-off") {
            initialize.cancel();
            ok = tap(Action::screen_off) == ActionResult::accepted;
        } else if (cmd == "wake") {
            tap(Action::select);
            ok = controls.awake();
        } else if (cmd == "tick") {
#ifdef MESHABLE_HOST_PKI_FIXTURE
            using S = meshable::simulator::FixtureScheduler;
            S::Attempt attempt{};
            if (now > UINT64_MAX / 1000) {
                direct.cancel();
                scheduler.uncertain();
            } else if (messages.active_network() == Network::meshtastic) {
                if (direct.service(messages.active_network(), messages.lifecycle_revision(),
                                   now * 1000, !storage_executor.outstanding(), attempt,
                                   direct_sink)) {
                    std::cout << "Public MT direct fixture admitted | request " << direct.request()
                              << " | " << attempt.frame.length << " bytes; no RF\n";
                }
                (void)scheduler.advance(now * 1000);
            } else {
                auto sink = [&](const S::Attempt& a) noexcept {
                    const auto fault = take_sink_fault();
                    if (fault != LocalSink::accepted) return fault;
                    return stage_mc_group(a.frame) ? LocalSink::accepted : LocalSink::rejected;
                };
                const auto state =
                    scheduler.service(messages.active_network(), messages.lifecycle_revision(),
                                      now * 1000, mc.can_stage(), attempt, sink);
                if (state == S::State::admitted) {
                    std::cout << "Public MC local loopback admitted #" << attempt.id << " | "
                              << attempt.frame.length << " bytes; no RF\n";
                } else if (state == S::State::sink_rejected || state == S::State::sink_uncertain)
                    std::cout << "Public MC local sink "
                              << (state == S::State::sink_rejected
                                      ? "rejected"
                                      : "uncertain (dispatcher inhibited)")
                              << "; no retry\n";
                else if (state == S::State::stale || state == S::State::expired ||
                         state == S::State::rejected)
                    std::cout << "Public MC local loopback canceled or rejected\n";
            }
#endif
            auto t = runtime.tick(now);
            ok = true;
            if (t.transmit == PumpState::held)
                std::cout << "Runtime TX held; no submission attempted\n";
            else if (t.transmit != PumpState::idle)
                std::cout << "Runtime TX #" << t.outcome.id << ": "
                          << frame_delivery(t.outcome.delivery) << "\n";
        } else if (cmd == "alert-fail") {
            tone.fail = !tone.fail;
            ok = true;
        } else if (cmd == "frame") {
            auto f = make_frame(ui, controls, now, runtime.alert_failures(), alert.failures(),
                                runtime.suppressed_alerts(), &runtime.receive_health(),
                                runtime.alert_lifecycle());
            if (f.blank)
                std::cout << "[SCREEN OFF]\n";
            else
                for (auto& row : f.lines)
                    std::cout << row.data() << '\n';
            ok = true;
        } else if (cmd == "settings")
            ok = ui.open(Screen::settings);
        else if (cmd == "workspace")
            ok = ui.open(Screen::workspace);
        else if (cmd == "history-view")
            ok = ui.open(Screen::history);
        else if (cmd == "contacts-view")
            ok = ui.open(Screen::contacts);
        else if (cmd == "draft-save-key")
            ok = tap(Action::save_draft) == ActionResult::accepted;
        else if (cmd == "next" || cmd == "previous")
            ok = controls.rotate(cmd == "next") == ActionResult::accepted;
        else if (cmd == "select")
            ok = tap(Action::select) == ActionResult::accepted;
        else if (cmd == "back")
            ok = tap(Action::back) == ActionResult::accepted;
        else if (cmd == "save")
            ok = controls.settings().request_save();
        else if (cmd == "reload")
            ok = controls.request_settings_reload();
        else if (cmd == "settings-recheck")
            ok = controls.settings().request_revalidation();
        else if (cmd == "workspace-recheck")
            ok = controls.request_workspace_save(true);
        else if (cmd == "workspace-reload")
            ok = controls.request_workspace_reload();
        else if (cmd == "storage-hold") {
            hold_storage = true;
            ok = true;
        } else if (cmd == "storage-run") {
            hold_storage = false;
            ok = true;
        } else if (cmd == "storage-task-on" && worker.phase() == Worker::Phase::idle) {
            task_mode = true;
            ok = true;
            std::cout << "Storage task mode enabled\n";
        } else if (cmd == "storage-task-off" && worker.phase() == Worker::Phase::idle) {
            task_mode = false;
            ok = true;
            std::cout << "Storage cooperative mode enabled\n";
        } else if (cmd == "storage-launch" && hold_storage &&
                   worker.phase() == Worker::Phase::captured)
            ok = launch_storage();
        else if (cmd == "storage-join") {
            if (storage_executor.outstanding())
                ok = join_storage();
            else {
                std::cout << "No outstanding executor\n";
                ok = true;
            }
        }
#if defined(__linux__)
        else if (cmd == "storage-loss" && owner) {
            // Explicit synthetic notification, not removal or physical eject.
            // Do not touch the actual mounted owner until the executor joins.
            loss_pending = true;
            const bool drained = worker.retire_media(controls);
            workspace_status = StorageRead::unavailable;
            std::cout << "SIMULATED storage loss; RAM retained; "
                      << (drained ? "ticket revoked or drained" : "executor must drain")
                      << "; restart after inspection\n";
            ok = true;
        }
#endif
        else if (cmd == "storage-status") {
            if (storage_executor.outstanding())
                std::cout << "Storage worker: executor-owned | join required\n";
            else
                std::cout << "Storage worker: "
                          << (worker.retired()                            ? "retired"
                              : worker.phase() == Worker::Phase::idle     ? "idle"
                              : worker.phase() == Worker::Phase::captured ? "captured"
                                                                          : "completed")
                          << (hold_storage ? " | held" : " | automatic") << '\n';
            ok = true;
        } else if (cmd == "storage-step" && hold_storage) {
            if (worker.phase() == Worker::Phase::captured) {
                ok = worker.dispatch(controls);
                poll_state();
            } else if (worker.phase() == Worker::Phase::completed) {
                (void)publish_storage();
                ok = true;
            }
        }
#if defined(__linux__)
        else if (cmd == "archive-seal" || cmd == "archive-find" || cmd == "archive-browse") {
            using namespace meshable::simulator::archive;
            const auto screen = ui.status().screen;
            const bool offline = !messages.active_network() && !messages.release_pending() &&
                                 screen != Screen::sd_initialize &&
                                 screen != Screen::workspace_remove &&
                                 screen != Screen::draft_replace && screen != Screen::review;
            if (!shelf || !offline || worker.phase() != Worker::Phase::idle ||
                controls.workspace_save_requested() || controls.settings().request())
                std::cout << "Archive shelf requires awake offline idle mounted owner\n";
            else if (cmd == "archive-browse") {
                ok = controls.request_archive_browse();
            } else if (cmd == "archive-seal") {
                std::getline(input >> std::ws, arg);
                if (arg == "SEAL HISTORY") ok = controls.request_archive_seal();
            } else {
                std::string network, number, query;
                input >> network >> number;
                std::getline(input >> std::ws, query);
                auto n = parse_network(network);
                if ((n || network == "all") && !number.empty() && number.size() <= 2 &&
                    number.find_first_not_of("0123456789") == std::string::npos) {
                    unsigned page = 0;
                    for (char c : number)
                        page = page * 10 + static_cast<unsigned>(c - '0');
                    Page result{};
                    const auto status = page ? shelf->find(n, query, page - 1, result)
                                             : meshable::simulator::archive::Status::bad_query;
                    std::cout << "Archive shelf: " << status_name(status) << '\n';
                    ok = status == meshable::simulator::archive::Status::ok ||
                         status == meshable::simulator::archive::Status::missing;
                    if (ok) {
                        std::cout << "Segments " << result.segments << "/" << capacity
                                  << " | Entries " << result.entries << " | Matches "
                                  << result.matches << " | Page " << page << '\n';
                        for (unsigned i = 0; i < result.count; ++i) {
                            const auto& row = result.rows[i];
                            const auto& e = row.message;
                            std::cout
                                << "Shelf " << row.segment + 1 << ":" << row.entry + 1 << " "
                                << name(e.network) << " "
                                << (e.kind == HistoryKind::queued
                                        ? "Queued (not delivered)"
                                        : ingress_label(history_origin(e.kind), e.peer.view()))
                                << " | ";
                            print_safe(e.peer.view());
                            std::cout << ": ";
                            print_safe(e.body.view());
                            std::cout << '\n';
                        }
                    }
                }
            }
        }
#endif
        else if (cmd == "archive-on" || cmd == "archive-off") {
            workspace.set_recording(cmd == "archive-on");
            ok = true;
        } else if (cmd == "history") {
            for (std::size_t i = 0; i < workspace.history_size(); ++i) {
                auto e = workspace.history(i);
                std::cout << (e->kind != HistoryKind::queued ? "Archived RX "
                                                             : "Archived queued (not delivered) ")
                          << name(e->network) << " ";
                print_safe(e->peer.view());
                std::cout << ": ";
                print_safe(e->body.view());
                std::cout << '\n';
                if (e->kind != HistoryKind::queued &&
                    (fixture_history(e->kind) || reserved_fixture_label(e->peer.view())))
                    std::cout << "Archive origin: "
                              << ingress_label(history_origin(e->kind), e->peer.view())
                              << " | no reply\n";
            }
            ok = true;
        } else if (cmd == "history-clear") {
            ok = ui.open(Screen::history) && tap(Action::dismiss) == ActionResult::accepted;
        } else if (cmd == "contact") {
            std::string peer, label;
            input >> arg >> peer;
            std::getline(input >> std::ws, label);
            auto n = parse_network(arg);
            ok = n && workspace.put_contact(*n, peer, label);
        } else if (cmd == "contacts") {
            for (std::size_t i = 0; i < workspace.contact_size(); ++i) {
                auto c = workspace.contact(i);
                std::cout << "Contact " << name(c->network) << " ";
                print_safe(c->peer.view());
                std::cout << " ";
                print_safe(c->label.view());
                std::cout << '\n';
            }
            ok = true;
        } else if (cmd == "draft-save")
            ok = tap(Action::save_draft) == ActionResult::accepted;
        else if (cmd == "draft-open")
            ok = ui.restore_draft(workspace);
        else if (cmd == "draft-clear") {
            if (ui.open(Screen::workspace)) {
                for (unsigned i = 0; i < workspace_items && controls.focus_index() != 2; ++i)
                    controls.rotate(true);
                ok = tap(Action::dismiss) == ActionResult::accepted;
            }
        } else if (cmd == "workspace-save") {
            ok = controls.request_workspace_save();
        } else if (cmd == "workspace-status") {
            const char* state =
                workspace_status == StorageRead::ok            ? "loaded/saved"
                : workspace_status == StorageRead::recovered   ? "recovered; writes locked"
                : workspace_status == StorageRead::unsupported ? "unsupported schema; writes locked"
                : workspace_status == StorageRead::invalid     ? "invalid; writes locked"
                : workspace_status == StorageRead::unavailable ? "unavailable"
                                                               : "missing";
            std::cout << "Workspace disk: " << state
                      << (workspace_save_failed ? " | Last save failed" : "")
                      << (controls.workspace_status() == WorkspaceStatus::baseline_checked ? " | "
                                                                                           : "")
                      << (controls.workspace_status() == WorkspaceStatus::baseline_checked
                              ? baseline_check_text(controls.workspace_baseline_check())
                              : "")
                      << " | Archive " << (workspace.recording() ? "ON" : "OFF") << " | History "
                      << workspace.history_size() << " | Contacts " << workspace.contact_size()
                      << " | Dropped " << workspace.dropped() << " | Saved draft "
                      << (workspace.draft() ? "yes" : "no") << '\n';
            ok = true;
        } else if (cmd == "power")
            ok = ui.open(Screen::power);
        else if (cmd == "diagnostics")
            ok = ui.open(Screen::diagnostics);
        else if (cmd == "poll")
            ok = sample_power() == pager_monitor::Poll::sampled;
        else if (cmd == "advance") {
            std::uint64_t ms{};
            if (input >> arg && arg.find_first_not_of("0123456789") == std::string::npos) {
                std::istringstream number(arg);
                if (number >> ms && ms <= std::numeric_limits<std::uint64_t>::max() - now) {
                    now += ms;
                    ok = true;
                }
            }
        } else if (cmd == "pump") {
            Outcome o{};
            const auto state = messages.pump_step(o);
            ok = state != PumpState::idle;
            if (state == PumpState::held)
                std::cout << "TX held; no submission attempted\n";
            else if (ok)
                std::cout << "Outcome #" << o.id << ": " << frame_delivery(o.delivery) << '\n';
        } else if (cmd == "gauge-fail") {
            ports.gauge_fail = !ports.gauge_fail;
            ok = true;
        } else if (cmd == "charger-fail") {
            ports.charger_fail = !ports.charger_fail;
            ok = true;
        } else if (cmd == "stop-fail") {
            input >> arg;
            auto n = parse_network(arg);
            if (n) {
                auto& a = *n == Network::meshcore ? mc : mt;
                a.fail_stop = !a.fail_stop;
                ok = true;
            }
        } else if (cmd == "tx-grant-change" || cmd == "tx-grant-drift") {
            input >> arg;
            auto n = parse_network(arg);
            if (n) {
                auto& a = *n == Network::meshcore ? mc : mt;
                if (cmd == "tx-grant-change") {
                    a.advance_epoch();
                    std::cout << "SIMULATED TX grant changed\n";
                } else
                    a.drift_on_submit = true;
                ok = true;
            }
        } else if (cmd == "tx-track") {
            input >> arg;
            auto n = parse_network(arg);
            if (n && messages.active_network() == n) {
                auto& a = *n == Network::meshcore ? mc : mt;
                a.track_next = true;
                ok = true;
            }
        } else if (cmd == "tx-report") {
            std::string kind, extra;
            input >> arg >> kind;
            auto n = parse_network(arg);
            if (n && !(input >> extra) &&
                (kind == "response" || kind == "negative" || kind == "timeout")) {
                auto& a = *n == Network::meshcore ? mc : mt;
                ok = a.stage_report(kind == "response"   ? ReportKind::response
                                    : kind == "negative" ? ReportKind::negative
                                                         : ReportKind::timeout);
                if (ok) std::cout << "SIMULATED report staged; no delivery proof\n";
            }
        } else if (cmd == "tx-busy" || cmd == "tx-uncertain") {
            input >> arg;
            auto n = parse_network(arg);
            if (n) {
                auto& a = *n == Network::meshcore ? mc : mt;
                a.next_submit = cmd == "tx-busy" ? Error::busy : Error::uncertain;
                ok = true;
            }
        }
        if (controls.initialization_requested()) {
            const auto request = controls.take_initialization(
                media, !storage_executor.outstanding() && !messages.active_network() &&
                           !messages.release_pending());
            std::cout << (request ? "SIMULATED native initialization request; no media changed"
                                  : "Native initialization rejected")
                      << '\n';
        }
        if (!storage_executor.outstanding()) (void)worker.capture(controls);
        if (!hold_storage && !storage_executor.outstanding()) {
            if (worker.phase() == Worker::Phase::captured) {
                if (task_mode)
                    ok = launch_storage() && ok;
                else {
                    (void)worker.dispatch(controls);
                    poll_state();
                }
            }
            if (!storage_executor.outstanding() && worker.phase() == Worker::Phase::completed) {
                const bool applied = publish_storage();
                if (cmd == "save" || cmd == "reload" || cmd == "settings-recheck" ||
                    cmd == "workspace-recheck" || cmd == "workspace-reload" ||
                    cmd == "archive-browse" || cmd == "archive-seal")
                    ok = ok && applied;
            }
        }
#ifdef MESHABLE_HOST_PKI_FIXTURE
        if (fixture_arm) {
            Message q{};
            if (!fixture_current(*fixture_arm) || !messages.find_queued(fixture_arm->tag.id, q))
                fixture_arm.reset();
        }
        if (fixture_wait && !fixture_current(*fixture_wait)) retire_fixture();
        if (now <= UINT64_MAX / 1000)
            direct.advance(messages.active_network(), messages.lifecycle_revision(), now * 1000);
        else {
            if (fixture_wait || mt.fixture_report) mt.advance_epoch();
            retire_fixture();
            direct.cancel();
            scheduler.uncertain();
        }
        if (fixture_wait &&
            direct.state() == meshable::simulator::DirectFixtureSession::State::expired)
            finish_fixture(ReportKind::timeout);
        if (fixture_wait &&
            direct.state() != meshable::simulator::DirectFixtureSession::State::awaiting) {
            mt.advance_epoch();
            retire_fixture();
        }
        if (prior_lifecycle != messages.lifecycle_revision()) {
            retire_fixture();
            direct.cancel();
            if (scheduler.pending_for(Network::meshcore) && scheduler.cancel())
                std::cout << "Public MC local loopback canceled on network transition\n";
            const auto active = messages.active_network();
            if (active && now <= UINT64_MAX / 1000)
                (void)scheduler.configure(*active == Network::meshcore
                                              ? meshable::simulator::group_profile()
                                              : meshable::simulator::direct_profile(),
                                          now * 1000);
        }
        if (fixture_vault && fixture_vault->unlocked() &&
            (!controls.awake() || messages.active_network() || messages.release_pending() ||
             controls.overlay() != Overlay::none || ui.status().screen == Screen::sd_initialize ||
             ui.status().screen == Screen::workspace_remove ||
             ui.status().screen == Screen::draft_replace || ui.status().screen == Screen::review)) {
            if (fixture_vault->dirty())
                std::cout << "Public vault edits discarded on automatic lock\n";
            fixture_vault->lock();
            std::cout << "Public vault automatically locked\n";
        }
#endif
        poll_state();
        if (!ok) std::cout << "Rejected or not due\n";
        std::cout << (controls.energy().mode == EnergyMode::saver ? "ENERGY SAVER ON"
                                                                  : "Energy Saver OFF")
                  << " | " << (controls.awake() ? "Screen on" : "Screen off") << '\n';
        if (controls.awake()) render(ui, now);
    }
    if (storage_executor.outstanding()) {
        (void)storage_executor.wait_and_collect();
        worker.discard();
        std::cout << "Storage executor drained on exit; completion not published\n";
    }
    ui.close_archive();
    if (messages.shutdown() != Error::none) {
        std::cout << "Simulated release remains uncertain\n";
        return 1;
    }
    return 0;
}
