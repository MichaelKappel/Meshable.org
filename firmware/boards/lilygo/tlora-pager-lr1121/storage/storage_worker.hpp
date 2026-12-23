#pragma once
#include "../app/controller.hpp"
#include "sd_workspace.hpp"
#include "session_access.hpp"
#include <atomic>
namespace meshable::pager_storage {
// Bounded single-coordinator/single-executor mailbox. Only execute() may be
// called by the executor; all other methods are coordinator-only. The owner
// must exclude ALL other journal/media clients while authorized/executing,
// and join/drain before destruction or reattachment. No hardware/task claim.
class StorageWorker final {
public:
    enum class Kind {
        settings_load,
        settings_save,
        workspace_save,
        settings_revalidate,
        workspace_revalidate,
        archive_capture,
        archive_seal,
        workspace_load
    };
    enum class Phase : std::uint32_t { idle, captured, authorized, executing, completed };
    using Ticket = std::uint32_t;
    static constexpr Ticket max_ticket = UINT32_MAX >> 3;
    struct Completion {
        Kind kind;
        bool published;
        bool verified;
        BaselineCheck baseline{BaselineCheck::unavailable};
        pager_app::ArchiveRead archive{pager_app::ArchiveRead::unavailable};
        pager_app::ArchiveSeal seal{pager_app::ArchiveSeal::canceled};
    };
    StorageWorker(SdSettings* settings, SdWorkspace* workspace,
                  pager_app::ArchiveCapturePort* archive = nullptr,
                  pager_app::ArchiveBrowser* browser = nullptr,
                  SessionAccess* media = nullptr) noexcept
        : settings_(settings),
          workspace_(workspace),
          archive_(archive),
          browser_(browser),
          media_(media) {}
    StorageWorker(const StorageWorker&) = delete;
    StorageWorker& operator=(const StorageWorker&) = delete;
    Phase phase() const noexcept { return state_phase(state_.load(std::memory_order_acquire)); }
    // A ticket is a session-local dispatch identity, not a persisted record ID.
    std::optional<Ticket> authorized_ticket() const noexcept {
        const auto state = state_.load(std::memory_order_acquire);
        if (state_phase(state) != Phase::authorized) return {};
        return state >> 3;
    }
    bool retired() const noexcept { return retired_; }  // coordinator only
    // Native dispatch opts in permanently before capture. A direct synchronous
    // executor cannot bypass this policy. Legacy cooperative host paths retain
    // the fresh coordinator-side media check.
    bool require_executor_publication() noexcept {
        if (task_outstanding() || phase() != Phase::idle || retired_) return false;
        executor_publication_ = true;
        return true;
    }
    // Check idle native custody even without a user request. Do not sample
    // mutable media state while the executor might own it.
    bool guard_idle_publication(pager_app::Controller& controller) noexcept {
        if (!executor_publication_ || task_outstanding() || phase() != Phase::idle || retired_)
            return false;
        if (media_ && media_->guard_idle_publication()) return true;
        (void)retire_media(controller);
        return false;
    }
    bool capture(pager_app::Controller& controller) noexcept {
        if (retired_ || task_outstanding()) return false;
        if (phase() != Phase::idle) return false;
        const auto pref = controller.settings().request();
        const auto work = controller.workspace_save_request();
        const auto browse = controller.archive_request();
        if (!pref && !work && !browse) return false;
        // Exhaustion is terminal for this mailbox lifetime; never wrap a ticket.
        if (sequence_ == max_ticket) {
            if (pref) {
                if (pref->operation == pager_app::SettingsOperation::revalidate)
                    (void)controller.settings().complete_revalidation(*pref,
                                                                      BaselineCheck::unavailable);
                else if (pref->operation == pager_app::SettingsOperation::load)
                    (void)controller.complete_settings_load(*pref, StorageRead::unavailable,
                                                            SettingsBlob{});
                else
                    (void)controller.settings().complete(*pref, StorageRead::unavailable,
                                                         SettingsBlob{});
            }
            if (work) {
                if (work->reload)
                    (void)controller.workspace_reloaded(*work, StorageRead::unavailable, snapshot_);
                else if (work->revalidate)
                    (void)controller.workspace_revalidated(*work, BaselineCheck::unavailable);
                else
                    (void)controller.workspace_saved(*work, false);
            }
            if (browse) (void)controller.reject_archive_browse(*browse);
            return false;
        }
        // Alternate priority whenever both request classes are waiting.
        if (browse && !pref && !work) {
            if (!archive_ || (!browse->seal && (!browser_ || browser_->ready()))) {
                (void)controller.reject_archive_browse(*browse);
                return false;
            }
            browse_ = *browse;
            kind_ = browse_.seal ? Kind::archive_seal : Kind::archive_capture;
            if (browse_.seal && !controller.copy_archive_seal(browse_, snapshot_)) {
                (void)controller.reject_archive_browse(browse_);
                return false;
            }
        } else if (pref && (!work || prefer_settings_)) {
            pref_ = *pref;
            kind_ = pref_.operation == pager_app::SettingsOperation::save ? Kind::settings_save
                    : pref_.operation == pager_app::SettingsOperation::revalidate
                        ? Kind::settings_revalidate
                        : Kind::settings_load;
            prefer_settings_ = false;
        } else {
            work_ = *work;
            kind_ = work_.reload       ? Kind::workspace_load
                    : work_.revalidate ? Kind::workspace_revalidate
                                       : Kind::workspace_save;
            prefer_settings_ = true;
            if (!work_.reload && !work_.revalidate &&
                !controller.copy_workspace_save(work_, snapshot_)) {
                (void)controller.workspace_saved(work_, false);
                return false;
            }
        }
        result_ = StorageRead::unavailable;
        baseline_ = BaselineCheck::unavailable;
        archive_result_ = pager_app::ArchiveRead::unavailable;
        seal_result_ = pager_app::ArchiveSeal::canceled;
        check_.fill(0);
        success_ = false;
        ++sequence_;
        set_phase(Phase::captured);
        return true;
    }
    // The last live-controller check is the authorization linearization point.
    // A later edit cannot revoke already-started I/O, but cannot be cleared by it.
    bool authorize(pager_app::Controller& controller) noexcept {
        if (task_outstanding() || phase() != Phase::captured) return false;
        const bool current =
            (kind_ == Kind::archive_capture || kind_ == Kind::archive_seal)
                ? controller.archive_request_current(browse_)
            : (kind_ == Kind::workspace_save || kind_ == Kind::workspace_revalidate ||
               kind_ == Kind::workspace_load)
                ? controller.workspace_save_current(work_)
                : controller.settings_request_current(pref_);
        if (executor_publication_) {
            if (!current) {
                invalidate();
                clear();
                return true;
            }
            if (!media_) {
                (void)retire_media(controller);
                return true;
            }
            publication_epoch_ = media_->publication_epoch();
            if (!publication_epoch_) {
                media_->reject_publication();
                (void)retire_media(controller);
                return true;
            }
        }
        set_phase(current ? Phase::authorized : Phase::completed);
        return true;
    }
    // No Controller access. The acquire/CAS transfers exclusive ownership of
    // request and journal state. The release makes completion bytes visible.
    bool execute(Ticket ticket) noexcept {
        if (executor_publication_ || task_outstanding())
            return false;  // exact task handoff owns this ticket
        return execute_impl(ticket);
    }

private:
    friend class TaskHandoff;
    bool task_outstanding() const noexcept {
        return task_ticket_.load(std::memory_order_acquire) != 0;
    }
    bool reserve_task(Ticket ticket) noexcept {
        if (!ticket || authorized_ticket() != ticket) return false;
        Ticket expected = 0;
        return task_ticket_.compare_exchange_strong(expected, ticket, std::memory_order_acq_rel);
    }
    bool execute_task(Ticket ticket) noexcept {
        return task_ticket_.load(std::memory_order_acquire) == ticket && execute_impl(ticket);
    }
    bool release_task(Ticket ticket) noexcept {
        return ticket && task_ticket_.compare_exchange_strong(ticket, 0, std::memory_order_acq_rel);
    }
    bool execute_impl(Ticket ticket) noexcept {
        if (!ticket || ticket > max_ticket) return false;
        auto expected = pack(ticket, Phase::authorized);
        if (!state_.compare_exchange_strong(expected, pack(ticket, Phase::executing),
                                            std::memory_order_acq_rel))
            return false;
        if (executor_publication_ && media_ && !media_->begin_publication(publication_epoch_)) {
            state_.store(pack(ticket, Phase::completed), std::memory_order_release);
            return true;
        }
        if (kind_ == Kind::archive_capture) {
            archive_result_ = archive_->capture_closed(*browser_);
        } else if (kind_ == Kind::archive_seal) {
            seal_result_ = archive_->seal_history(snapshot_);
        } else if (kind_ == Kind::workspace_load) {
            if (workspace_) result_ = workspace_->read_candidate(snapshot_);
        } else if (kind_ == Kind::workspace_save) {
            if (workspace_) success_ = workspace_->save(snapshot_);
        } else if (kind_ == Kind::workspace_revalidate) {
            if (workspace_) baseline_ = workspace_->revalidate();
        } else if (settings_) {
            if (kind_ == Kind::settings_load)
                result_ = settings_->read_candidate(check_);
            else if (kind_ == Kind::settings_revalidate)
                baseline_ = settings_->revalidate();
            // write() already compares and verifies the entire final pair under
            // one lease; do not adopt an unrelated second read as a baseline.
            else if (settings_->write_verified(pref_.blob)) {
                result_ = StorageRead::ok;
                check_ = pref_.blob;
            }
        }
        if (executor_publication_ && media_)
            publication_verified_ = media_->verify_publication(publication_epoch_);
        state_.store(pack(ticket, Phase::completed), std::memory_order_release);
        return true;
    }

public:
    // Cooperative path retains the original immediate authorization/dispatch.
    bool dispatch(pager_app::Controller& controller) noexcept {
        if (executor_publication_ || !authorize(controller)) return false;
        if (const auto ticket = authorized_ticket()) (void)execute(*ticket);
        return true;
    }
    std::optional<Completion> publish(pager_app::Controller& controller) noexcept {
        if (task_outstanding() || phase() != Phase::completed) return {};
        if (discard_pending_) {
            invalidate();
            clear();
            return {};
        }
        // Legacy cooperative path retains the fresh idle claim. Native mode
        // requires the executor's checked claim/release AND unchanged
        // continuous custody at publication. No owner access during execution.
        if (media_) {
            const bool current = executor_publication_
                                     ? publication_verified_ && publication_epoch_ &&
                                           media_->publication_epoch() == publication_epoch_
                                     : media_->verify_idle();
            if (!current) {
                if (executor_publication_) media_->reject_publication();
                (void)retire_media(controller);
                return {};
            }
        }

        Completion c{kind_, false, false};
        if (kind_ == Kind::archive_capture) {
            using R = pager_app::ArchiveRead;
            c.archive = archive_result_;
            c.published = controller.archive_request_current(browse_);
            c.verified = controller.finish_archive_browse(
                browse_, *browser_, archive_result_ == R::verified || archive_result_ == R::empty);
            if (!c.verified) browser_->close();
        } else if (kind_ == Kind::archive_seal) {
            c.seal = seal_result_;
            c.published = controller.finish_archive_seal(browse_, seal_result_);
            c.verified = seal_result_ == pager_app::ArchiveSeal::ok;
        } else if (kind_ == Kind::workspace_load) {
            c.published = controller.workspace_save_current(work_);
            c.verified = controller.workspace_reloaded(work_, result_, snapshot_);
            if (workspace_) {
                workspace_->finish_candidate(c.verified);
                if (!c.verified) workspace_->invalidate_observation();
            }
        } else if (kind_ == Kind::workspace_save) {
            c.published = controller.workspace_saved(work_, success_);
            c.verified = c.published && success_;
        } else if (kind_ == Kind::workspace_revalidate) {
            c.published = controller.workspace_revalidated(work_, baseline_);
            c.verified = c.published && baseline_ == BaselineCheck::matched;
            c.baseline = c.published ? baseline_ : BaselineCheck::stale;
            if (!c.published && workspace_) workspace_->invalidate_observation();
        } else {
            c.published = controller.settings_request_current(pref_);
            if (kind_ == Kind::settings_revalidate) {
                if (c.published)
                    c.verified = controller.settings().complete_revalidation(pref_, baseline_);
                else if (settings_)
                    settings_->invalidate_observation();
                c.baseline = c.published ? baseline_ : BaselineCheck::stale;
            } else {
                const bool ui_reload = controller.settings_reload_is_ui(pref_);
                if (kind_ == Kind::settings_load)
                    c.verified = controller.complete_settings_load(pref_, result_, check_);
                else if (c.published)
                    c.verified = controller.settings().complete(pref_, result_, check_);
                if (kind_ == Kind::settings_load && settings_) {
                    const bool accepted = c.published && (!ui_reload || c.verified);
                    settings_->finish_candidate(accepted);
                    if (!accepted) settings_->invalidate_observation();
                }
            }
        }
        clear();
        return c;
    }
    // Permanently stop this mailbox's admission, clear UI authority, revoke
    // unacquired tickets or defer discard until the executor has finished.
    // The caller still joins the executor before destroying or closing media.
    // Neither this call nor a true result authorizes physical eject/unmount.
    bool retire_media(pager_app::Controller& controller) noexcept {
        retired_ = true;
        controller.retire_storage();
        return discard();
    }
    // A coordinator may revoke work before executor acquisition. Once execution
    // starts, discard is deferred: never touch the journals or snapshot while
    // the executor owns them. The caller must invalidate controller tokens too.
    // False means in flight, requiring a later drain. This is not I/O rollback.
    bool discard() noexcept {
        auto observed = state_.load(std::memory_order_acquire);
        if (state_phase(observed) == Phase::authorized) {
            const auto revoked = pack(observed >> 3, Phase::completed);
            if (state_.compare_exchange_strong(observed, revoked, std::memory_order_acq_rel))
                observed = revoked;
        }
        if (state_phase(observed) == Phase::executing) {
            discard_pending_ = true;
            return false;
        }
        invalidate();
        clear();
        return true;
    }

private:
    static constexpr std::uint32_t pack(Ticket ticket, Phase phase) noexcept {
        return (ticket << 3) | static_cast<std::uint32_t>(phase);
    }
    static constexpr Phase state_phase(std::uint32_t word) noexcept {
        return static_cast<Phase>(word & 7u);
    }
    void set_phase(Phase phase) noexcept {
        state_.store(pack(sequence_, phase), std::memory_order_release);
    }
    void invalidate() noexcept {
        if (phase() != Phase::idle && kind_ == Kind::archive_capture && browser_) browser_->close();
        if (settings_) settings_->forget_baseline();
        if (workspace_) workspace_->forget_baseline();
    }
    void clear() noexcept {
        pref_ = {};
        work_ = {};
        browse_ = {};
        archive_result_ = pager_app::ArchiveRead::unavailable;
        seal_result_ = pager_app::ArchiveSeal::canceled;
        check_.fill(0);
        snapshot_.reset();
        success_ = false;
        result_ = StorageRead::unavailable;
        baseline_ = BaselineCheck::unavailable;
        discard_pending_ = false;
        publication_epoch_ = 0;
        publication_verified_ = false;
        set_phase(Phase::idle);
    }
    SdSettings* settings_;
    SdWorkspace* workspace_;
    pager_app::ArchiveCapturePort* archive_;
    pager_app::ArchiveBrowser* browser_;
    SessionAccess* media_;
    std::atomic<std::uint32_t> state_{0};
    std::atomic<Ticket> task_ticket_{0};
    Ticket sequence_{};
    Kind kind_{Kind::settings_load};
    std::uint64_t publication_epoch_{};
    bool executor_publication_{}, publication_verified_{};
    bool prefer_settings_{true}, success_{}, discard_pending_{}, retired_{};
    pager_app::SettingsRequest pref_{};
    pager_app::WorkspaceSaveRequest work_{};
    pager_app::ArchiveOpenRequest browse_{};
    pager_app::ArchiveSeal seal_result_{pager_app::ArchiveSeal::canceled};
    pager_app::ArchiveRead archive_result_{pager_app::ArchiveRead::unavailable};
    Workspace snapshot_{};
    SettingsBlob check_{};
    StorageRead result_{StorageRead::unavailable};
    BaselineCheck baseline_{BaselineCheck::unavailable};
};
}  // namespace meshable::pager_storage
