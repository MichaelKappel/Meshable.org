#pragma once
#include "shell.hpp"
#include "meshable/portable_profile.hpp"
#include "meshable/contacts/app.hpp"
#include "input_gate.hpp"
#include "energy.hpp"
#include "countdown.hpp"
#include "preferences.hpp"
#include "../storage/sd_initialize.hpp"
namespace meshable::pager_app {
// Board key-map and display renderer remain external. This controller consumes
// debounced logical actions with stable key IDs; no guessed keyboard matrix.
enum class Action {
    previous,
    next,
    select,
    back,
    confirm,
    discard,
    dismiss,
    character,
    erase,
    toggle_saver,
    screen_off,
    save_draft,
    control_center,
    resume_draft,
    view_network,
    toggle_keyboard_light
};
enum class ActionResult { consumed, accepted, rejected };
inline constexpr std::size_t home_items = 10, network_items = 5, settings_items = 7,
                             workspace_items = 7;
enum class Overlay {
    none,
    controls,
    network_review,
    archive_seal_review,
    inbox_review,
    draft_discard_review,
    outbox_edit_review,
    inbox_cleanup_review,
    contact_actions,
    conversation_draft_review,
    queue_resume_review,
    settings_reload_review,
    history_capture_review
};
enum class NetworkActionResult { none, applied, cancelled, stale, blocked };
struct NetworkReview {
    std::optional<dualmesh::Network> target;
    std::uint64_t revision;
    bool from_controls;
};
enum class WorkspaceStatus {
    unavailable,
    missing,
    loaded,
    recovered,
    invalid,
    requested,
    saved,
    failed,
    unsupported,
    baseline_requested,
    baseline_checked,
    reload_requested,
    reload_canceled,
    reload_missing,
    reload_failed
};
struct ArchiveOpenRequest {
    std::uint64_t id{}, network_revision{}, navigation_revision{};
    Screen screen{};
    bool seal{};
    std::uint64_t workspace_revision{};
};
struct ArchiveSealOutcome {
    std::uint64_t id{};
    ArchiveSeal result{ArchiveSeal::canceled};
    bool current{};
};
struct SettingsReloadReview {
    std::uint64_t preferences{}, network{}, navigation{};
};
struct WorkspaceSaveRequest {
    std::uint64_t id{}, revision{};
    bool revalidate{}, reload{};
    std::uint64_t network_revision{}, navigation_revision{};
};
class Controller final {
public:
    explicit Controller(Shell& shell, bool archive_available = false) noexcept
        : shell_(shell), archive_available_(archive_available) {
        if (const auto* w = shell_.workspace();
            w && !w->history_size() && !w->contact_size() && !w->draft() && !w->recording())
            saved_revision_ = w->revision();
    }
    Controller(const Controller&) = delete;
    Controller& operator=(const Controller&) = delete;
    void sleep() noexcept {
        if (book_) book_->cancel_setup();
        cancel_settings_reload();
        cancel_workspace_reload();
        archive_request_.reset();
        shell_.close_archive();
        if (awake()) ++input_revision_;
        cancel_overlay();
        cancel_initialization();
        cancel_removal();
        cancel_draft_replacement();
        shell_.abort_outbox_cancel();
        gate_.sleep();
    }
    // Bluetooth contacts: an optional full-screen app opened with B on Home.
    void bind_bluetooth(contacts::App* app, std::uint64_t now) noexcept {
        bt_ = app;
        bt_time_ = now;
    }
    bool bluetooth_active() const noexcept { return bt_ && bt_->active(); }
    // A new message wakes a dark screen, as a pager should. Held keys still
    // block the wake so a press in progress is never misread.
    bool wake_for_message() noexcept {
        if (!gate_.wake_from_rotation()) return false;
        activity_ = true;
        ++input_revision_;
        return true;
    }
    void bind_notebook(portable::Notebook* book, std::uint64_t now) noexcept {
        book_ = book;
        book_time_ = now;
    }
    // Retain edge tracking while draining FIFO bytes from the previous user.
    void drain_profile_input() noexcept { draining_ = true; }
    void profile_input_idle() noexcept { draining_ = false; }
    Overlay overlay() const noexcept { return overlay_; }
    bool queue_resume_current() const noexcept {
        return queue_resume_review_ && shell_.queue_resume_current(*queue_resume_review_);
    }
    bool outbox_edit_current() const noexcept {
        return outbox_edit_review_ && shell_.outbox_edit_current(*outbox_edit_review_);
    }
    bool conversation_draft_current() const noexcept {
        return conversation_draft_review_ &&
               shell_.conversation_draft_current(*conversation_draft_review_);
    }
    bool draft_discard_current() const noexcept {
        return draft_discard_review_ && shell_.draft_discard_current(*draft_discard_review_);
    }
    std::size_t home_item_count() const noexcept {
        return home_items + (shell_.draft_paused() ? 1u : 0u);
    }
    std::size_t overlay_focus() const noexcept { return overlay_focus_; }
    bool inbox_cleanup_current() const noexcept {
        return inbox_cleanup_review_ && shell_.inbox_cleanup_current(*inbox_cleanup_review_);
    }
    std::size_t inbox_cleanup_count() const noexcept {
        return inbox_cleanup_review_ ? inbox_cleanup_review_->count : 0;
    }
    bool history_capture_current() const noexcept {
        return history_capture_review_ && shell_.history_capture_current(*history_capture_review_);
    }
    bool inbox_review_current() const noexcept {
        return inbox_review_ && shell_.inbox_review_current(*inbox_review_);
    }
    const std::optional<Contact>& contact_action() const noexcept { return contact_action_; }
    bool contact_action_current() const noexcept {
        const auto* w = shell_.workspace();
        if (!contact_action_ || !w || shell_.status().screen != Screen::contacts ||
            !w->matches_contacts(contact_action_revision_) ||
            !shell_.navigation_current(contact_action_navigation_))
            return false;
        const auto index = shell_.contact_index_at(focus_);
        const auto* c = index ? w->contact(*index) : nullptr;
        return c && c->network == contact_action_->network &&
               c->peer.view() == contact_action_->peer.view() &&
               c->label.view() == contact_action_->label.view();
    }
    bool inbox_capture_offered() const noexcept { return inbox_capture_offered_; }
    bool inbox_review_unread() const noexcept { return inbox_review_ && inbox_review_->unread; }
    const std::optional<NetworkReview>& network_review() const noexcept { return network_review_; }
    NetworkActionResult network_action_result() const noexcept { return network_result_; }
    bool network_review_current() const noexcept {
        return network_review_ && shell_.network_current(network_review_->revision);
    }
    bool awake() const noexcept { return gate_.awake(); }
    EnergyIntent energy() const noexcept {
        auto intent = energy_.intent(awake(), mode());
        intent.keyboard_light = intent.keyboard_light && settings_.value().keyboard_light;
        intent.message_sound = !settings_.value().mute && settings_.value().volume > 0;
        return intent;
    }
    DeviceSettings& settings() noexcept { return settings_; }
    const DeviceSettings& settings() const noexcept { return settings_; }
    WorkspaceStatus workspace_status() const noexcept { return workspace_status_; }
    bool storage_retired() const noexcept { return storage_retired_; }
    bool archive_available() const noexcept { return archive_available_; }
    std::size_t workspace_item_count() const noexcept {
        return workspace_items + (archive_available_ ? 1u : 0u);
    }
    std::optional<ArchiveOpenRequest> archive_request() const noexcept { return archive_request_; }
    bool request_archive_browse(bool seal = false) noexcept {
        if (storage_retired_ || !archive_available_ || archive_request_ ||
            archive_sequence_ == UINT64_MAX || !gate_.navigation_allowed() ||
            overlay_ != Overlay::none || save_request_ || settings_.request())
            return false;
        const auto state = shell_.status();
        if (state.active || state.release_pending || shell_.draft_network() ||
            state.screen == Screen::contact_edit || state.screen == Screen::workspace_remove ||
            state.screen == Screen::draft_replace || state.screen == Screen::sd_initialize ||
            state.screen == Screen::review)
            return false;
        shell_.close_archive();
        const auto revision = shell_.network_revision();
        if (!shell_.network_current(revision) ||
            !shell_.navigation_current(shell_.navigation_revision()))
            return false;
        const auto* w = shell_.workspace();
        if (seal && (!w || !w->history_size() || !w->matches_revision(w->revision()))) return false;
        archive_request_ =
            ArchiveOpenRequest{++archive_sequence_,    revision, shell_.navigation_revision(),
                               shell_.status().screen, seal,     seal ? w->revision() : 0};
        return true;
    }
    bool archive_request_current(ArchiveOpenRequest request) const noexcept {
        const auto s = shell_.status();
        return archive_request_ && archive_request_->id == request.id &&
               archive_request_->network_revision == request.network_revision &&
               archive_request_->seal == request.seal &&
               archive_request_->workspace_revision == request.workspace_revision &&
               (!request.seal || (shell_.workspace() && shell_.workspace()->matches_revision(
                                                            request.workspace_revision))) &&
               archive_request_->screen == request.screen &&
               archive_request_->navigation_revision == request.navigation_revision &&
               shell_.navigation_current(request.navigation_revision) &&
               gate_.navigation_allowed() && overlay_ == Overlay::none && !s.active &&
               !s.release_pending && !shell_.draft_network() && s.screen == request.screen &&
               shell_.network_current(request.network_revision) && !save_request_ &&
               !settings_.request();
    }
    bool request_archive_seal() noexcept { return request_archive_browse(true); }
    bool copy_archive_seal(ArchiveOpenRequest request, Workspace& snapshot) const noexcept {
        if (!request.seal || !archive_request_current(request)) return false;
        snapshot.reset();
        const auto* w = shell_.workspace();
        for (std::size_t i = 0; i < w->history_size(); ++i) {
            const auto& e = *w->history(i);
            if (!snapshot.append_history(e.kind, e.network, e.peer.view(), e.body.view()))
                return false;
        }
        return snapshot.history_size() != 0;
    }
    bool archive_review_current() const noexcept {
        const auto* w = shell_.workspace();
        const auto s = shell_.status();
        return seal_review_ && w && w->matches_revision(seal_review_->workspace_revision) &&
               shell_.network_current(seal_review_->network_revision) &&
               shell_.navigation_current(seal_review_->navigation_revision) &&
               s.screen == seal_review_->screen && !s.active && !s.release_pending &&
               !shell_.draft_network() && !save_request_ && !settings_.request() &&
               gate_.navigation_allowed();
    }
    std::size_t archive_review_count() const noexcept {
        return shell_.workspace() ? shell_.workspace()->history_size() : 0;
    }
    const std::optional<ArchiveSealOutcome>& last_archive_seal() const noexcept {
        return last_seal_;
    }
    bool finish_archive_seal(ArchiveOpenRequest request, ArchiveSeal result) noexcept {
        if (!request.seal) return false;
        const bool current = archive_request_current(request);
        if (archive_request_ && archive_request_->id == request.id) archive_request_.reset();
        last_seal_ = ArchiveSealOutcome{request.id, result, current};
        return current;
    }
    bool reject_archive_browse(ArchiveOpenRequest request) noexcept {
        if (!archive_request_ || archive_request_->id != request.id) return false;
        archive_request_.reset();
        return true;
    }
    bool finish_archive_browse(ArchiveOpenRequest request, ArchiveBrowser& browser,
                               bool verified) noexcept {
        if (!archive_request_ || archive_request_->id != request.id) return false;
        const bool current = archive_request_current(request);
        archive_request_.reset();
        return !request.seal && current && verified && shell_.open_archive(browser);
    }
    // UI reloads may replace power/alert intent. Review dirty values and
    // bind a delayed load to the interaction that authorized it. Startup and
    // explicitly diagnostic DeviceSettings calls retain their separate API.
    bool settings_reload_available() const noexcept {
        return !storage_retired_ && gate_.navigation_allowed() &&
               shell_.status().screen == Screen::settings && !settings_.request() &&
               !save_request_ && !archive_request_ &&
               settings_.revision_current(settings_.revision()) &&
               shell_.network_current(shell_.network_revision()) &&
               shell_.navigation_current(shell_.navigation_revision());
    }
    bool settings_reload_review_current() const noexcept {
        return settings_reload_review_ && settings_reload_available() &&
               settings_.changes_pending() &&
               settings_.revision_current(settings_reload_review_->preferences) &&
               shell_.network_current(settings_reload_review_->network) &&
               shell_.navigation_current(settings_reload_review_->navigation);
    }
    bool request_settings_reload() noexcept {
        if (overlay_ != Overlay::none || !settings_reload_available()) return false;
        if (settings_.changes_pending()) {
            settings_reload_review_ = SettingsReloadReview{
                settings_.revision(), shell_.network_revision(), shell_.navigation_revision()};
            overlay_ = Overlay::settings_reload_review;
            overlay_focus_ = 0;
            return true;
        }
        return start_settings_reload();
    }
    bool settings_request_current(const SettingsRequest& r) const noexcept {
        if (!settings_.current(r)) return false;
        if (!settings_reload_request_ || settings_reload_request_->id != r.id) return true;
        return gate_.navigation_allowed() && overlay_ == Overlay::none &&
               shell_.status().screen == Screen::settings &&
               shell_.network_current(settings_reload_network_) &&
               shell_.navigation_current(settings_reload_navigation_) && !storage_retired_ &&
               !save_request_ && !archive_request_;
    }
    bool settings_reload_is_ui(const SettingsRequest& r) const noexcept {
        return settings_reload_request_ && settings_.current(r) &&
               settings_reload_request_->id == r.id;
    }
    bool complete_settings_load(const SettingsRequest& r, StorageRead state,
                                const SettingsBlob& blob) noexcept {
        if (r.operation != SettingsOperation::load) return false;
        const bool current = settings_request_current(r);
        if (settings_reload_request_ && settings_reload_request_->id == r.id) {
            settings_reload_request_.reset();
            if (!current) {
                (void)settings_.cancel_load(r);
                return false;
            }
        }
        return current && settings_.complete(r, state, blob);
    }
    bool workspace_changes_pending() const noexcept {
        return shell_.workspace() &&
               (!saved_revision_ || !shell_.workspace()->matches_revision(*saved_revision_));
    }
    bool contact_changes_pending() const noexcept { return contact_dirty_; }
    void workspace_loaded(StorageRead state) noexcept {
        if (storage_retired_) return;
        if (overlay_ == Overlay::conversation_draft_review ||
            overlay_ == Overlay::history_capture_review)
            cancel_overlay();
        cancel_removal();
        cancel_draft_replacement();
        save_request_.reset();
        if ((state == StorageRead::ok || state == StorageRead::recovered) && shell_.workspace()) {
            saved_revision_ = shell_.workspace()->revision();
            contact_dirty_ = false;
        }
        workspace_status_ = state == StorageRead::ok            ? WorkspaceStatus::loaded
                            : state == StorageRead::missing     ? WorkspaceStatus::missing
                            : state == StorageRead::recovered   ? WorkspaceStatus::recovered
                            : state == StorageRead::unsupported ? WorkspaceStatus::unsupported
                            : state == StorageRead::invalid     ? WorkspaceStatus::invalid
                                                                : WorkspaceStatus::unavailable;
    }
    BaselineCheck workspace_baseline_check() const noexcept { return workspace_baseline_check_; }
    bool request_workspace_save(bool revalidate = false) noexcept {
        const auto* w = shell_.workspace();
        if (storage_retired_ || !w || save_request_ || save_sequence_ == UINT64_MAX ||
            !w->matches_revision(w->revision()))
            return false;
        save_request_ = WorkspaceSaveRequest{++save_sequence_, w->revision(), revalidate};
        workspace_status_ =
            revalidate ? WorkspaceStatus::baseline_requested : WorkspaceStatus::requested;
        return true;
    }
    bool workspace_reload_available() const noexcept {
        const auto state = shell_.status();
        const auto* w = shell_.workspace();
        return !storage_retired_ && w && !workspace_changes_pending() &&
               w->matches_revision(w->revision()) && gate_.navigation_allowed() &&
               overlay_ == Overlay::none && state.screen == Screen::workspace && !state.active &&
               !state.release_pending && !shell_.draft_network() && !settings_.request() &&
               !archive_request_ && shell_.network_current(shell_.network_revision()) &&
               shell_.navigation_current(shell_.navigation_revision());
    }
    bool request_workspace_reload() noexcept {
        if (save_request_ || save_sequence_ == UINT64_MAX || !workspace_reload_available())
            return false;
        save_request_ = WorkspaceSaveRequest{
            ++save_sequence_,          shell_.workspace()->revision(), false, true,
            shell_.network_revision(), shell_.navigation_revision()};
        workspace_status_ = WorkspaceStatus::reload_requested;
        return true;
    }
    bool workspace_reloaded(WorkspaceSaveRequest request, StorageRead state,
                            const Workspace& snapshot) noexcept {
        if (!request.reload || !same_save_request(request)) return false;
        const bool current = workspace_save_current(request);
        save_request_.reset();
        if (!current) {
            workspace_status_ = WorkspaceStatus::reload_canceled;
            return false;
        }
        if ((state == StorageRead::ok || state == StorageRead::recovered) &&
            shell_.replace_saved_workspace(snapshot)) {
            workspace_loaded(state);
            return true;
        }
        workspace_status_ = state == StorageRead::missing       ? WorkspaceStatus::reload_missing
                            : state == StorageRead::unsupported ? WorkspaceStatus::unsupported
                            : state == StorageRead::invalid     ? WorkspaceStatus::invalid
                                                                : WorkspaceStatus::reload_failed;
        return false;
    }
    std::optional<WorkspaceSaveRequest> workspace_save_request() const noexcept {
        return save_request_;
    }
    bool workspace_save_requested() const noexcept { return save_request_.has_value(); }
    bool workspace_save_current(WorkspaceSaveRequest request) const noexcept {
        return same_save_request(request) && shell_.workspace() &&
               shell_.workspace()->matches_revision(request.revision) &&
               (!request.reload ||
                (workspace_reload_available() && shell_.network_current(request.network_revision) &&
                 shell_.navigation_current(request.navigation_revision)));
    }
    bool copy_workspace_save(WorkspaceSaveRequest request, Workspace& snapshot) const noexcept {
        if (request.reload || request.revalidate || !workspace_save_current(request)) return false;
        snapshot = *shell_.workspace();
        return true;
    }
    // The single storage owner must check current() before dispatch, then report
    // the checked journal result for this exact request. No asynchronous owner
    // or cross-thread synchronization is implemented by the token itself.
    bool workspace_saved(WorkspaceSaveRequest request, bool ok) noexcept {
        if (request.reload || request.revalidate || !same_save_request(request)) return false;
        workspace_status_ = ok ? WorkspaceStatus::saved : WorkspaceStatus::failed;
        if (ok && workspace_save_current(request)) {
            saved_revision_ = request.revision;
            contact_dirty_ = false;
        }
        save_request_.reset();
        return true;
    }
    bool workspace_revalidated(WorkspaceSaveRequest request, BaselineCheck result) noexcept {
        if (request.reload || !request.revalidate || !same_save_request(request)) return false;
        const bool current = workspace_save_current(request);
        workspace_baseline_check_ = current ? result : BaselineCheck::stale;
        workspace_status_ = WorkspaceStatus::baseline_checked;
        save_request_.reset();
        return current;
    }
    void storage_unavailable() noexcept {
        cancel_settings_reload();
        if (overlay_ == Overlay::settings_reload_review) cancel_overlay();
        archive_request_.reset();
        last_seal_.reset();
        if (overlay_ == Overlay::archive_seal_review ||
            overlay_ == Overlay::conversation_draft_review ||
            overlay_ == Overlay::history_capture_review)
            cancel_overlay();
        shell_.close_archive();
        cancel_initialization();
        cancel_removal();
        cancel_draft_replacement();
        workspace_status_ = WorkspaceStatus::unavailable;
        saved_revision_.reset();
        save_request_.reset();
        workspace_baseline_check_ = BaselineCheck::unavailable;
        settings_.storage_unavailable();
    }
    void retire_storage() noexcept {
        storage_retired_ = true;
        storage_unavailable();
        settings_.retire_storage();
    }
    void observe_media(pager_storage::MediaObservation media) noexcept {
        if (media.lease != media_.lease || media.kind != media_.kind) storage_unavailable();
        media_ = media;
        initialize_.observe(media);
    }
    bool initialization_offered() const noexcept {
        return !storage_retired_ && initialize_.offered();
    }
    bool initialization_armed() const noexcept { return initialize_.armed(); }
    bool initialization_requested() const noexcept { return init_requested_; }
    std::string_view initialization_phrase() const noexcept {
        return {phrase_.data(), phrase_length_};
    }
    // Only a verified owner may consume a UI request, once, with fresh media
    // observation and exclusive maintenance readiness. No formatter is called.
    std::optional<std::uint64_t> take_initialization(pager_storage::MediaObservation current,
                                                     bool exclusive_ready) noexcept {
        if (storage_retired_ || !init_requested_) return {};
        auto status = shell_.status();
        auto result = initialize_.confirm(
            initialization_phrase(), current, awake() && status.screen == Screen::sd_initialize,
            exclusive_ready && !status.active && !status.release_pending);
        cancel_initialization();
        observe_media(current);
        return result;
    }
    const Countdown& countdown() const noexcept { return countdown_; }
    bool finish_countdown_alert(CountdownAlert result) noexcept {
        return countdown_.finish_alert(result);
    }
    bool energy_clock_fault() const noexcept { return energy_.clock_fault(); }
    void invalidate_clock() noexcept {
        countdown_.invalidate_clock();
        energy_.invalidate_clock();
    }
    // Call on every cooperative loop, independent of display and network state.
    void tick(std::uint64_t now) noexcept {
        if (shell_.status().screen == Screen::archive_shelf && !shell_.archive_view())
            shell_.close_archive();
        countdown_.observe(now);
        if (energy_.idle(now, activity_, mode())) sleep();
        activity_ = false;
    }
    std::uint64_t input_revision() const noexcept { return input_revision_; }
    void input_fault() noexcept {
        cancel_settings_reload();
        cancel_workspace_reload();
        archive_request_.reset();
        shell_.close_archive();
        ++input_revision_;
        cancel_overlay();
        cancel_initialization();
        cancel_removal();
        cancel_draft_replacement();
        shell_.abort_outbox_cancel();
        gate_.invalidate();
    }
    bool recover_input(bool verified_all_released) noexcept {
        ++input_revision_;
        return gate_.recover(verified_all_released);
    }
    std::size_t focus_index() const noexcept { return focus_; }
    // The first complete wheel step wakes without navigating.
    ActionResult rotate(bool forward) noexcept {
        ++input_revision_;
        if (gate_.wake_from_rotation()) {
            activity_ = true;
            return ActionResult::consumed;
        }
        if (draining_ || !gate_.navigation_allowed()) return ActionResult::consumed;
        cancel_settings_reload();
        cancel_workspace_reload();
        archive_request_.reset();
        activity_ = true;
        if (book_ && book_->visible()) return ActionResult::consumed;
        if (bt_ && bt_->active()) {
            bt_->input(forward ? contacts::Key::down : contacts::Key::up, 0, bt_time_);
            return ActionResult::consumed;
        }
        return move(forward) ? ActionResult::accepted : ActionResult::rejected;
    }
    // The edge of a modifier key (ALT on the Pager) or of a key held with
    // it but without a chord: wake and held-key protection only, no action.
    // True when the press was live input (awake, not draining, not part of
    // a wake), so a later tap of the modifier may act.
    bool modifier(unsigned id, bool pressed) noexcept {
        ++input_revision_;
        const bool was_awake = awake();
        const bool allowed = gate_.edge(id, pressed);
        if (!was_awake && awake()) activity_ = true;
        if (allowed) activity_ = true;
        return allowed && !draining_;
    }
    // The messaging app or the SD notes are taking text (v0.1.246).
    bool typing() const noexcept {
        if (book_ && book_->visible()) return book_->typing();
        return bt_ && bt_->active() && bt_->typing();
    }
    void show_capitals(contacts::Capitals c) noexcept {
        if (bt_) bt_->show_capitals(c);
    }
    // A character whose key was pressed earlier (the Pager's space bar).
    ActionResult type(char character) noexcept {
        ++input_revision_;
        if (draining_ || !gate_.navigation_allowed() || !typing()) return ActionResult::consumed;
        activity_ = true;
        if (book_ && book_->visible())
            book_->input(static_cast<unsigned char>(character), false, book_time_);
        else
            bt_->input(contacts::Key::character, character, bt_time_);
        return ActionResult::accepted;
    }
    ActionResult key(unsigned id, bool pressed, Action action, char character = 0) noexcept {
        ++input_revision_;
        const bool was_awake = awake();
        const bool allowed = gate_.edge(id, pressed);
        if (!was_awake && awake()) activity_ = true;
        if (draining_ || !allowed) return ActionResult::consumed;
        cancel_settings_reload();
        cancel_workspace_reload();
        archive_request_.reset();
        activity_ = true;
        if (book_ && book_->visible()) {
            if (action == Action::back)
                book_->close();
            else if (action == Action::select)
                book_->input(id == 60 ? 0 : 13, id == 60, book_time_);
            else if (action == Action::erase)
                book_->input(8, false, book_time_);
            else if (action == Action::character && character) {
                portable::Profile local{};
                if (book_->menu() && (character == 'm' || character == 'M' || character == 'f' ||
                                      character == 'F')) {
                    const auto draft = shell_.text();
                    if (draft.size() > 320) return ActionResult::rejected;
                    if (!draft.empty()) draft.copy(local.draft.data(), 320);
                    if (const auto* w = shell_.workspace(); w && w->draft()) {
                        const auto note = w->draft()->body.view();
                        if (note.size() > 320) return ActionResult::rejected;
                        note.copy(local.note.data(), 320);
                    }
                }
                book_->input(static_cast<unsigned char>(character), false, book_time_, &local);
            }
            return ActionResult::consumed;
        }
        if (bt_ && bt_->active()) {
            using K = contacts::Key;
            // Energy Saver and Screen off stay available on every screen.
            if (action == Action::toggle_saver) {
                toggle_energy();
                return ActionResult::accepted;
            }
            if (action == Action::screen_off) {
                sleep();
                return ActionResult::accepted;
            }
            if (action == Action::toggle_keyboard_light) {
                toggle_keyboard_light();
                return ActionResult::accepted;
            }
            if (action == Action::back)
                bt_->input(K::back, 0, bt_time_);
            else if (action == Action::select)
                bt_->input(K::select, 0, bt_time_);
            else if (action == Action::erase)
                bt_->input(K::erase, 0, bt_time_);
            else if (action == Action::character && character)
                bt_->input(K::character, character, bt_time_);
            return ActionResult::consumed;
        }
        if (overlay_ != Overlay::none)
            return overlay_key(action) ? ActionResult::accepted : ActionResult::rejected;
        if (book_ && action == Action::character && character == 'p' &&
            shell_.status().screen == Screen::home) {
            book_->show();
            return ActionResult::accepted;
        }
        if (bt_ && action == Action::character && character == 'b' &&
            shell_.status().screen == Screen::home && !shell_.draft_paused()) {
            bt_->show();
            return ActionResult::accepted;
        }
        bool ok = false;
        switch (action) {
            case Action::previous:
                ok = move(false);
                break;
            case Action::next:
                ok = move(true);
                break;
            case Action::select:
                ok = select();
                break;
            case Action::back:
                ok = back();
                break;
            case Action::confirm:
                if (shell_.status().screen == Screen::sd_initialize) {
                    const auto status = shell_.status();
                    ok = initialize_.armed() && initialization_phrase() == "ERASE SD" &&
                         !status.active && !status.release_pending;
                    init_requested_ = ok;
                    if (!ok) cancel_initialization();
                } else if (shell_.status().screen == Screen::countdown) {
                    ok = countdown_.cancel_or_acknowledge();
                } else if (shell_.status().screen == Screen::inbox) {
                    ok = shell_.sender_scope() ? shell_.open_sender_history()
                                               : shell_.enter_sender_scope();
                } else if (shell_.status().screen == Screen::history) {
                    ok = shell_.history_scope() ? shell_.compose_history_scope()
                                                : shell_.enter_history_scope();
                    if (ok && shell_.status().screen == Screen::compose) focus_ = 0;
                } else if (shell_.status().screen == Screen::workspace && focus_ == 7) {
                    ok = begin_archive_review();
                } else if (shell_.status().screen == Screen::archive_shelf) {
                    auto* a = shell_.archive_view();
                    ok = a && a->enter_scope();
                } else if (shell_.status().screen == Screen::workspace_remove) {
                    ok = confirm_removal();
                } else if (shell_.status().screen == Screen::draft_replace) {
                    ok = confirm_draft_replacement();
                } else if (shell_.status().screen == Screen::outbox) {
                    ok = shell_.confirm_outbox_cancel();
                } else if (shell_.status().screen == Screen::contacts) {
                    ok = begin_contact_actions();
                } else if (shell_.status().screen == Screen::contact_edit) {
                    ok = shell_.commit_contact_edit();
                    if (ok) {
                        focus_ = 0;
                        contact_dirty_ = true;
                    }
                } else {
                    ok = shell_.confirm().error == dualmesh::Error::none;
                    if (ok)
                        focus_ = shell_.status().screen == Screen::contacts
                                     ? shell_.returned_contact_focus()
                                     : 0;
                }
                break;
            case Action::discard:
                if (shell_.status().screen == Screen::draft_replace) {
                    cancel_draft_replacement();
                    ok = true;
                } else if (shell_.status().screen == Screen::inbox) {
                    inbox_cleanup_review_ = shell_.review_inbox_cleanup();
                    if (inbox_cleanup_review_) {
                        overlay_ = Overlay::inbox_cleanup_review;
                        overlay_focus_ = 0;
                        ok = true;
                    }
                } else if (shell_.status().screen == Screen::history)
                    ok = begin_removal(RemoveKind::history_entry);
                else {
                    draft_discard_review_ = shell_.review_draft_discard();
                    if (draft_discard_review_) {
                        overlay_ = Overlay::draft_discard_review;
                        overlay_focus_ = 0;
                        ok = true;
                    }
                }
                break;
            case Action::resume_draft:
                if (shell_.status().screen == Screen::history) {
                    conversation_draft_review_ = shell_.review_conversation_draft();
                    if (conversation_draft_review_) {
                        overlay_ = Overlay::conversation_draft_review;
                        overlay_focus_ = 0;
                        ok = true;
                    }
                } else {
                    ok = shell_.resume_draft();
                    if (ok) focus_ = 0;
                }
                break;
            case Action::dismiss: {
                const auto screen = shell_.status().screen;
                if (screen == Screen::contacts) {
                    const auto index = shell_.contact_index_at(focus_);
                    ok = index && begin_removal(RemoveKind::contact, *index);
                } else if (screen == Screen::history)
                    ok = begin_removal(RemoveKind::history);
                else if (screen == Screen::workspace && focus_ == 2)
                    ok = begin_removal(RemoveKind::draft);
                else if (screen == Screen::outbox) {
                    outbox_edit_review_ = shell_.review_outbox_edit();
                    if (outbox_edit_review_) {
                        overlay_ = Overlay::outbox_edit_review;
                        overlay_focus_ = 0;
                        ok = true;
                    }
                } else if (screen == Screen::inbox) {
                    inbox_review_ = shell_.review_inbox();
                    if (inbox_review_) {
                        inbox_capture_offered_ = shell_.can_capture_contact();
                        overlay_ = Overlay::inbox_review;
                        overlay_focus_ = 0;
                        ok = true;
                    }
                }
                break;
            }
            case Action::character:
                if (shell_.status().screen == Screen::outbox) {
                    if (!shell_.outbox_cancel_armed()) {
                        if (character == 'r' || character == 'R')
                            ok = shell_.open(Screen::tx_results);
                        else if (character == 'p' || character == 'P') {
                            if (!shell_.status().tx_held)
                                ok = shell_.hold_outbox();
                            else {
                                queue_resume_review_ = shell_.review_queue_resume();
                                if (queue_resume_review_) {
                                    overlay_ = Overlay::queue_resume_review;
                                    overlay_focus_ = 0;
                                    ok = true;
                                }
                            }
                        }
                    }
                } else if (shell_.status().screen == Screen::workspace &&
                           (character == 'r' || character == 'R'))
                    ok = request_workspace_reload();
                else if (shell_.status().screen == Screen::sd_initialize) {
                    if (initialize_.armed() && !init_requested_ &&
                        phrase_length_ < phrase_.size() && character >= 32 && character <= 126) {
                        phrase_[phrase_length_++] = character;
                        ok = true;
                    } else if (phrase_length_ == phrase_.size() && !init_requested_)
                        cancel_initialization();
                } else {
                    ok = shell_.type(character);
                    if (ok && shell_.status().screen == Screen::contacts) focus_ = 0;
                }
                break;
            case Action::erase:
                if (shell_.status().screen == Screen::sd_initialize) {
                    if (initialize_.armed() && !init_requested_ && phrase_length_) {
                        --phrase_length_;
                        ok = true;
                    }
                } else {
                    ok = shell_.backspace();
                    if (ok && shell_.status().screen == Screen::contacts) focus_ = 0;
                }
                break;
            case Action::view_network:
                ok = shell_.cycle_view_network();
                if (ok && shell_.status().screen == Screen::contacts) focus_ = 0;
                break;
            case Action::control_center:
                ok = open_controls();
                break;
            case Action::toggle_saver:
                toggle_energy();
                ok = true;
                break;
            case Action::screen_off:
                sleep();
                ok = true;
                break;
            case Action::toggle_keyboard_light:
                toggle_keyboard_light();
                ok = true;
                break;
            case Action::save_draft: {
                if (shell_.status().screen == Screen::inbox) {
                    history_capture_review_ = shell_.review_history_capture();
                    if (history_capture_review_) {
                        overlay_ = Overlay::history_capture_review;
                        overlay_focus_ = 0;
                        ok = true;
                    }
                    break;
                }
                const auto state = shell_.prepare_draft_save();
                ok = state != DraftSave::rejected;
                if (state == DraftSave::captured)
                    request_workspace_save();
                else if (state == DraftSave::review)
                    focus_ = 0;
                break;
            }
        }
        return ok ? ActionResult::accepted : ActionResult::rejected;
    }

private:
    void cancel_overlay() noexcept {
        if (network_review_) network_result_ = NetworkActionResult::cancelled;
        history_capture_review_.reset();
        settings_reload_review_.reset();
        queue_resume_review_.reset();
        conversation_draft_review_.reset();
        contact_action_.reset();
        network_review_.reset();
        seal_review_.reset();
        inbox_review_.reset();
        inbox_capture_offered_ = false;
        inbox_cleanup_review_.reset();
        draft_discard_review_.reset();
        outbox_edit_review_.reset();
        overlay_ = Overlay::none;
        overlay_focus_ = 0;
    }
    bool begin_contact_actions() noexcept {
        const auto* w = shell_.workspace();
        if (!w || !w->matches_revision(w->revision()) ||
            !shell_.navigation_current(shell_.navigation_revision()))
            return false;
        const auto index = shell_.contact_index_at(focus_);
        if (!index) return false;
        const auto* c = w->contact(*index);
        if (!c) return shell_.begin_contact_edit(*index);
        contact_action_ = *c;
        contact_action_revision_ = w->contact_revision();
        contact_action_navigation_ = shell_.navigation_revision();
        overlay_ = Overlay::contact_actions;
        overlay_focus_ = 0;
        return true;
    }
    bool begin_archive_review() noexcept {
        if (!request_archive_seal()) return false;
        seal_review_ = archive_request_;
        archive_request_.reset();
        overlay_ = Overlay::archive_seal_review;
        overlay_focus_ = 0;
        return true;
    }
    bool open_controls() noexcept {
        // Do not interrupt a destructive/maintenance review or arm one implicitly.
        const auto screen = shell_.status().screen;
        if (screen == Screen::sd_initialize || screen == Screen::workspace_remove ||
            screen == Screen::draft_replace || shell_.outbox_cancel_armed())
            return false;
        overlay_ = Overlay::controls;
        overlay_focus_ = 0;
        return true;
    }
    bool begin_network(std::optional<dualmesh::Network> target, bool from_controls) noexcept {
        if (target && shell_.status().release_pending) {
            network_result_ = NetworkActionResult::blocked;
            return false;
        }
        const auto revision = shell_.network_revision();
        if (!shell_.network_current(revision)) {
            network_result_ = NetworkActionResult::stale;
            return false;
        }
        network_review_ = NetworkReview{target, revision, from_controls};
        overlay_ = Overlay::network_review;
        overlay_focus_ = 0;
        network_result_ = NetworkActionResult::none;
        return true;
    }
    void leave_network(NetworkActionResult result) noexcept {
        const bool controls = network_review_ && network_review_->from_controls;
        network_review_.reset();
        overlay_ = controls ? Overlay::controls : Overlay::none;
        overlay_focus_ = 0;
        network_result_ = result;
    }
    bool overlay_key(Action action) noexcept {
        if (action == Action::screen_off) {
            sleep();
            return true;
        }
        if (action == Action::toggle_keyboard_light) {
            toggle_keyboard_light();
            return true;
        }
        if (action == Action::control_center || action == Action::back) {
            if (network_review_)
                leave_network(NetworkActionResult::cancelled);
            else
                cancel_overlay();
            return true;
        }
        if (action == Action::previous || action == Action::next)
            return move(action == Action::next);
        if (overlay_ == Overlay::contact_actions) {
            if (action != Action::select && action != Action::confirm) return false;
            const auto choice = overlay_focus_;
            const bool current = contact_action_current();
            const auto index = shell_.contact_index_at(focus_);
            cancel_overlay();
            if (choice == 0) return true;
            return current && index &&
                   (choice == 1 ? shell_.open_contact_history(*index)
                                : shell_.begin_contact_edit(*index));
        }
        if (overlay_ == Overlay::conversation_draft_review) {
            if (action != Action::select && action != Action::confirm) return false;
            if (overlay_focus_ == 0) {
                if (action == Action::select) {
                    cancel_overlay();
                    return true;
                }
                return false;
            }
            const auto review = conversation_draft_review_;
            cancel_overlay();
            const bool ok = review && shell_.reopen_conversation_draft(*review);
            if (ok) focus_ = 0;
            return ok;
        }
        if (overlay_ == Overlay::draft_discard_review) {
            if (action != Action::select && action != Action::confirm) return false;
            if (overlay_focus_ == 0) {
                if (action == Action::select) {
                    cancel_overlay();
                    return true;
                }
                return false;
            }
            const auto review = draft_discard_review_;
            cancel_overlay();
            const bool ok = review && shell_.discard_reviewed_draft(*review);
            if (ok)
                focus_ = shell_.status().screen == Screen::contacts
                             ? shell_.returned_contact_focus()
                             : 0;
            return ok;
        }
        if (overlay_ == Overlay::outbox_edit_review) {
            if (action != Action::select && action != Action::confirm) return false;
            if (overlay_focus_ == 0) {
                if (action == Action::select) {
                    cancel_overlay();
                    return true;
                }
                return false;
            }
            const auto review = outbox_edit_review_;
            cancel_overlay();
            const bool ok = review && shell_.return_outbox_to_draft(*review);
            if (ok) focus_ = 0;
            return ok;
        }
        if (overlay_ == Overlay::inbox_cleanup_review) {
            if (action != Action::select && action != Action::confirm) return false;
            if (overlay_focus_ == 0) {
                if (action == Action::select) {
                    cancel_overlay();
                    return true;
                }
                return false;
            }
            const auto review = inbox_cleanup_review_;
            cancel_overlay();
            return review && shell_.cleanup_inbox(*review);
        }
        if (overlay_ == Overlay::inbox_review) {
            if (action != Action::select && action != Action::confirm) return false;
            if (overlay_focus_ == 0) {
                if (action == Action::select) {
                    cancel_overlay();
                    return true;
                }
                return false;
            }
            if (!inbox_review_current()) {
                cancel_overlay();
                return false;
            }
            const auto review = *inbox_review_;
            const auto choice = overlay_focus_;
            const bool capture = inbox_capture_offered_;
            cancel_overlay();
            return choice == 1   ? shell_.mark_inbox(review)
                   : choice == 2 ? shell_.dismiss(review)
                   : choice == 3 ? shell_.toggle_inbox_filter(review)
                                 : capture && shell_.capture_contact(review);
        }
        if (overlay_ == Overlay::history_capture_review) {
            if (action != Action::select && action != Action::confirm) return false;
            if (overlay_focus_ == 0) {
                if (action == Action::select) {
                    cancel_overlay();
                    return true;
                }
                return false;
            }
            const auto review = history_capture_review_;
            cancel_overlay();
            return review && shell_.capture_history(*review);
        }
        if (overlay_ == Overlay::archive_seal_review) {
            if (action != Action::select && action != Action::confirm) return false;
            if (overlay_focus_ == 0) {
                if (action == Action::select) {
                    cancel_overlay();
                    return true;
                }
                return false;
            }
            const bool current = archive_review_current();
            cancel_overlay();
            return current && request_archive_seal();
        }
        if (overlay_ == Overlay::settings_reload_review) {
            if (action != Action::select && action != Action::confirm) return false;
            if (overlay_focus_ == 0) {
                if (action == Action::select) {
                    cancel_overlay();
                    return true;
                }
                return false;
            }
            const bool current = settings_reload_review_current();
            cancel_overlay();
            return current && start_settings_reload();
        }
        if (overlay_ == Overlay::queue_resume_review) {
            if (action != Action::select && action != Action::confirm) return false;
            if (overlay_focus_ == 0) {
                if (action == Action::select) {
                    cancel_overlay();
                    return true;
                }
                return false;
            }
            const auto review = queue_resume_review_;
            cancel_overlay();
            return review && shell_.resume_outbox(*review);
        }
        if (overlay_ == Overlay::network_review) {
            if (action != Action::select && action != Action::confirm) return false;
            if (overlay_focus_ == 0) {
                if (action == Action::select) {
                    leave_network(NetworkActionResult::cancelled);
                    return true;
                }
                return false;
            }
            if (!network_review_current()) {
                leave_network(NetworkActionResult::stale);
                return false;
            }
            const auto r = *network_review_;
            const auto result = shell_.reviewed_network(r.revision, r.target);
            leave_network(result == dualmesh::Error::none ? NetworkActionResult::applied
                                                          : NetworkActionResult::blocked);
            return result == dualmesh::Error::none;
        }
        if (action == Action::toggle_saver) {
            toggle_energy();
            return true;
        }
        if (action != Action::select) return false;
        switch (overlay_focus_) {
            case 0:
                toggle_energy();
                return true;
            case 1: {
                auto value = settings_.value();
                value.mute = !value.mute;
                return settings_.replace(value);
            }
            case 2:
                return begin_network(dualmesh::Network::meshtastic, true);
            case 3:
                return begin_network(dualmesh::Network::meshcore, true);
            case 4:
                return begin_network(std::nullopt, true);
            case 5:
                sleep();
                return true;
            case 6:
                cancel_overlay();
                return true;
            case 7:
                if (!shell_.cycle_view_network()) return false;
                focus_ = 0;
                cancel_overlay();
                return true;
        }
        return false;
    }
    bool start_settings_reload() noexcept {
        if (!settings_reload_available() || !settings_.request_load()) return false;
        settings_reload_request_ = settings_.request();
        settings_reload_network_ = shell_.network_revision();
        settings_reload_navigation_ = shell_.navigation_revision();
        return true;
    }
    void cancel_settings_reload() noexcept {
        if (settings_reload_request_) {
            (void)settings_.cancel_load(*settings_reload_request_);
            settings_reload_request_.reset();
        }
    }
    void cancel_workspace_reload() noexcept {
        if (save_request_ && save_request_->reload) {
            save_request_.reset();
            workspace_status_ = WorkspaceStatus::reload_canceled;
        }
    }
    bool same_save_request(WorkspaceSaveRequest r) const noexcept {
        return save_request_ && save_request_->id == r.id &&
               save_request_->revision == r.revision && save_request_->revalidate == r.revalidate &&
               save_request_->reload == r.reload &&
               save_request_->network_revision == r.network_revision &&
               save_request_->navigation_revision == r.navigation_revision;
    }
    void cancel_draft_replacement() noexcept {
        if (shell_.cancel_draft_replace()) focus_ = 0;
    }
    bool confirm_draft_replacement() noexcept {
        if (focus_ != 1 || !shell_.confirm_draft_replace()) return false;
        focus_ = 0;
        request_workspace_save();
        return true;
    }
    bool begin_removal(RemoveKind kind, std::size_t index = 0) noexcept {
        if (!shell_.begin_remove(kind, index)) return false;
        focus_ = 0;
        return true;
    }
    void cancel_removal() noexcept {
        if (shell_.cancel_remove()) focus_ = 0;
    }
    bool confirm_removal() noexcept {
        if (focus_ != 1 || !shell_.remove_current()) return false;
        const auto kind = shell_.remove_kind();
        if (!shell_.confirm_remove()) return false;
        if (kind == RemoveKind::contact) contact_dirty_ = true;
        focus_ = 0;
        return true;
    }
    void cancel_initialization() noexcept {
        initialize_.cancel();
        phrase_.fill(0);
        phrase_length_ = 0;
        init_requested_ = false;
    }
    EnergyMode mode() const noexcept {
        return settings_.value().saver ? EnergyMode::saver : EnergyMode::normal;
    }
    void toggle_keyboard_light() noexcept {
        auto state = settings_.value();
        state.keyboard_light = !state.keyboard_light;
        (void)settings_.replace(state);
    }
    void toggle_energy() noexcept {
        auto value = settings_.value();
        value.saver = !value.saver;
        settings_.replace(value);
    }
    bool move(bool forward) noexcept {
        if (overlay_ != Overlay::none) {
            const std::size_t count = overlay_ == Overlay::contact_actions ? 3
                                      : overlay_ == Overlay::inbox_review
                                          ? (inbox_capture_offered_ ? 5 : 4)
                                      : overlay_ == Overlay::history_capture_review ||
                                              overlay_ == Overlay::settings_reload_review ||
                                              overlay_ == Overlay::queue_resume_review ||
                                              overlay_ == Overlay::conversation_draft_review ||
                                              overlay_ == Overlay::network_review ||
                                              overlay_ == Overlay::archive_seal_review ||
                                              overlay_ == Overlay::draft_discard_review ||
                                              overlay_ == Overlay::outbox_edit_review ||
                                              overlay_ == Overlay::inbox_cleanup_review
                                          ? 2
                                          : (shell_.can_cycle_view_network() ? 8 : 7);
            overlay_focus_ = (overlay_focus_ + (forward ? 1 : count - 1)) % count;
            return true;
        }
        const auto screen = shell_.status().screen;
        if (screen == Screen::workspace_remove || screen == Screen::draft_replace) {
            focus_ = focus_ == 0 ? 1 : 0;
            return true;
        }
        if (screen == Screen::countdown) return countdown_.choose(forward);
        if (screen == Screen::diagnostics) return shell_.cycle_diagnostics(forward);
        if (screen == Screen::inbox) return shell_.browse_inbox(forward);
        if (screen == Screen::outbox) return shell_.browse_outbox(forward);
        if (screen == Screen::tx_results) return shell_.browse_tx_results(forward);
        if (screen == Screen::history) return shell_.browse_history(forward);
        if (screen == Screen::archive_shelf) {
            auto* a = shell_.archive_view();
            return a && a->move(forward);
        }
        if (screen == Screen::contact_edit) return shell_.next_contact_field(forward);
        if (screen == Screen::contacts && !shell_.contact_view_current()) {
            shell_.refresh_contact_view();
            const auto count = shell_.contact_item_count();
            focus_ = count ? (forward ? 0 : count - 1) : 0;
            return count != 0;
        }
        const auto count = screen == Screen::home        ? home_item_count()
                           : screen == Screen::networks  ? network_items
                           : screen == Screen::settings  ? settings_items
                           : screen == Screen::workspace ? workspace_item_count()
                           : screen == Screen::contacts  ? shell_.contact_item_count()
                                                         : 0;
        if (!count) return false;
        if (focus_ >= count) {
            focus_ = forward ? 0 : count - 1;
            return true;
        }
        focus_ %= count;
        focus_ = forward ? (focus_ + 1) % count : (focus_ + count - 1) % count;
        return true;
    }
    bool select() noexcept {
        using dualmesh::Network;
        switch (shell_.status().screen) {
            case Screen::home: {
                const auto choice = focus_ % home_item_count();
                focus_ = 0;
                switch (choice) {
                    case 0:
                        return shell_.open(Screen::networks);
                    case 1:
                        return shell_.compose(Network::meshtastic);
                    case 2:
                        return shell_.compose(Network::meshcore);
                    case 3:
                        return shell_.open(Screen::inbox);
                    case 4:
                        return shell_.open(Screen::power);
                    case 5:
                        return shell_.open(Screen::diagnostics);
                    case 6:
                        return shell_.open(Screen::settings);
                    case 7:
                        return shell_.open(Screen::workspace);
                    case 8:
                        return shell_.open(Screen::countdown);
                    case 9:
                        toggle_energy();
                        focus_ = 9;
                        return true;
                    case 10:
                        return shell_.resume_draft();
                }
                return false;
            }
            case Screen::networks:
                if (focus_ % network_items == 3) {
                    focus_ = 0;
                    return shell_.open(Screen::outbox);
                }
                if (focus_ % network_items == 4) return open_controls();
                if (focus_ % network_items == 2) return begin_network(std::nullopt, false);
                return begin_network(
                    focus_ % network_items == 0 ? Network::meshtastic : Network::meshcore, false);
            case Screen::settings: {
                auto state = settings_.value();
                switch (focus_ % settings_items) {
                    case 0:
                        state.brightness = state.brightness == 100
                                               ? 25
                                               : static_cast<std::uint8_t>(state.brightness + 25);
                        break;
                    case 1:
                        state.volume =
                            state.volume == 100 ? 0 : static_cast<std::uint8_t>(state.volume + 20);
                        break;
                    case 2:
                        state.keyboard_light = !state.keyboard_light;
                        break;
                    case 3:
                        state.mute = !state.mute;
                        break;
                    case 4:
                        return settings_.request_save();
                    case 5:
                        return request_settings_reload();
                    case 6:
                        return settings_.request_revalidation();
                }
                return settings_.replace(state);
            }
            case Screen::workspace: {
                const auto choice = focus_ % workspace_item_count();
                focus_ = 0;
                switch (choice) {
                    case 0:
                        return shell_.open(Screen::history);
                    case 1:
                        return shell_.open(Screen::contacts);
                    case 2:
                        return shell_.reopen_saved_draft();
                    case 3:
                        focus_ = 3;
                        return shell_.archive_toggle();
                    case 4:
                        focus_ = 4;
                        return request_workspace_save();
                    case 5:
                        cancel_initialization();
                        return initialization_offered() && shell_.open(Screen::sd_initialize) &&
                               initialize_.review();
                    case 6:
                        focus_ = 6;
                        return request_workspace_save(true);
                    case 7:
                        return request_archive_browse();
                }
                return false;
            }
            case Screen::contacts: {
                const auto index = shell_.contact_index_at(focus_);
                if (!index) return false;
                if (shell_.workspace() && *index == shell_.workspace()->contact_size())
                    return shell_.begin_contact_edit(*index);
                const bool ok = shell_.compose_contact(*index);
                if (ok) focus_ = 0;
                return ok;
            }
            case Screen::countdown:
                return countdown_.request_start();
            case Screen::diagnostics:
                return shell_.cycle_diagnostics(true);
            case Screen::contact_edit:
                return shell_.toggle_contact_network();
            case Screen::inbox:
                return shell_.reply_inbox();
            case Screen::archive_shelf: {
                auto* a = shell_.archive_view();
                return a && a->cycle_network();
            }
            case Screen::history:
                if (shell_.reply_history()) {
                    focus_ = 0;
                    return true;
                }
                return false;
            case Screen::workspace_remove:
                if (focus_ == 0) {
                    cancel_removal();
                    return true;
                }
                return confirm_removal();
            case Screen::draft_replace:
                if (focus_ == 0) {
                    cancel_draft_replacement();
                    return true;
                }
                return confirm_draft_replacement();
            case Screen::outbox:
                return shell_.review_outbox_cancel();
            case Screen::tx_results:
                return false;
            case Screen::compose:
                return shell_.field() == Field::destination ? shell_.focus(Field::body)
                                                            : shell_.review();
            // Selection never queues a message, and never dismisses inbox data.
            default:
                return false;
        }
    }
    bool back() noexcept {
        if (shell_.status().screen == Screen::archive_shelf) {
            auto* a = shell_.archive_view();
            if (a && a->scoped()) return a->leave_scope();
            shell_.close_archive();
            focus_ = 0;
            return true;
        }
        if (shell_.status().screen == Screen::workspace_remove) {
            cancel_removal();
            return true;
        }
        if (shell_.status().screen == Screen::draft_replace) {
            cancel_draft_replacement();
            return true;
        }
        if (shell_.status().screen == Screen::sd_initialize) {
            cancel_initialization();
            focus_ = 0;
            return shell_.open(Screen::workspace);
        }
        if (shell_.status().screen == Screen::tx_results) return shell_.open(Screen::outbox);
        if (shell_.status().screen == Screen::outbox) {
            if (shell_.outbox_cancel_armed()) {
                shell_.abort_outbox_cancel();
                return true;
            }
            focus_ = 0;
            return shell_.open(Screen::networks);
        }
        if (shell_.status().screen == Screen::review) return shell_.edit();
        if (shell_.status().screen == Screen::contact_edit) {
            focus_ = 0;
            return shell_.cancel_contact_edit();
        }
        if (shell_.status().screen == Screen::compose) {
            if (!shell_.pause_draft()) return false;
            focus_ = home_items;
            return true;
        }
        if (shell_.status().screen == Screen::home) return false;
        if (shell_.status().screen == Screen::inbox && shell_.sender_scope())
            return shell_.leave_sender_scope();
        if (shell_.history_from_contact()) {
            const auto index = shell_.return_to_history_contact();
            focus_ = index.value_or(contact_capacity + 1);
            return true;
        }
        if (shell_.history_from_inbox()) return shell_.return_to_sender_inbox();
        if (shell_.status().screen == Screen::history && shell_.history_scope())
            return shell_.leave_history_scope();
        const auto screen = shell_.status().screen;
        focus_ = 0;
        return shell_.open(screen == Screen::history || screen == Screen::contacts
                               ? Screen::workspace
                               : Screen::home);
    }
    std::optional<Contact> contact_action_;
    std::uint64_t contact_action_revision_{}, contact_action_navigation_{};
    bool draining_{};
    portable::Notebook* book_{};
    std::uint64_t book_time_{};
    contacts::App* bt_{};
    std::uint64_t bt_time_{};
    Overlay overlay_{Overlay::none};
    std::size_t overlay_focus_{};
    std::optional<SettingsReloadReview> settings_reload_review_;
    std::optional<SettingsRequest> settings_reload_request_;
    std::uint64_t settings_reload_network_{}, settings_reload_navigation_{};
    std::optional<QueueResumeReview> queue_resume_review_;
    std::optional<NetworkReview> network_review_;
    std::optional<InboxReview> inbox_review_;
    std::optional<HistoryCaptureReview> history_capture_review_;
    bool inbox_capture_offered_{};
    std::optional<InboxCleanupReview> inbox_cleanup_review_;
    std::optional<OutboxEditReview> outbox_edit_review_;
    std::optional<ConversationDraftReview> conversation_draft_review_;
    std::optional<std::uint64_t> draft_discard_review_;
    NetworkActionResult network_result_{NetworkActionResult::none};
    Shell& shell_;
    InputGate gate_;
    EnergyPolicy energy_;
    Countdown countdown_;
    DeviceSettings settings_;
    bool activity_{true};
    std::uint64_t input_revision_{};
    std::size_t focus_{};
    pager_storage::InitializeOffer initialize_;
    pager_storage::MediaObservation media_{};
    std::array<char, 8> phrase_{};
    std::size_t phrase_length_{};
    bool init_requested_{};
    bool contact_dirty_{};
    std::optional<std::uint64_t> saved_revision_;
    std::optional<WorkspaceSaveRequest> save_request_;
    std::uint64_t save_sequence_{};
    WorkspaceStatus workspace_status_{WorkspaceStatus::unavailable};
    bool archive_available_{}, storage_retired_{};
    std::uint64_t archive_sequence_{};
    std::optional<ArchiveOpenRequest> archive_request_, seal_review_;
    std::optional<ArchiveSealOutcome> last_seal_;
    BaselineCheck workspace_baseline_check_{BaselineCheck::unavailable};
};
}  // namespace meshable::pager_app
