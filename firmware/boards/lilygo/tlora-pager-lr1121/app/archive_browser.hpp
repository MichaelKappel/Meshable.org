#pragma once
#include "workspace.hpp"
#include <algorithm>
namespace meshable::pager_app {
// Frozen read-only snapshot. No media operations or mutation of live workspace.
// Host owner allocates this model; not a target memory/latency commitment.
inline constexpr unsigned shelf_segments = 8, shelf_entries = shelf_segments * history_capacity;
struct ArchiveRow {
    unsigned segment{}, entry{};
    HistoryEntry message{};
};
inline unsigned char archive_fold(unsigned char c) noexcept {
    return c >= 'A' && c <= 'Z' ? static_cast<unsigned char>(c + 32) : c;
}
inline bool archive_contains(std::string_view text, std::string_view query) noexcept {
    if (query.size() > text.size()) return false;
    for (std::size_t i = 0; i <= text.size() - query.size(); ++i) {
        std::size_t j = 0;
        while (j < query.size() && archive_fold(text[i + j]) == archive_fold(query[j]))
            ++j;
        if (j == query.size()) return true;
    }
    return false;
}
// All archive views share the same printable, typed history admission.
inline bool archive_entry_valid(const HistoryEntry& e) noexcept {
    return e.peer.valid_nonempty() && e.body.valid_nonempty() &&
           workspace_printable(e.peer.view()) && workspace_printable(e.body.view()) &&
           valid_history_origin(e.kind, e.network, e.peer.view());
}
// One predicate for the frozen browser and bounded streaming page reader.
inline bool archive_matches(const HistoryEntry& e, std::optional<dualmesh::Network> network,
                            std::string_view query) noexcept {
    return (!network || e.network == *network) &&
           (archive_contains(e.peer.view(), query) || archive_contains(e.body.view(), query));
}
class ArchiveBrowser final {
public:
    // Builder is private to the caller until complete capture and checked release.
    bool append_segment(const Workspace& source) noexcept {
        return append_segment_rows(static_cast<unsigned>(source.history_size()),
                                   [&](unsigned i, HistoryEntry& row) {
                                       row = *source.history(i);
                                       return true;
                                   });
    }
    // Read immutable caller-owned rows, one at a time. Do not advance the
    // published entry count until the whole segment has passed admission.
    template <class Read>
    bool append_segment_rows(unsigned count, Read&& read) noexcept {
        if (ready_ || segments_ >= shelf_segments || !count || count > history_capacity ||
            count > shelf_entries - entries_)
            return false;
        for (unsigned i = 0; i < count; ++i) {
            HistoryEntry row{};
            if (!read(i, row) || !archive_entry_valid(row)) {
                for (unsigned j = 0; j < i; ++j)
                    rows_[entries_ + j] = {};
                return false;
            }
            rows_[entries_ + i] = {segments_, i, row};
        }
        entries_ += count;
        ++segments_;
        return true;
    }
    void finish() noexcept {
        ready_ = true;
        reindex();
    }
    void close() noexcept {
        for (auto& row : rows_)
            row = {};
        indices_ = {};
        segments_ = entries_ = matches_ = position_ = saved_position_ = 0;
        ready_ = scoped_ = false;
        query_ = {};
        saved_query_ = {};
        network_.reset();
        saved_network_.reset();
        scope_ = {};
    }
    bool ready() const noexcept { return ready_; }
    unsigned segments() const noexcept { return ready_ ? segments_ : 0; }
    unsigned entries() const noexcept { return ready_ ? entries_ : 0; }
    unsigned matches() const noexcept { return ready_ ? matches_ : 0; }
    unsigned position() const noexcept { return selected() ? position_ + 1 : 0; }
    std::optional<dualmesh::Network> network() const noexcept { return network_; }
    std::string_view query() const noexcept { return query_.view(); }
    const ArchiveRow* match(unsigned i) const noexcept {
        return ready_ && i < matches_ ? &rows_[indices_[i]] : nullptr;
    }
    const ArchiveRow* selected() const noexcept { return match(position_); }
    bool scoped() const noexcept { return scoped_; }
    bool filter(std::optional<dualmesh::Network> n, std::string_view q) noexcept {
        if (!ready_ || scoped_ || (n && !dualmesh::valid_network(*n)) || q.size() > 32 ||
            !workspace_printable(q))
            return false;
        dualmesh::FixedText<32> text{};
        if (!q.empty() && !text.assign(q)) return false;
        network_ = n;
        query_ = text;
        reindex();
        return true;
    }
    bool type(char c) noexcept {
        if (!ready_ || static_cast<unsigned char>(c) < 32 || static_cast<unsigned char>(c) > 126 ||
            query().size() == 32)
            return false;
        std::array<char, 32> text{};
        auto q = query();
        std::copy(q.begin(), q.end(), text.begin());
        text[q.size()] = c;
        if (!query_.assign({text.data(), q.size() + 1})) return false;
        reindex();
        return true;
    }
    bool erase() noexcept {
        if (!ready_ || query().empty()) return false;
        auto q = query();
        dualmesh::FixedText<32> text{};
        if (q.size() > 1 && !text.assign(q.substr(0, q.size() - 1))) return false;
        query_ = text;
        reindex();
        return true;
    }
    bool cycle_network() noexcept {
        if (!ready_ || scoped_) return false;
        network_ = !network_ ? std::optional<dualmesh::Network>{dualmesh::Network::meshtastic}
                   : *network_ == dualmesh::Network::meshtastic
                       ? std::optional<dualmesh::Network>{dualmesh::Network::meshcore}
                       : std::nullopt;
        reindex();
        return true;
    }
    bool move(bool forward) noexcept {
        if (!ready_ || !matches_) return false;
        position_ = (position_ + (forward ? 1 : matches_ - 1)) % matches_;
        return true;
    }
    bool enter_scope() noexcept {
        const auto* row = selected();
        if (!row || scoped_) return false;
        scope_ = row->message;
        saved_query_ = query_;
        saved_network_ = network_;
        saved_position_ = position_;
        scoped_ = true;
        network_ = scope_.network;
        query_ = {};
        reindex();
        return true;
    }
    bool leave_scope() noexcept {
        if (!ready_ || !scoped_) return false;
        scoped_ = false;
        scope_ = {};
        network_ = saved_network_;
        query_ = saved_query_;
        saved_network_.reset();
        saved_query_ = {};
        reindex();
        position_ = saved_position_ < matches_ ? saved_position_ : 0;
        saved_position_ = 0;
        return true;
    }

private:
    void reindex() noexcept {
        matches_ = 0;
        position_ = 0;
        indices_ = {};
        for (unsigned i = 0; i < entries_; ++i) {
            const auto& e = rows_[i].message;
            if ((scoped_ && (e.network != scope_.network || e.kind != scope_.kind ||
                             e.peer.view() != scope_.peer.view())) ||
                !archive_matches(e, network_, query()))
                continue;
            indices_[matches_++] = static_cast<std::uint8_t>(i);
        }
    }
    static_assert(shelf_entries <= 256, "index must represent every entry");
    std::array<ArchiveRow, shelf_entries> rows_{};
    std::array<std::uint8_t, shelf_entries> indices_{};
    unsigned segments_{}, entries_{}, matches_{}, position_{}, saved_position_{};
    bool ready_{}, scoped_{};
    dualmesh::FixedText<32> query_{}, saved_query_{};
    std::optional<dualmesh::Network> network_{}, saved_network_{};
    HistoryEntry scope_{};
};
enum class ArchiveRead { unavailable, invalid, empty, verified };
enum class ArchiveSeal {
    ok,
    missing,
    invalid,
    unavailable,
    empty,
    duplicate,
    full,
    uncertain,
    bad_query,
    canceled
};
inline const char* archive_seal_text(ArchiveSeal s) noexcept {
    switch (s) {
        case ArchiveSeal::ok:
            return "verified";
        case ArchiveSeal::missing:
            return "empty shelf";
        case ArchiveSeal::invalid:
            return "invalid shelf; inspect offline";
        case ArchiveSeal::unavailable:
            return "unavailable";
        case ArchiveSeal::empty:
            return "no history";
        case ArchiveSeal::duplicate:
            return "duplicate snapshot";
        case ArchiveSeal::full:
            return "shelf full; no eviction";
        case ArchiveSeal::uncertain:
            return "commit uncertain; storage inhibited";
        case ArchiveSeal::bad_query:
            return "invalid query";
        case ArchiveSeal::canceled:
            return "canceled before dispatch";
    }
    return "invalid";
}
class ArchiveCapturePort {
public:
    virtual ~ArchiveCapturePort() = default;
    // Executor owns a CLOSED unpublished destination until completion/drain.
    // Failure must leave it closed; a success must be a checked complete capture.
    virtual ArchiveRead capture_closed(ArchiveBrowser& destination) noexcept = 0;
    virtual ArchiveSeal seal_history(const Workspace&) noexcept { return ArchiveSeal::unavailable; }
};
}  // namespace meshable::pager_app
