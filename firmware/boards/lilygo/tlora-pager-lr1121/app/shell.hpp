#pragma once
#include <DualMeshCore.h>
#include "workspace.hpp"
#include "receive_health.hpp"
#include "archive_browser.hpp"
#include "../power/power_monitor.hpp"
#include <optional>
#include <string_view>
namespace meshable::pager_app {
// Flagship application controller; renderer and key mapper are separate.
// Single caller; no dynamic allocation, hardware access or background threads.
enum class Screen {
    home,
    networks,
    compose,
    review,
    inbox,
    power,
    diagnostics,
    settings,
    workspace,
    history,
    contacts,
    contact_edit,
    sd_initialize,
    outbox,
    countdown,
    workspace_remove,
    draft_replace,
    archive_shelf,
    tx_results
};
enum class DraftSave { rejected, captured, review };
enum class RemoveKind { contact, draft, history, history_entry };
enum class Field { destination, body };
enum class ContactField { network, peer, label };
enum class ContactEditError { none, incomplete, duplicate, changed, full, invalid };
enum class DiagnosticPage : std::uint8_t { summary, meshtastic, meshcore, alerts };
struct ConversationDraftReview {
    std::uint64_t draft{}, navigation{};
};
struct QueueResumeReview {
    dualmesh::TxResumeReview core{};
    std::uint64_t navigation{};
};
struct OutboxEditReview {
    std::uint32_t id{};
    std::uint64_t navigation{};
};
struct InboxCleanupReview {
    std::array<std::uint32_t, dualmesh::inbox_capacity> ids{};
    std::size_t count{};
    std::uint64_t navigation{};
};
struct InboxReview {
    std::uint32_t id{};
    std::uint64_t navigation{};
    bool unread{}, unread_only{};
};
struct HistoryCaptureReview {
    InboxReview inbox{};
    std::uint64_t workspace{};
};
struct Status {
    Screen screen;
    std::optional<dualmesh::Network> active;
    bool release_pending;
    std::size_t meshtastic_pending, meshcore_pending, inbox_pending;
    std::uint32_t inbox_rejected;
    std::optional<dualmesh::Outcome> last_tx_attempt;
    std::size_t mt_unread{}, mc_unread{};
    bool tx_held{};
};
class Shell final {
public:
    Shell(dualmesh::MessagingService& messages, dualmesh::Inbox& inbox,
          pager_monitor::Monitor& power, Workspace* workspace = nullptr) noexcept
        : messages_(messages), inbox_(inbox), power_(power), workspace_(workspace) {}
    Shell(const Shell&) = delete;
    Shell& operator=(const Shell&) = delete;
    Status status() const noexcept {
        return {screen_,
                messages_.active_network(),
                messages_.release_pending(),
                messages_.pending(dualmesh::Network::meshtastic),
                messages_.pending(dualmesh::Network::meshcore),
                inbox_.pending(),
                inbox_.rejected(),
                messages_.last_attempt(),
                inbox_.unread(dualmesh::Network::meshtastic),
                inbox_.unread(dualmesh::Network::meshcore),
                messages_.tx_held()};
    }
    DiagnosticPage diagnostic_page() const noexcept { return diagnostic_page_; }
    bool cycle_diagnostics(bool forward) noexcept {
        if (screen_ != Screen::diagnostics) return false;
        const auto i = static_cast<unsigned>(diagnostic_page_);
        diagnostic_page_ = static_cast<DiagnosticPage>((i + (forward ? 1 : 3)) % 4);
        return true;
    }
    // Session-only presentation filter, never network activation or TX admission.
    std::optional<dualmesh::Network> view_network() const noexcept {
        switch (screen_) {
            case Screen::inbox:
                return scope_network_ ? scope_network_ : inbox_network_;
            case Screen::outbox:
            case Screen::tx_results:
                return outgoing_network_;
            case Screen::history:
                return history_scope_network_ ? history_scope_network_ : history_network_;
            case Screen::contacts:
                return contact_network_;
            default:
                return {};
        }
    }
    bool can_cycle_view_network() const noexcept {
        if (!navigation_current(navigation_revision_)) return false;
        return (screen_ == Screen::inbox && !sender_scope()) ||
               (screen_ == Screen::history && !history_scope()) ||
               (screen_ == Screen::outbox && !outbox_review_) || screen_ == Screen::tx_results ||
               screen_ == Screen::contacts;
    }
    bool cycle_view_network() noexcept {
        if (!can_cycle_view_network()) return false;
        switch (screen_) {
            case Screen::inbox:
                if (sender_scope()) return false;
                cycle_network(inbox_network_);
                select_first_match();
                break;
            case Screen::outbox:
                if (outbox_review_) return false;
                cycle_network(outgoing_network_);
                select_first_outbox();
                break;
            case Screen::tx_results:
                cycle_network(outgoing_network_);
                select_first_result();
                break;
            case Screen::history:
                if (history_scope()) return false;
                cycle_network(history_network_);
                select_first_history();
                break;
            case Screen::contacts:
                cycle_network(contact_network_);
                refresh_contact_view();
                break;
            default:
                return false;
        }
        change_navigation();
        return true;
    }
    bool open(Screen screen) noexcept {
        if ((draft_network_ && !draft_paused_) ||
            (draft_paused_ && (screen == Screen::workspace || screen == Screen::history ||
                               screen == Screen::contacts || screen == Screen::sd_initialize)) ||
            (screen_ == Screen::contact_edit || screen_ == Screen::workspace_remove) ||
            (screen != Screen::home && screen != Screen::networks && screen != Screen::inbox &&
             screen != Screen::power && screen != Screen::diagnostics &&
             screen != Screen::settings && screen != Screen::workspace &&
             screen != Screen::history && screen != Screen::contacts &&
             screen != Screen::sd_initialize && screen != Screen::outbox &&
             screen != Screen::tx_results && screen != Screen::countdown))
            return false;
        // Leaving a paused contextual editor for another view abandons its return route,
        // but never unlocks its captured recipient or changes the draft.
        if (draft_paused_) draft_return_.reset();
        close_archive();
        set_screen(screen);
        if (screen == Screen::diagnostics) diagnostic_page_ = DiagnosticPage::summary;
        outbox_selection_ = 0;
        outbox_review_ = false;
        if (screen == Screen::outbox) select_first_outbox();
        if (screen == Screen::tx_results) select_first_result();
        reset_inbox_view();
        if (screen == Screen::inbox) select_first_match();
        history_query_ = {};
        history_selection_ = 0;
        history_scope_network_.reset();
        history_scope_peer_ = {};
        history_saved_query_ = {};
        if (screen == Screen::history) select_first_history();
        if (screen == Screen::contacts) {
            contact_query_ = {};
            refresh_contact_view();
        }
        return true;
    }
    // The caller owns the snapshot and must outlive the open view. The view
    // accepts only a fully captured read-only snapshot while offline.
    bool open_archive(ArchiveBrowser& browser) noexcept {
        if (!browser.ready() || archive_ || draft_network_ || messages_.active_network() ||
            messages_.release_pending() || screen_ == Screen::contact_edit ||
            screen_ == Screen::workspace_remove || screen_ == Screen::draft_replace ||
            screen_ == Screen::sd_initialize || screen_ == Screen::review)
            return false;
        archive_ = &browser;
        set_screen(Screen::archive_shelf);
        return true;
    }
    ArchiveBrowser* archive_view() noexcept {
        return screen_ == Screen::archive_shelf && !messages_.active_network() &&
                       !messages_.release_pending()
                   ? archive_
                   : nullptr;
    }
    void close_archive() noexcept {
        if (archive_) {
            archive_->close();
            archive_ = nullptr;
        }
        if (screen_ == Screen::archive_shelf) set_screen(Screen::workspace);
    }
    dualmesh::Error select(dualmesh::Network network) noexcept {
        return screen_ == Screen::networks ? messages_.activate(network) : dualmesh::Error::invalid;
    }
    dualmesh::Error offline() noexcept {
        return screen_ == Screen::networks ? messages_.shutdown() : dualmesh::Error::invalid;
    }
    std::uint64_t navigation_revision() const noexcept { return navigation_revision_; }
    bool navigation_current(std::uint64_t revision) const noexcept {
        return navigation_revision_ != UINT64_MAX && revision == navigation_revision_;
    }
    std::uint64_t network_revision() const noexcept { return messages_.lifecycle_revision(); }
    bool network_current(std::uint64_t revision) const noexcept {
        return messages_.matches_lifecycle(revision);
    }
    // A reviewed logical action is independent of the underlying screen/editor.
    dualmesh::Error reviewed_network(std::uint64_t revision,
                                     std::optional<dualmesh::Network> target) noexcept {
        if (!network_current(revision)) return dualmesh::Error::invalid;
        close_archive();
        return target ? messages_.activate(*target) : messages_.shutdown();
    }
    bool compose(dualmesh::Network network) noexcept {
        if (draft_network_ ||
            (screen_ == Screen::contact_edit || screen_ == Screen::workspace_remove) ||
            !dualmesh::valid_network(network))
            return false;
        close_archive();
        reset_inbox_view();
        draft_return_.reset();
        recipient_locked_ = false;
        draft_network_ = network;
        destination_ = {};
        text_ = {};
        field_ = Field::destination;
        set_screen(Screen::compose);
        return true;
    }
    std::optional<dualmesh::Network> draft_network() const noexcept { return draft_network_; }
    bool recipient_locked() const noexcept { return recipient_locked_; }
    std::optional<Screen> draft_return() const noexcept { return draft_return_; }
    std::size_t returned_contact_focus() const noexcept { return returned_contact_focus_; }
    bool draft_paused() const noexcept { return draft_paused_; }
    bool pause_draft() noexcept {
        if (!draft_network_ || draft_paused_ || screen_ != Screen::compose) return false;
        draft_paused_ = true;
        set_screen(Screen::home);
        return true;
    }
    bool resume_draft() noexcept {
        if (!draft_network_ || !draft_paused_ || screen_ != Screen::home) return false;
        draft_paused_ = false;
        set_screen(Screen::compose);
        return true;
    }
    std::optional<std::uint64_t> review_draft_discard() const noexcept {
        if (!draft_network_ ||
            !(screen_ == Screen::compose || screen_ == Screen::review ||
              (screen_ == Screen::home && draft_paused_)) ||
            !navigation_current(navigation_revision_))
            return {};
        return navigation_revision_;
    }
    bool draft_discard_current(std::uint64_t revision) const noexcept {
        const auto current = review_draft_discard();
        return current && *current == revision;
    }
    bool discard_reviewed_draft(std::uint64_t revision) noexcept {
        if (!draft_discard_current(revision)) return false;
        discard();
        return true;
    }
    std::string_view destination() const noexcept { return destination_.view(); }
    std::string_view text() const noexcept { return text_.view(); }
    bool set_destination(std::string_view text) noexcept {
        if (screen_ != Screen::compose || recipient_locked_ || !printable(text) ||
            !destination_.assign(text))
            return false;
        change_navigation();
        return true;
    }
    bool set_text(std::string_view text) noexcept {
        if (screen_ != Screen::compose || !printable(text) || !text_.assign(text)) return false;
        change_navigation();
        return true;
    }
    Field field() const noexcept { return field_; }
    bool focus(Field field) noexcept {
        if (screen_ != Screen::compose || (recipient_locked_ && field == Field::destination) ||
            (field != Field::destination && field != Field::body))
            return false;
        field_ = field;
        return true;
    }
    bool type(char c) noexcept {
        if (static_cast<unsigned char>(c) < 32 || static_cast<unsigned char>(c) > 126) return false;
        if (auto* archive = archive_view()) return archive->type(c);
        if (screen_ == Screen::inbox) {
            if (!append(inbox_query_, c)) return false;
            select_first_match();
            change_navigation();
            return true;
        }
        if (screen_ == Screen::history) {
            if (!append(history_query_, c)) return false;
            select_first_history();
            change_navigation();
            return true;
        }
        if (screen_ == Screen::contacts) {
            if (!append(contact_query_, c)) return false;
            refresh_contact_view();
            change_navigation();
            return true;
        }
        if (screen_ == Screen::contact_edit) {
            if (contact_field_ == ContactField::label) return append(contact_edit_.label, c);
            if (contact_field_ == ContactField::peer && !contact_original_ && !contact_captured_)
                return append(contact_edit_.peer, c);
            return false;
        }
        if (screen_ != Screen::compose || (recipient_locked_ && field_ == Field::destination))
            return false;
        const bool changed =
            field_ == Field::destination ? append(destination_, c) : append(text_, c);
        if (changed) change_navigation();
        return changed;
    }
    bool backspace() noexcept {
        if (auto* archive = archive_view()) return archive->erase();
        if (screen_ == Screen::inbox) {
            if (!erase_last(inbox_query_)) return false;
            select_first_match();
            change_navigation();
            return true;
        }
        if (screen_ == Screen::history) {
            if (!erase_last(history_query_)) return false;
            select_first_history();
            change_navigation();
            return true;
        }
        if (screen_ == Screen::contacts) {
            if (!erase_last(contact_query_)) return false;
            refresh_contact_view();
            change_navigation();
            return true;
        }
        if (screen_ == Screen::contact_edit) {
            if (contact_field_ == ContactField::label) return erase_last(contact_edit_.label);
            if (contact_field_ == ContactField::peer && !contact_original_ && !contact_captured_)
                return erase_last(contact_edit_.peer);
            return false;
        }
        if (screen_ != Screen::compose) return false;
        const bool changed =
            field_ == Field::destination ? erase_last(destination_) : erase_last(text_);
        if (changed) change_navigation();
        return changed;
    }
    bool review() noexcept {
        if (screen_ != Screen::compose || !draft_network_ || destination().empty() ||
            dualmesh::reserved_fixture_label(destination()) || text().empty())
            return false;
        set_screen(Screen::review);
        return true;
    }
    bool edit() noexcept {
        if (screen_ != Screen::review) return false;
        set_screen(Screen::compose);
        return true;
    }
    dualmesh::Receipt confirm() noexcept {
        if (screen_ != Screen::review || !draft_network_) return {0, dualmesh::Error::invalid};
        // Network is captured when composing, never inferred from current RF mode.
        // No implicit bridge, activation, submission or retry.
        const auto receipt = messages_.enqueue(*draft_network_, destination(), text());
        if (receipt.error == dualmesh::Error::none) {
            if (workspace_) {
                const auto before = workspace_->history_size();
                const bool selection_current =
                    workspace_->matches_history(history_selection_revision_);
                workspace_->add_history(HistoryKind::queued, *draft_network_, destination(),
                                        text());
                if (draft_return_ == Screen::history && workspace_->history_size() == before + 1) {
                    // The sole newly appended record is ours. Select only if
                    // it still matches the retained search and conversation.
                    if (history_matches(*workspace_->history(before)))
                        history_selection_ = before;
                    else if (!selection_current)
                        history_selection_ = history_capacity;
                    history_selection_revision_ = workspace_->history_revision();
                }
            }
            discard();
        }
        return receipt;
    }
    const Workspace* workspace() const noexcept { return workspace_; }
    bool replace_saved_workspace(const Workspace& snapshot) noexcept {
        if (!workspace_ || screen_ != Screen::workspace || draft_network_ ||
            messages_.active_network() || messages_.release_pending())
            return false;
        workspace_->replace_saved(snapshot);
        return true;
    }
    bool archive_toggle() noexcept {
        if (!workspace_) return false;
        workspace_->set_recording(!workspace_->recording());
        return true;
    }
    DraftSave prepare_draft_save() noexcept {
        if (!workspace_ || !draft_network_ ||
            (screen_ != Screen::compose && screen_ != Screen::review))
            return DraftSave::rejected;
        if (const auto& old = workspace_->draft();
            old && (old->network != *draft_network_ || old->peer.view() != destination() ||
                    old->body.view() != text())) {
            if (!workspace_->matches_revision(workspace_->revision())) return DraftSave::rejected;
            draft_replace_revision_ = workspace_->revision();
            draft_replace_return_ = screen_;
            set_screen(Screen::draft_replace);
            return DraftSave::review;
        }
        return capture_draft(*workspace_) ? DraftSave::captured : DraftSave::rejected;
    }
    bool draft_replace_current() const noexcept {
        return screen_ == Screen::draft_replace && workspace_ &&
               workspace_->matches_revision(draft_replace_revision_);
    }
    bool cancel_draft_replace() noexcept {
        if (screen_ != Screen::draft_replace) return false;
        set_screen(draft_replace_return_);
        draft_replace_revision_ = 0;
        return true;
    }
    bool confirm_draft_replace() noexcept {
        if (!draft_replace_current() || !draft_network_ ||
            !workspace_->save_draft(*draft_network_, destination(), text()))
            return false;
        return cancel_draft_replace();
    }
    bool reopen_saved_draft() noexcept { return workspace_ && restore_draft(*workspace_); }
    std::string_view contact_query() const noexcept { return contact_query_.view(); }
    bool contact_view_current() const noexcept {
        return workspace_ && workspace_->matches_contacts(contact_view_revision_);
    }
    void refresh_contact_view() noexcept {
        if (workspace_) contact_view_revision_ = workspace_->contact_revision();
    }
    std::size_t contact_matches_count() const noexcept {
        std::size_t count = 0;
        if (workspace_)
            for (std::size_t i = 0; i < workspace_->contact_size(); ++i)
                if (contact_matches(*workspace_->contact(i))) ++count;
        return count;
    }
    std::size_t contact_item_count() const noexcept {
        return workspace_ ? contact_matches_count() +
                                (!contact_network_ && contact_query().empty() &&
                                         workspace_->contact_size() < contact_capacity
                                     ? 1u
                                     : 0u)
                          : 0;
    }
    std::optional<std::size_t> contact_index_at(std::size_t position) const noexcept {
        if (screen_ != Screen::contacts || !contact_view_current()) return {};
        for (std::size_t i = 0; i < workspace_->contact_size(); ++i)
            if (contact_matches(*workspace_->contact(i))) {
                if (position == 0) return i;
                --position;
            }
        if (position == 0 && !contact_network_ && contact_query().empty() &&
            workspace_->contact_size() < contact_capacity)
            return workspace_->contact_size();
        return {};
    }
    bool compose_contact(std::size_t i) noexcept {
        if (screen_ != Screen::contacts || !contact_view_current()) return false;
        const auto* c = workspace_->contact(i);
        return c && contact_matches(*c) && begin_contextual(c->network, c->peer.view());
    }
    // Creation never overwrites an exact network/address. Rename retains it.
    bool begin_contact_edit(std::size_t i) noexcept {
        if (screen_ != Screen::contacts || !workspace_ || draft_network_) return false;
        const auto* c = workspace_->contact(i);
        if (c && !contact_matches(*c)) return false;
        if (!c && (contact_network_ || i != workspace_->contact_size() || i >= contact_capacity))
            return false;
        contact_captured_ = false;
        contact_original_ = c ? std::optional<Contact>(*c) : std::nullopt;
        contact_edit_ = c ? *c : Contact{};
        if (!c) contact_edit_.network = dualmesh::Network::meshtastic;
        contact_field_ = c ? ContactField::label : ContactField::network;
        contact_error_ = ContactEditError::none;
        set_screen(Screen::contact_edit);
        return true;
    }
    // Copy a reviewed sender's exact network/address into a label-only editor.
    bool can_capture_contact() const noexcept {
        dualmesh::IncomingMessage m{};
        return workspace_ && !draft_network_ && workspace_->contact_size() < contact_capacity &&
               read(m) && dualmesh::replyable_origin(m.origin, m.sender.view()) &&
               m.sender.valid_nonempty() && printable(m.sender.view()) &&
               !workspace_->find_contact(m.network, m.sender.view());
    }
    bool capture_contact(InboxReview review) noexcept {
        dualmesh::IncomingMessage m{};
        if (!review.id || !inbox_review_current(review) || !can_capture_contact() || !read(m))
            return false;
        contact_original_.reset();
        contact_edit_ = {};
        contact_edit_.network = m.network;
        contact_edit_.peer = m.sender;
        contact_captured_ = true;
        contact_field_ = ContactField::label;
        contact_error_ = ContactEditError::none;
        set_screen(Screen::contact_edit);
        return true;
    }
    std::string_view contact_label(dualmesh::Network n, std::string_view peer,
                                   dualmesh::IngressOrigin origin) const noexcept {
        if (!workspace_ || !dualmesh::replyable_origin(origin, peer)) return {};
        const auto* c = workspace_->find_contact(n, peer);
        return c ? c->label.view() : std::string_view{};
    }
    bool capturing_contact() const noexcept { return contact_captured_; }
    const Contact& editing_contact() const noexcept { return contact_edit_; }
    ContactField contact_field() const noexcept { return contact_field_; }
    ContactEditError contact_error() const noexcept { return contact_error_; }
    bool renaming_contact() const noexcept { return contact_original_.has_value(); }
    bool next_contact_field(bool forward) noexcept {
        if (screen_ != Screen::contact_edit || contact_original_ || contact_captured_) return false;
        contact_field_ = static_cast<ContactField>(
            (static_cast<unsigned>(contact_field_) + (forward ? 1u : 2u)) % 3u);
        return true;
    }
    bool toggle_contact_network() noexcept {
        if (screen_ != Screen::contact_edit || contact_original_ || contact_captured_ ||
            contact_field_ != ContactField::network)
            return false;
        contact_edit_.network = contact_edit_.network == dualmesh::Network::meshtastic
                                    ? dualmesh::Network::meshcore
                                    : dualmesh::Network::meshtastic;
        return true;
    }
    bool cancel_contact_edit() noexcept {
        if (screen_ != Screen::contact_edit) return false;
        const auto target = contact_captured_ ? Screen::inbox : Screen::contacts;
        contact_edit_ = {};
        contact_original_.reset();
        contact_captured_ = false;
        contact_error_ = ContactEditError::none;
        set_screen(target);
        if (target == Screen::contacts) refresh_contact_view();
        if (target == Screen::inbox) {
            dualmesh::IncomingMessage m{};
            if (!read(m)) select_first_match();
        }
        return true;
    }
    bool commit_contact_edit() noexcept {
        if (screen_ != Screen::contact_edit || !workspace_) return false;
        if (contact_edit_.peer.view().empty() || contact_edit_.label.view().empty()) {
            contact_error_ = ContactEditError::incomplete;
            return false;
        }
        bool exists = false;
        for (std::size_t i = 0; i < workspace_->contact_size(); ++i) {
            const auto& c = *workspace_->contact(i);
            if (c.network != contact_edit_.network || c.peer.view() != contact_edit_.peer.view())
                continue;
            exists = true;
            if (!contact_original_) {
                contact_error_ = ContactEditError::duplicate;
                return false;
            }
            if (c.label.view() != contact_original_->label.view()) {
                contact_error_ = ContactEditError::changed;
                return false;
            }
        }
        if (exists != contact_original_.has_value()) {
            contact_error_ = ContactEditError::changed;
            return false;
        }
        if (!exists && workspace_->contact_size() == contact_capacity) {
            contact_error_ = ContactEditError::full;
            return false;
        }
        if (!workspace_->put_contact(contact_edit_.network, contact_edit_.peer.view(),
                                     contact_edit_.label.view())) {
            contact_error_ = ContactEditError::invalid;
            return false;
        }
        return cancel_contact_edit();
    }
    bool capture_draft(Workspace& store) const noexcept {
        if (!draft_network_ || (screen_ != Screen::compose && screen_ != Screen::review))
            return false;
        return store.save_draft(*draft_network_, destination(), text());
    }
    bool restore_draft(const Workspace& store) noexcept {
        if (draft_network_ || !store.draft()) return false;
        const auto& d = *store.draft();
        // Restore editor only, never review or queue.
        if (d.peer.length > dualmesh::max_address || d.body.length > dualmesh::max_text ||
            !printable(d.peer.view()) || !printable(d.body.view()))
            return false;
        if (!compose(d.network)) return false;
        // Copy only validated logical bytes, not raw unused storage.
        if (!d.peer.view().empty()) (void)destination_.assign(d.peer.view());
        if (!d.body.view().empty()) (void)text_.assign(d.body.view());
        return true;
    }
    // Local RAM deletion only, never a disk erase or RF retract. A review
    // binds the live workspace revision; any intervening mutation/reload cancels.
    bool begin_remove(RemoveKind kind, std::size_t index = 0) noexcept {
        if (!workspace_ || draft_network_ || !workspace_->matches_revision(workspace_->revision()))
            return false;
        if (kind == RemoveKind::contact) {
            if (screen_ != Screen::contacts) return false;
            const auto* c = workspace_->contact(index);
            if (!c || !contact_matches(*c)) return false;
            remove_contact_ = *c;
        } else if (kind == RemoveKind::draft) {
            if (screen_ != Screen::workspace || !workspace_->draft()) return false;
        } else if (kind == RemoveKind::history) {
            if (screen_ != Screen::history || history_scope() || history_network_ ||
                !workspace_->history_size())
                return false;
        } else if (kind == RemoveKind::history_entry) {
            if (!read_history() || (history_from_contact() && !history_contact_current()))
                return false;
            remove_history_index_ = history_selection_;
        } else
            return false;
        remove_kind_ = kind;
        remove_revision_ = workspace_->revision();
        remove_count_ = workspace_->history_size();
        remove_return_ = screen_;
        set_screen(Screen::workspace_remove);
        return true;
    }
    RemoveKind remove_kind() const noexcept { return remove_kind_; }
    const Contact& remove_contact() const noexcept { return remove_contact_; }
    std::size_t remove_count() const noexcept { return remove_count_; }
    const HistoryEntry* remove_history_entry() const noexcept {
        return remove_kind_ == RemoveKind::history_entry && remove_current()
                   ? workspace_->history(remove_history_index_)
                   : nullptr;
    }
    bool remove_current() const noexcept {
        return screen_ == Screen::workspace_remove && workspace_ &&
               workspace_->matches_revision(remove_revision_);
    }
    bool cancel_remove() noexcept {
        if (screen_ != Screen::workspace_remove) return false;
        set_screen(remove_return_);
        remove_contact_ = {};
        remove_revision_ = 0;
        remove_count_ = 0;
        remove_history_index_ = history_capacity;
        return true;
    }
    bool confirm_remove() noexcept {
        if (!remove_current()) return false;
        bool ok = true;
        if (remove_kind_ == RemoveKind::contact)
            ok = workspace_->remove_contact(remove_contact_.network, remove_contact_.peer.view());
        else if (remove_kind_ == RemoveKind::draft)
            workspace_->clear_draft();
        else if (remove_kind_ == RemoveKind::history)
            workspace_->clear_history();
        else if (remove_kind_ == RemoveKind::history_entry)
            ok = workspace_->remove_history(remove_history_index_);
        else
            return false;
        (void)cancel_remove();
        if (screen_ == Screen::contacts) refresh_contact_view();
        if (screen_ == Screen::history) select_first_history();
        return ok;
    }
    ArchiveResult archive_received(
        dualmesh::Network n, std::string_view sender, std::string_view body,
        dualmesh::IngressOrigin origin = dualmesh::IngressOrigin::unverified) noexcept {
        if (!dualmesh::valid_ingress_origin(n, sender, origin)) return ArchiveResult::rejected;
        if (!workspace_) return ArchiveResult::unavailable;
        if (!workspace_->recording()) return ArchiveResult::disabled;
        return workspace_->add_history(history_kind(origin), n, sender, body)
                   ? ArchiveResult::retained
                   : ArchiveResult::rejected;
    }
    void discard() noexcept {
        close_archive();
        const auto target = draft_return_.value_or(Screen::home);
        returned_contact_focus_ = contact_capacity + 1;
        if (target == Screen::contacts && contact_view_current() && draft_network_) {
            std::size_t position = 0;
            for (std::size_t i = 0; i < workspace_->contact_size(); ++i) {
                const auto* c = workspace_->contact(i);
                if (!contact_matches(*c)) continue;
                if (c->network == *draft_network_ && c->peer.view() == destination()) {
                    returned_contact_focus_ = position;
                    break;
                }
                ++position;
            }
        }
        draft_network_.reset();
        draft_paused_ = false;
        recipient_locked_ = false;
        draft_return_.reset();
        destination_ = {};
        text_ = {};
        set_screen(target);
        // Do not substitute a new row for an evicted inbox ID or changed history ordinal.
        if (target == Screen::history && !read_history()) history_selection_ = history_capacity;
    }
    // Queue-only view. Copy-out access and stable IDs, no implicit activation.
    bool hold_outbox() noexcept {
        if (screen_ != Screen::outbox || outbox_review_) return false;
        messages_.hold_tx();
        return true;
    }
    std::optional<QueueResumeReview> review_queue_resume() const noexcept {
        if (screen_ != Screen::outbox || outbox_review_ ||
            !navigation_current(navigation_revision_))
            return {};
        const auto review = messages_.review_tx_resume();
        if (!review) return {};
        return QueueResumeReview{*review, navigation_revision_};
    }
    bool queue_resume_current(QueueResumeReview review) const noexcept {
        return screen_ == Screen::outbox && !outbox_review_ &&
               navigation_current(review.navigation) && messages_.tx_resume_current(review.core);
    }
    bool resume_outbox(QueueResumeReview review) noexcept {
        return queue_resume_current(review) && messages_.resume_tx(review.core);
    }
    std::size_t tx_result_count() const noexcept {
        std::size_t n = 0;
        dualmesh::TerminalRecord t{};
        for (std::size_t i = 0; messages_.terminal_at(i, t); ++i)
            if (network_matches(outgoing_network_, t.network)) ++n;
        return n;
    }
    std::size_t outbox_count() const noexcept {
        return outgoing_network_ ? messages_.pending(*outgoing_network_) : messages_.pending();
    }
    std::uint32_t tx_results_evicted() const noexcept { return messages_.terminal_evicted(); }
    std::size_t tx_result_position() const noexcept {
        dualmesh::TerminalRecord t{};
        std::size_t n = 0;
        for (std::size_t i = 0; messages_.terminal_at(i, t); ++i)
            if (network_matches(outgoing_network_, t.network)) {
                ++n;
                if (t.id == tx_selection_) return n;
            }
        return 0;
    }
    bool read_tx_result(dualmesh::TerminalRecord& out) const noexcept {
        const auto p = tx_result_position();
        return screen_ == Screen::tx_results && p && result_at(p - 1, out);
    }
    bool browse_tx_results(bool forward) noexcept {
        if (screen_ != Screen::tx_results) return false;
        const auto count = tx_result_count(), p = tx_result_position();
        if (!count) return false;
        dualmesh::TerminalRecord t{};
        if (!result_at(
                p ? (forward ? p % count : (p + count - 2) % count) : (forward ? 0 : count - 1), t))
            return false;
        tx_selection_ = t.id;
        return true;
    }
    std::optional<std::uint32_t> outbox_deferrals() const noexcept {
        return messages_.queued_deferrals(outbox_selection_);
    }
    bool read_outbox(dualmesh::Message& message) const noexcept {
        return screen_ == Screen::outbox && messages_.find_queued(outbox_selection_, message) &&
               network_matches(outgoing_network_, message.network);
    }
    std::size_t outbox_position() const noexcept {
        dualmesh::Message m{};
        std::size_t n = 0;
        for (std::size_t i = 0; messages_.queued_at(i, m); ++i)
            if (network_matches(outgoing_network_, m.network)) {
                ++n;
                if (m.id == outbox_selection_) return n;
            }
        return 0;
    }
    bool browse_outbox(bool forward) noexcept {
        if (screen_ != Screen::outbox) return false;
        outbox_review_ = false;
        const auto count = outbox_count();
        if (!count) return false;
        const auto position = outbox_position();
        const auto index = position ? (forward ? position % count : (position + count - 2) % count)
                                    : (forward ? 0 : count - 1);
        dualmesh::Message m{};
        if (!outbox_at(index, m)) return false;
        outbox_selection_ = m.id;
        change_navigation();
        return true;
    }
    // Copy only an exact, still-queued message back into the single RAM editor.
    // A review does not freeze dispatch. No saved draft or history mutation.
    std::optional<OutboxEditReview> review_outbox_edit() const noexcept {
        dualmesh::Message m{};
        if (draft_network_ || outbox_review_ || !navigation_current(navigation_revision_) ||
            !read_outbox(m) || !m.destination.valid_nonempty() || !m.text.valid_nonempty() ||
            !printable(m.destination.view()) || !printable(m.text.view()))
            return {};
        return OutboxEditReview{m.id, navigation_revision_};
    }
    bool outbox_edit_current(OutboxEditReview review) const noexcept {
        const auto current = review_outbox_edit();
        return current && current->id == review.id && current->navigation == review.navigation;
    }
    bool return_outbox_to_draft(OutboxEditReview review) noexcept {
        dualmesh::Message m{};
        if (!outbox_edit_current(review) || !read_outbox(m) || m.id != review.id) return false;
        // Single-owner event loop: exact ID removal and no-fail fixed-buffer
        // editor assignment are one local operation, with no adapter call.
        if (!messages_.return_to_draft(m.id)) return false;
        draft_network_ = m.network;
        draft_paused_ = false;
        destination_ = m.destination;
        text_ = m.text;
        field_ = Field::body;
        outbox_selection_ = 0;
        outbox_review_ = false;
        set_screen(Screen::compose);
        return true;
    }
    bool review_outbox_cancel() noexcept {
        dualmesh::Message m{};
        if (!read_outbox(m)) return false;
        outbox_review_ = true;
        change_navigation();
        return true;
    }
    bool outbox_cancel_armed() const noexcept {
        return screen_ == Screen::outbox && outbox_review_;
    }
    void abort_outbox_cancel() noexcept { outbox_review_ = false; }
    bool confirm_outbox_cancel() noexcept {
        if (!outbox_cancel_armed()) return false;
        outbox_review_ = false;
        // No queue freeze: the item may have left while reviewing. Never
        // substitute another entry or claim to retract adapter/RF work.
        return messages_.cancel(outbox_selection_);
    }
    bool read(dualmesh::IncomingMessage& message) const noexcept {
        return screen_ == Screen::inbox && inbox_.find(inbox_selection_, message) &&
               matches(message);
    }
    // A passive frame/read never changes local read state. Capture the exact
    // selected ID, navigation epoch and triage state before a reviewed action.
    std::optional<InboxReview> review_inbox() const noexcept {
        dualmesh::IncomingMessage message{};
        if (screen_ != Screen::inbox || !navigation_current(navigation_revision_)) return {};
        if (!read(message)) {
            if (!inbox_unread_only_) return {};
            return InboxReview{0, navigation_revision_, false, true};  // filter exit only
        }
        return InboxReview{message.local_id, navigation_revision_, message.unread,
                           inbox_unread_only_};
    }
    bool inbox_review_current(InboxReview review) const noexcept {
        dualmesh::IncomingMessage message{};
        if (screen_ != Screen::inbox || !navigation_current(review.navigation) ||
            review.unread_only != inbox_unread_only_)
            return false;
        if (!review.id) return inbox_unread_only_ && !read(message);
        return read(message) && message.local_id == review.id && message.unread == review.unread;
    }
    // Explicit opt-in copy, independent of continuous recording. History has
    // no stable RX IDs: repeat copies may be duplicates. No implicit save,
    // read receipt, inbox removal or loss-counter increment on refusal.
    std::optional<HistoryCaptureReview> review_history_capture() const noexcept {
        if (!workspace_ || workspace_->history_size() >= history_capacity ||
            !workspace_->matches_revision(workspace_->revision()))
            return {};
        const auto review = review_inbox();
        if (!review || !review->id) return {};
        return HistoryCaptureReview{*review, workspace_->revision()};
    }
    bool history_capture_current(HistoryCaptureReview review) const noexcept {
        return workspace_ && workspace_->history_size() < history_capacity &&
               workspace_->matches_revision(review.workspace) && review.inbox.id &&
               inbox_review_current(review.inbox);
    }
    bool capture_history(HistoryCaptureReview review) noexcept {
        dualmesh::IncomingMessage msg{};
        if (!history_capture_current(review) || !read(msg)) return false;
        return workspace_->append_history(history_kind(msg.origin), msg.network, msg.sender.view(),
                                          msg.text.view());
    }
    bool mark_inbox(InboxReview review) noexcept {
        if (!review.id || !inbox_review_current(review)) return false;
        const auto position = inbox_position();
        if (!inbox_.set_unread(review.id, !review.unread)) return false;
        if (inbox_unread_only_) select_match_at(position);
        change_navigation();
        return true;
    }
    // Snapshot exactly the read entries matching the current query and sender
    // scope; never admit unread entries or implicitly broaden the filter.
    std::optional<InboxCleanupReview> review_inbox_cleanup() const noexcept {
        if (screen_ != Screen::inbox || inbox_unread_only_ ||
            !navigation_current(navigation_revision_))
            return {};
        InboxCleanupReview review{};
        review.navigation = navigation_revision_;
        dualmesh::IncomingMessage message{};
        for (std::size_t i = 0; inbox_.at(i, message); ++i)
            if (!message.unread && matches(message)) review.ids[review.count++] = message.local_id;
        if (!review.count) return {};
        return review;
    }
    bool inbox_cleanup_current(const InboxCleanupReview& review) const noexcept {
        const auto current = review_inbox_cleanup();
        return current && current->navigation == review.navigation &&
               current->count == review.count && current->ids == review.ids;
    }
    bool cleanup_inbox(const InboxCleanupReview& review) noexcept {
        if (!inbox_cleanup_current(review)) return false;
        const auto position = inbox_position();
        if (!inbox_.remove_read_batch(review.ids, review.count)) return false;
        dualmesh::IncomingMessage message{};
        if (!read(message)) select_match_at(position);
        change_navigation();
        return true;
    }
    bool inbox_unread_only() const noexcept { return inbox_unread_only_; }
    bool toggle_inbox_filter(InboxReview review) noexcept {
        if (!inbox_review_current(review)) return false;
        inbox_unread_only_ = !inbox_unread_only_;
        dualmesh::IncomingMessage message{};
        if (!read(message)) select_first_match();
        change_navigation();
        return true;
    }
    bool dismiss(InboxReview review) noexcept {
        if (!review.id || !inbox_review_current(review)) return false;
        const auto position = inbox_position();
        dualmesh::IncomingMessage message{};
        if (!inbox_.remove(review.id, message)) return false;
        // Keep the next visible match, or the preceding one at the end.
        // Preserve query/sender scope; never jump to a different network scope.
        select_match_at(position);
        change_navigation();
        return true;
    }
    std::string_view inbox_query() const noexcept { return inbox_query_.view(); }
    std::size_t inbox_matches() const noexcept {
        std::size_t count = 0;
        dualmesh::IncomingMessage msg{};
        for (std::size_t i = 0; inbox_.at(i, msg); ++i)
            if (matches(msg)) ++count;
        return count;
    }
    std::size_t inbox_position() const noexcept {
        std::size_t position = 0;
        dualmesh::IncomingMessage msg{};
        for (std::size_t i = 0; inbox_.at(i, msg); ++i)
            if (matches(msg)) {
                ++position;
                if (msg.local_id == inbox_selection_) return position;
            }
        return 0;
    }
    bool browse_inbox(bool forward) noexcept {
        if (screen_ != Screen::inbox) return false;
        std::array<std::uint32_t, dualmesh::inbox_capacity> ids{};
        std::size_t count = 0, selected = ids.size();
        dualmesh::IncomingMessage msg{};
        for (std::size_t i = 0; inbox_.at(i, msg); ++i)
            if (matches(msg)) {
                if (msg.local_id == inbox_selection_) selected = count;
                ids[count++] = msg.local_id;
            }
        if (!count) {
            inbox_selection_ = 0;
            return false;
        }
        const auto next = selected >= count
                              ? (forward ? 0 : count - 1)
                              : (forward ? (selected + 1) % count : (selected + count - 1) % count);
        inbox_selection_ = ids[next];
        change_navigation();
        return true;
    }
    // A decoded sender/network scope is not an authenticated conversation ID.
    bool sender_scope() const noexcept { return scope_network_.has_value(); }
    std::optional<dualmesh::Network> sender_scope_network() const noexcept {
        return scope_network_;
    }
    std::string_view sender_scope_peer() const noexcept { return scope_sender_.view(); }
    dualmesh::IngressOrigin sender_scope_origin() const noexcept { return scope_origin_; }
    bool enter_sender_scope() noexcept {
        dualmesh::IncomingMessage msg{};
        if (sender_scope() || !read(msg)) return false;
        scope_network_ = msg.network;
        scope_sender_ = msg.sender;
        scope_origin_ = msg.origin;
        saved_query_ = inbox_query_;
        saved_selection_ = inbox_selection_;
        inbox_query_ = {};
        change_navigation();
        return true;
    }
    bool leave_sender_scope() noexcept {
        if (screen_ != Screen::inbox || !sender_scope()) return false;
        scope_network_.reset();
        scope_sender_ = {};
        inbox_query_ = saved_query_;
        inbox_selection_ = saved_selection_;
        saved_query_ = {};
        saved_selection_ = 0;
        change_navigation();
        return true;
    }
    // Enter the retained history for the currently scoped decoded sender.
    // Keep the live inbox cursor/filter intact; no storage or radio action.
    bool can_open_sender_history() const noexcept {
        dualmesh::IncomingMessage msg{};
        return workspace_ && !draft_network_ && screen_ == Screen::inbox && sender_scope() &&
               read(msg);
    }
    bool open_sender_history() noexcept {
        if (!can_open_sender_history()) return false;
        history_scope_network_ = scope_network_;
        history_scope_peer_ = scope_sender_;
        history_scope_origin_ = scope_origin_;
        history_query_ = {};
        history_saved_query_ = {};
        history_from_inbox_ = true;
        set_screen(Screen::history);
        select_first_history();
        return true;
    }
    bool history_from_inbox() const noexcept {
        return screen_ == Screen::history && history_from_inbox_;
    }
    bool return_to_sender_inbox() noexcept {
        if (!history_from_inbox()) return false;
        history_from_inbox_ = false;
        history_scope_network_.reset();
        history_scope_peer_ = {};
        history_query_ = {};
        history_saved_query_ = {};
        history_selection_ = history_capacity;
        set_screen(Screen::inbox);
        return true;
    }
    // A contact link is exact network/address and unverified provenance only.
    // No implicit save, network activation, replay or disk reads.
    bool open_contact_history(std::size_t i) noexcept {
        if (screen_ != Screen::contacts || !workspace_ || draft_network_) return false;
        const auto* c = workspace_->contact(i);
        if (!c || !contact_matches(*c) ||
            !dualmesh::replyable_origin(dualmesh::IngressOrigin::unverified, c->peer.view()) ||
            !printable(c->peer.view()))
            return false;
        history_contact_ = *c;
        history_contact_revision_ = workspace_->contact_revision();
        history_scope_network_ = c->network;
        history_scope_peer_ = c->peer;
        history_scope_origin_ = dualmesh::IngressOrigin::unverified;
        history_query_ = {};
        history_saved_query_ = {};
        set_screen(Screen::history);
        select_first_history();
        return true;
    }
    bool history_from_contact() const noexcept {
        return screen_ == Screen::history && history_contact_.has_value();
    }
    bool history_linked() const noexcept { return history_from_inbox() || history_from_contact(); }
    bool history_contact_current() const noexcept {
        if (!history_from_contact() || !workspace_ ||
            !workspace_->matches_contacts(history_contact_revision_))
            return false;
        const auto* c =
            workspace_->find_contact(history_contact_->network, history_contact_->peer.view());
        return c && c->label.view() == history_contact_->label.view();
    }
    bool compose_history_contact() noexcept {
        if (!history_contact_current() || draft_network_) return false;
        return compose_history_scope();
    }
    // New blank draft for a fixed, replyable conversation, even when the
    // retained history is empty or contains only queued entries.
    bool can_compose_history_scope() const noexcept {
        return screen_ == Screen::history && !draft_network_ &&
               navigation_current(navigation_revision_) && history_scope_network_ &&
               (!history_from_contact() || history_contact_current()) &&
               history_scope_peer_.valid_nonempty() && printable(history_scope_peer_.view()) &&
               dualmesh::replyable_origin(history_scope_origin_, history_scope_peer_.view());
    }
    bool compose_history_scope() noexcept {
        return can_compose_history_scope() &&
               begin_contextual(*history_scope_network_, history_scope_peer_.view());
    }
    std::optional<std::size_t> return_to_history_contact() noexcept {
        if (!history_from_contact()) return {};
        const auto c = *history_contact_;
        history_contact_.reset();
        history_scope_network_.reset();
        history_scope_peer_ = {};
        history_query_ = {};
        history_saved_query_ = {};
        history_selection_ = history_capacity;
        set_screen(Screen::contacts);
        refresh_contact_view();
        std::size_t position = 0;
        if (workspace_)
            for (std::size_t i = 0; i < workspace_->contact_size(); ++i) {
                const auto* item = workspace_->contact(i);
                if (!contact_matches(*item)) continue;
                if (item->network == c.network && item->peer.view() == c.peer.view())
                    return position;
                ++position;
            }
        return {};  // never silently retarget a removed contact
    }
    // Explicit reopen, never implicit substitution for the blank-draft action.
    // Bind the reviewed scope and draft mutation, not unrelated history arrivals.
    const SavedDraft* matching_conversation_draft() const noexcept {
        if (!can_compose_history_scope() || !workspace_ ||
            history_scope_origin_ != dualmesh::IngressOrigin::unverified ||
            (history_from_contact() && !history_contact_current()) ||
            !dualmesh::replyable_origin(history_scope_origin_, history_scope_peer_.view()) ||
            !workspace_->matches_revision(workspace_->revision()) ||
            !workspace_->matches_draft(workspace_->draft_revision()) ||
            !navigation_current(navigation_revision_))
            return nullptr;
        const auto& d = workspace_->draft();
        return d && d->network == *history_scope_network_ &&
                       d->peer.view() == history_scope_peer_.view() && d->peer.valid_nonempty() &&
                       d->body.length <= dualmesh::max_text && printable(d->peer.view()) &&
                       printable(d->body.view())
                   ? &*d
                   : nullptr;
    }
    std::optional<ConversationDraftReview> review_conversation_draft() const noexcept {
        if (!matching_conversation_draft()) return {};
        return ConversationDraftReview{workspace_->draft_revision(), navigation_revision_};
    }
    bool conversation_draft_current(ConversationDraftReview review) const noexcept {
        return matching_conversation_draft() && workspace_->matches_draft(review.draft) &&
               navigation_current(review.navigation);
    }
    bool reopen_conversation_draft(ConversationDraftReview review) noexcept {
        if (!conversation_draft_current(review)) return false;
        const auto* d = matching_conversation_draft();
        return d && begin_contextual(d->network, d->peer.view(), d->body.view());
    }
    std::string_view history_query() const noexcept { return history_query_.view(); }
    const HistoryEntry* read_history() const noexcept {
        if (screen_ != Screen::history || !workspace_ ||
            !workspace_->matches_history(history_selection_revision_))
            return nullptr;
        const auto* e = workspace_->history(history_selection_);
        return e && history_matches(*e) ? e : nullptr;
    }
    std::size_t history_matches_count() const noexcept {
        std::size_t count = 0;
        if (workspace_)
            for (std::size_t i = 0; i < workspace_->history_size(); ++i)
                if (history_matches(*workspace_->history(i))) ++count;
        return count;
    }
    std::size_t history_position() const noexcept {
        if (!read_history()) return 0;
        std::size_t count = 0;
        for (std::size_t i = 0; i <= history_selection_; ++i)
            if (history_matches(*workspace_->history(i))) ++count;
        return count;
    }
    bool browse_history(bool forward) noexcept {
        if (screen_ != Screen::history || !workspace_) return false;
        std::array<std::size_t, history_capacity> indices{};
        std::size_t count = 0, selected = history_capacity;
        for (std::size_t i = 0; i < workspace_->history_size(); ++i)
            if (history_matches(*workspace_->history(i))) {
                if (i == history_selection_ &&
                    workspace_->matches_history(history_selection_revision_))
                    selected = count;
                indices[count++] = i;
            }
        if (!count) {
            history_selection_ = history_capacity;
            return false;
        }
        history_selection_ =
            indices[selected >= count
                        ? (forward ? 0 : count - 1)
                        : (forward ? (selected + 1) % count : (selected + count - 1) % count)];
        history_selection_revision_ = workspace_->history_revision();
        change_navigation();
        return true;
    }
    bool history_scope() const noexcept { return history_scope_network_.has_value(); }
    std::optional<dualmesh::Network> history_scope_network() const noexcept {
        return history_scope_network_;
    }
    std::string_view history_scope_peer() const noexcept { return history_scope_peer_.view(); }
    dualmesh::IngressOrigin history_scope_origin() const noexcept { return history_scope_origin_; }
    bool enter_history_scope() noexcept {
        const auto* e = read_history();
        if (!e || history_scope()) return false;
        history_scope_network_ = e->network;
        history_scope_peer_ = e->peer;
        history_scope_origin_ = history_origin(e->kind);
        history_saved_query_ = history_query_;
        history_saved_selection_ = history_selection_;
        history_saved_revision_ = history_selection_revision_;
        history_query_ = {};
        change_navigation();
        return true;
    }
    bool leave_history_scope() noexcept {
        if (screen_ != Screen::history || !history_scope() || history_linked()) return false;
        history_scope_network_.reset();
        history_scope_peer_ = {};
        history_query_ = history_saved_query_;
        history_saved_query_ = {};
        // Restore only a still-current matching row, not a different message
        // at the same ordinal after a reload, clear or append.
        history_selection_ = history_saved_selection_;
        history_selection_revision_ = history_saved_revision_;
        if (!read_history()) history_selection_ = history_capacity;
        change_navigation();
        return true;
    }
    bool reply_history() noexcept {
        if (history_from_contact() && !history_contact_current()) return false;
        const auto* e = read_history();
        if (!e || e->kind != HistoryKind::received || !e->peer.valid_nonempty() ||
            !dualmesh::replyable_origin(history_origin(e->kind), e->peer.view()) ||
            !printable(e->peer.view()))
            return false;
        // New empty draft to the recorded network/address, not a replay.
        return begin_contextual(e->network, e->peer.view());
    }
    bool reply_inbox() noexcept {
        dualmesh::IncomingMessage msg{};
        if (!read(msg) || !dualmesh::replyable_origin(msg.origin, msg.sender.view()) ||
            !printable(msg.sender.view()))
            return false;
        return begin_contextual(msg.network, msg.sender.view());
    }
    void invalidate_clock() noexcept { power_.invalidate_clock(); }
    bool observe_time(pager_monitor::Millis now) noexcept { return power_.observe_time(now); }
    pager_monitor::Poll poll(pager_monitor::Millis now) noexcept { return power_.poll(now); }
    template <class Sample>
    pager_monitor::Poll poll_checked(pager_monitor::Millis now, Sample&& sample) noexcept {
        return power_.poll_checked(now, sample);
    }
    pager_monitor::View battery(pager_monitor::Millis now) noexcept { return power_.view(now); }

private:
    bool begin_contextual(dualmesh::Network network, std::string_view peer,
                          std::string_view body = {}) noexcept {
        if (draft_network_ || !navigation_current(navigation_revision_) ||
            (screen_ != Screen::inbox && screen_ != Screen::history &&
             screen_ != Screen::contacts) ||
            !dualmesh::valid_network(network) ||
            !dualmesh::replyable_origin(dualmesh::IngressOrigin::unverified, peer) ||
            peer.empty() || !printable(peer) || !printable(body))
            return false;
        dualmesh::FixedText<dualmesh::max_address> destination{};
        dualmesh::FixedText<dualmesh::max_text> message{};
        if (!destination.assign(peer) || (!body.empty() && !message.assign(body))) return false;
        draft_return_ = screen_;
        recipient_locked_ = true;
        draft_network_ = network;
        draft_paused_ = false;
        destination_ = destination;
        text_ = message;
        field_ = Field::body;
        set_screen(Screen::compose);
        return true;
    }
    static bool network_matches(std::optional<dualmesh::Network> filter,
                                dualmesh::Network n) noexcept {
        return !filter || *filter == n;
    }
    static void cycle_network(std::optional<dualmesh::Network>& filter) noexcept {
        if (!filter)
            filter = dualmesh::Network::meshtastic;
        else if (*filter == dualmesh::Network::meshtastic)
            filter = dualmesh::Network::meshcore;
        else
            filter.reset();
    }
    bool outbox_at(std::size_t index, dualmesh::Message& m) const noexcept {
        for (std::size_t i = 0; messages_.queued_at(i, m); ++i)
            if (network_matches(outgoing_network_, m.network)) {
                if (!index) return true;
                --index;
            }
        return false;
    }
    bool result_at(std::size_t index, dualmesh::TerminalRecord& t) const noexcept {
        for (std::size_t i = 0; messages_.terminal_at(i, t); ++i)
            if (network_matches(outgoing_network_, t.network)) {
                if (!index) return true;
                --index;
            }
        return false;
    }
    void select_first_outbox() noexcept {
        dualmesh::Message m{};
        outbox_selection_ = outbox_at(0, m) ? m.id : 0;
    }
    void select_first_result() noexcept {
        dualmesh::TerminalRecord t{};
        tx_selection_ = result_at(0, t) ? t.id : 0;
    }
    void change_navigation() noexcept {
        if (navigation_revision_ != UINT64_MAX) ++navigation_revision_;
    }
    void set_screen(Screen value) noexcept {
        screen_ = value;
        change_navigation();
    }
    std::uint64_t navigation_revision_{};
    static unsigned char fold(unsigned char c) noexcept {
        return c >= 'A' && c <= 'Z' ? static_cast<unsigned char>(c + ('a' - 'A')) : c;
    }
    static bool contains(std::string_view value, std::string_view query) noexcept {
        if (query.size() > value.size()) return false;
        for (std::size_t i = 0; i <= value.size() - query.size(); ++i) {
            std::size_t j = 0;
            while (j < query.size() && fold(value[i + j]) == fold(query[j]))
                ++j;
            if (j == query.size()) return true;
        }
        return false;
    }
    void reset_inbox_view() noexcept {
        history_from_inbox_ = false;
        history_contact_.reset();
        inbox_query_ = {};
        inbox_selection_ = 0;
        inbox_unread_only_ = false;
        scope_network_.reset();
        scope_sender_ = {};
        saved_query_ = {};
        saved_selection_ = 0;
    }
    bool contact_matches(const Contact& c) const noexcept {
        if (!network_matches(contact_network_, c.network)) return false;
        const auto q = contact_query();
        return contains(c.label.view(), q) || contains(c.peer.view(), q) ||
               contains(c.network == dualmesh::Network::meshcore ? "MeshCore" : "Meshtastic", q);
    }
    bool history_matches(const HistoryEntry& e) const noexcept {
        if (!history_scope_network_ && !network_matches(history_network_, e.network)) return false;
        if (history_scope_network_ &&
            (e.network != *history_scope_network_ || e.peer.view() != history_scope_peer_.view() ||
             history_origin(e.kind) != history_scope_origin_))
            return false;
        const auto q = history_query();
        return contains(e.peer.view(), q) || contains(e.body.view(), q) ||
               contains(contact_label(e.network, e.peer.view(), history_origin(e.kind)), q) ||
               contains(e.network == dualmesh::Network::meshcore ? "MeshCore" : "Meshtastic", q);
    }
    void select_first_history() noexcept {
        history_selection_ = history_capacity;
        if (workspace_) history_selection_revision_ = workspace_->history_revision();
        if (workspace_)
            for (std::size_t i = 0; i < workspace_->history_size(); ++i)
                if (history_matches(*workspace_->history(i))) {
                    history_selection_ = i;
                    break;
                }
    }
    bool matches(const dualmesh::IncomingMessage& msg) const noexcept {
        if (!network_matches(inbox_network_, msg.network)) return false;
        if (inbox_unread_only_ && !msg.unread) return false;
        if (scope_network_ &&
            (msg.network != *scope_network_ || msg.sender.view() != scope_sender_.view() ||
             msg.origin != scope_origin_))
            return false;
        const auto query = inbox_query();
        return contains(msg.sender.view(), query) || contains(msg.text.view(), query) ||
               contains(contact_label(msg.network, msg.sender.view(), msg.origin), query) ||
               contains(msg.network == dualmesh::Network::meshcore ? "MeshCore" : "Meshtastic",
                        query);
    }
    void select_match_at(std::size_t position) noexcept {
        inbox_selection_ = 0;
        std::size_t n = 0;
        dualmesh::IncomingMessage msg{};
        for (std::size_t i = 0; inbox_.at(i, msg); ++i)
            if (matches(msg)) {
                inbox_selection_ = msg.local_id;
                if (++n >= position) break;
            }
    }
    void select_first_match() noexcept { select_match_at(1); }
    template <std::size_t N>
    static bool append(dualmesh::FixedText<N>& field, char c) noexcept {
        if (field.length >= N) return false;
        field.bytes[field.length++] = c;
        return true;
    }
    template <std::size_t N>
    static bool erase_last(dualmesh::FixedText<N>& field) noexcept {
        if (!field.length || field.length > N) return false;
        field.bytes[--field.length] = 0;
        return true;
    }
    static bool printable(std::string_view text) noexcept {
        // Initial physical-QWERTY ASCII editor only. No controls or fake Unicode support.
        for (unsigned char c : text)
            if (c < 32 || c > 126) return false;
        return true;
    }
    dualmesh::MessagingService& messages_;
    dualmesh::Inbox& inbox_;
    pager_monitor::Monitor& power_;
    Workspace* workspace_{};
    ArchiveBrowser* archive_{};
    Screen screen_{Screen::home};
    DiagnosticPage diagnostic_page_{DiagnosticPage::summary};
    dualmesh::FixedText<32> inbox_query_{};
    std::uint32_t inbox_selection_{}, outbox_selection_{}, tx_selection_{};
    std::optional<dualmesh::Network> inbox_network_, outgoing_network_, history_network_,
        contact_network_;
    bool inbox_unread_only_{};
    bool history_from_inbox_{};
    std::optional<Contact> history_contact_;
    dualmesh::FixedText<32> contact_query_{};
    std::uint64_t contact_view_revision_{}, history_contact_revision_{};
    bool outbox_review_{};
    std::optional<dualmesh::Network> scope_network_;
    dualmesh::IngressOrigin scope_origin_{};
    dualmesh::FixedText<dualmesh::max_address> scope_sender_{};
    dualmesh::FixedText<32> saved_query_{}, history_query_{};
    std::uint32_t saved_selection_{};
    std::size_t history_selection_{history_capacity};
    std::uint64_t history_selection_revision_{}, history_saved_revision_{};
    std::size_t history_saved_selection_{history_capacity};
    std::optional<dualmesh::Network> history_scope_network_{};
    dualmesh::IngressOrigin history_scope_origin_{};
    dualmesh::FixedText<dualmesh::max_address> history_scope_peer_{};
    dualmesh::FixedText<32> history_saved_query_{};
    std::uint64_t draft_replace_revision_{};
    Screen draft_replace_return_{Screen::compose};
    RemoveKind remove_kind_{RemoveKind::contact};
    Contact remove_contact_{};
    Screen remove_return_{Screen::workspace};
    std::uint64_t remove_revision_{};
    std::size_t remove_count_{}, remove_history_index_{history_capacity};
    Contact contact_edit_{};
    bool contact_captured_{};
    std::optional<Contact> contact_original_;
    ContactField contact_field_{ContactField::network};
    ContactEditError contact_error_{ContactEditError::none};
    Field field_{Field::destination};
    std::optional<dualmesh::Network> draft_network_;
    bool draft_paused_{}, recipient_locked_{};
    std::optional<Screen> draft_return_;
    std::size_t returned_contact_focus_{contact_capacity + 1};
    dualmesh::FixedText<dualmesh::max_address> destination_;
    dualmesh::FixedText<dualmesh::max_text> text_;
};
}  // namespace meshable::pager_app
