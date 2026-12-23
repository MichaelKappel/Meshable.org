#pragma once
#include <DualMeshCore.h>
namespace meshable::pager_app {
// User-selected archive of decoded messages, not a delivery ledger. No credentials.
// Bounded append-only history until explicit export/clear (not automatic eviction).
constexpr std::size_t history_capacity = 16, contact_capacity = 8, label_capacity = 32;
// MSW v1 contains only received/queued. MSW v2 adds explicitly typed public
// diagnostic receive kinds without changing record size or field positions.
enum class HistoryKind : std::uint8_t {
    received = 1,
    queued = 2,
    public_pki = 3,
    public_group = 4
};
inline constexpr HistoryKind history_kind(dualmesh::IngressOrigin origin) noexcept {
    switch (origin) {
        case dualmesh::IngressOrigin::unverified:
            return HistoryKind::received;
        case dualmesh::IngressOrigin::public_pki_fixture:
            return HistoryKind::public_pki;
        case dualmesh::IngressOrigin::public_group_fixture:
            return HistoryKind::public_group;
    }
    return static_cast<HistoryKind>(0);
}
inline constexpr dualmesh::IngressOrigin history_origin(HistoryKind kind) noexcept {
    return kind == HistoryKind::public_pki     ? dualmesh::IngressOrigin::public_pki_fixture
           : kind == HistoryKind::public_group ? dualmesh::IngressOrigin::public_group_fixture
                                               : dualmesh::IngressOrigin::unverified;
}
inline constexpr bool fixture_history(HistoryKind kind) noexcept {
    return kind == HistoryKind::public_pki || kind == HistoryKind::public_group;
}
inline constexpr bool valid_history_kind(HistoryKind kind) noexcept {
    return kind == HistoryKind::received || kind == HistoryKind::queued || fixture_history(kind);
}
inline constexpr bool valid_history_origin(HistoryKind kind, dualmesh::Network n,
                                           std::string_view peer) noexcept {
    // Old v1 records with reserved labels are preserved as untyped, never
    // promoted to fixture provenance or reply destinations.
    return valid_history_kind(kind) && dualmesh::valid_network(n) &&
           (!fixture_history(kind) ||
            dualmesh::valid_ingress_origin(n, peer, history_origin(kind)));
}
struct HistoryEntry {
    HistoryKind kind{};
    dualmesh::Network network{};
    dualmesh::FixedText<dualmesh::max_address> peer;
    dualmesh::FixedText<dualmesh::max_text> body;
};
struct Contact {
    dualmesh::Network network{};
    dualmesh::FixedText<dualmesh::max_address> peer;
    dualmesh::FixedText<label_capacity> label;
};
struct SavedDraft {
    dualmesh::Network network{};
    dualmesh::FixedText<dualmesh::max_address> peer;
    dualmesh::FixedText<dualmesh::max_text> body;
};
inline bool workspace_printable(std::string_view v) noexcept {
    for (unsigned char c : v)
        if (c < 32 || c > 126) return false;
    return true;
}
class Workspace final {
public:
    Workspace() = default;
    Workspace(const Workspace&) = default;
    // Publication into an existing live object must invalidate reviews even
    // when a reload happens to contain equal values. Revisions are RAM-only.
    Workspace& operator=(const Workspace& other) noexcept {
        if (this != &other) {
            history_ = other.history_;
            contacts_ = other.contacts_;
            history_count_ = other.history_count_;
            contact_count_ = other.contact_count_;
            draft_ = other.draft_;
            recording_ = other.recording_;
            dropped_ = other.dropped_;
            advance_draft_revision();
            contacts_changed();
        }
        return *this;
    }
    // Reload is a new durable snapshot, not a reset of session loss accounting.
    void replace_saved(const Workspace& other) noexcept {
        const auto lost = dropped_;
        *this = other;
        dropped_ = lost;
    }
    std::uint64_t revision() const noexcept { return revision_; }
    bool matches_revision(std::uint64_t revision) const noexcept {
        return revision_ != UINT64_MAX && revision_ == revision;
    }
    std::uint64_t contact_revision() const noexcept { return contact_revision_; }
    bool matches_contacts(std::uint64_t revision) const noexcept {
        return contact_revision_ != UINT64_MAX && contact_revision_ == revision;
    }
    std::uint64_t draft_revision() const noexcept { return draft_revision_; }
    bool matches_draft(std::uint64_t revision) const noexcept {
        return draft_revision_ != UINT64_MAX && draft_revision_ == revision;
    }
    std::uint64_t history_revision() const noexcept { return history_revision_; }
    bool matches_history(std::uint64_t rev) const noexcept {
        return history_revision_ != UINT64_MAX && history_revision_ == rev;
    }
    bool recording() const noexcept { return recording_; }
    void set_recording(bool enabled) noexcept {
        if (recording_ != enabled) {
            recording_ = enabled;
            changed();
        }
    }
    std::size_t history_size() const noexcept { return history_count_; }
    std::size_t contact_size() const noexcept { return contact_count_; }
    std::uint32_t dropped() const noexcept { return dropped_; }
    const HistoryEntry* history(std::size_t i) const noexcept {
        return i < history_count_ ? &history_[i] : nullptr;
    }
    const Contact* contact(std::size_t i) const noexcept {
        return i < contact_count_ ? &contacts_[i] : nullptr;
    }
    // A local label is display metadata, never authenticated identity.
    const Contact* find_contact(dualmesh::Network n, std::string_view peer) const noexcept {
        if (!dualmesh::valid_network(n) || peer.empty()) return nullptr;
        for (std::size_t i = 0; i < contact_count_; ++i)
            if (contacts_[i].network == n && contacts_[i].peer.view() == peer) return &contacts_[i];
        return nullptr;
    }
    const std::optional<SavedDraft>& draft() const noexcept { return draft_; }
    bool add_history(HistoryKind kind, dualmesh::Network n, std::string_view peer,
                     std::string_view body) noexcept {
        if (!recording_) return true;
        if (append_history(kind, n, peer, body)) return true;
        if (dropped_ != UINT32_MAX) ++dropped_;
        return false;
    }
    // Separate decode path; no recorder enable or loss-counter side effect.
    bool append_history(HistoryKind kind, dualmesh::Network n, std::string_view peer,
                        std::string_view body) noexcept {
        HistoryEntry entry{};
        entry.kind = kind;
        entry.network = n;
        if (history_count_ == history_capacity || !valid_history_origin(kind, n, peer) ||
            !entry.peer.assign(peer) || !entry.body.assign(body))
            return false;
        history_[history_count_++] = entry;
        history_changed();
        return true;
    }
    bool put_contact(dualmesh::Network n, std::string_view peer, std::string_view label) noexcept {
        Contact entry{};
        entry.network = n;
        if (!dualmesh::valid_network(n) || !entry.peer.assign(peer) || !entry.label.assign(label) ||
            !workspace_printable(peer) || !workspace_printable(label))
            return false;
        for (std::size_t i = 0; i < contact_count_; ++i)
            if (contacts_[i].network == n && contacts_[i].peer.view() == peer) {
                if (contacts_[i].label.view() != label) {
                    contacts_[i] = entry;
                    contacts_changed();
                }
                return true;
            }
        if (contact_count_ == contact_capacity) return false;
        contacts_[contact_count_++] = entry;
        contacts_changed();
        return true;
    }
    bool save_draft(dualmesh::Network n, std::string_view peer, std::string_view body) noexcept {
        SavedDraft d{};
        d.network = n;
        if (!dualmesh::valid_network(n) || !workspace_printable(peer) ||
            !workspace_printable(body) || (!peer.empty() && !d.peer.assign(peer)) ||
            (!body.empty() && !d.body.assign(body)))
            return false;
        if (!draft_ || draft_->network != n || draft_->peer.view() != peer ||
            draft_->body.view() != body) {
            draft_ = d;
            advance_draft_revision();
            changed();
        }
        return true;
    }
    bool remove_contact(dualmesh::Network n, std::string_view peer) noexcept {
        if (!dualmesh::valid_network(n) || peer.empty()) return false;
        for (std::size_t i = 0; i < contact_count_; ++i)
            if (contacts_[i].network == n && contacts_[i].peer.view() == peer) {
                for (std::size_t j = i + 1; j < contact_count_; ++j)
                    contacts_[j - 1] = contacts_[j];
                contacts_[--contact_count_] = {};
                contacts_changed();
                return true;
            }
        return false;
    }
    void clear_draft() noexcept {
        if (draft_) {
            draft_.reset();
            advance_draft_revision();
            changed();
        }
    }
    // Single selected history row; caller binds the reviewed revision. No
    // reset of recording, loss accounting, contacts or draft. Disk unchanged.
    bool remove_history(std::size_t index) noexcept {
        if (index >= history_count_) return false;
        for (std::size_t i = index + 1; i < history_count_; ++i)
            history_[i - 1] = history_[i];
        history_[--history_count_] = {};
        history_changed();
        return true;
    }
    // Explicit local clear only; disk remains unchanged until a later save.
    void clear_history() noexcept {
        for (auto& e : history_)
            e = HistoryEntry{};
        if (history_count_) {
            history_count_ = 0;
            history_changed();
        }
        dropped_ = 0;
    }
    void reset() noexcept {
        clear_history();
        for (auto& e : contacts_)
            e = Contact{};
        contact_count_ = 0;
        draft_.reset();
        advance_draft_revision();
        recording_ = false;
        contacts_changed();
    }

private:
    void changed() noexcept {
        if (revision_ != UINT64_MAX) ++revision_;
    }
    // Contacts affect label filters. Reload and contact changes invalidate history selections.
    void contacts_changed() noexcept {
        if (contact_revision_ != UINT64_MAX) ++contact_revision_;
        history_changed();
    }
    void history_changed() noexcept {
        if (history_revision_ != UINT64_MAX) ++history_revision_;
        changed();
    }
    void advance_draft_revision() noexcept {
        if (draft_revision_ != UINT64_MAX) ++draft_revision_;
    }
    std::uint64_t revision_{}, contact_revision_{}, draft_revision_{}, history_revision_{};
    std::array<HistoryEntry, history_capacity> history_{};
    std::array<Contact, contact_capacity> contacts_{};
    std::size_t history_count_{}, contact_count_{};
    std::optional<SavedDraft> draft_;
    bool recording_{};
    std::uint32_t dropped_{};
};
}  // namespace meshable::pager_app
