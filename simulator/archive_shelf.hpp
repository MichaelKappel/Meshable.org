#pragma once
// Linux diagnostic history-only exports. Plaintext with CRC, not authentication.
// Immutable fixed leaves, cooperative mounted owner, no automatic removal/replay.
#include "mounted_state.hpp"
#include "storage/sd_workspace.hpp"
#include "app/archive_browser.hpp"
#include <memory>
#include <new>
namespace meshable::simulator::archive {
using pager_storage::WorkspaceRecord;
using pager_app::Workspace;
constexpr unsigned capacity = MountedDirectory::archive_slots, page_size = 8;
constexpr unsigned max_entries = capacity * pager_app::history_capacity;
static_assert(capacity == pager_app::shelf_segments);
using Status = pager_app::ArchiveSeal;
inline const char* status_name(Status s) noexcept {
    return pager_app::archive_seal_text(s);
}
// MSA distinguishes exports from live MSW journals. The same validated field
// layout is reused, with a slot-bound ordinal instead of a workspace generation.
inline bool encode(const Workspace& source, unsigned slot, WorkspaceRecord& out) noexcept {
    if (slot >= capacity || !source.history_size()) return false;
    WorkspaceRecord candidate{};
    if (!pager_storage::encode_record(source, slot + 1, candidate, true)) return false;
    out = candidate;
    return true;
}
inline bool valid(const WorkspaceRecord& record, unsigned slot) noexcept {
    return slot < capacity && pager_storage::workspace_word(record, 8) == slot + 1 &&
           pager_storage::validate_record(record, true);
}
inline bool decode(const WorkspaceRecord& record, unsigned slot, Workspace& out) noexcept {
    if (slot >= capacity || pager_storage::workspace_word(record, 8) != slot + 1) return false;
    return pager_storage::decode_record(record, out, true);
}
inline bool archive_row(const WorkspaceRecord& record, unsigned i,
                        pager_app::HistoryEntry& row) noexcept {
    pager_storage::HistoryFields f{};
    if (!pager_storage::history_fields(record, i, f)) return false;
    row.kind = f.kind;
    row.network = f.network;
    return row.peer.assign(f.peer) && row.body.assign(f.body) &&
           pager_app::archive_entry_valid(row);
}
struct Match {
    unsigned segment{}, entry{};
    pager_app::HistoryEntry message{};
};
struct Page {
    unsigned segments{}, entries{}, matches{}, number{}, count{};
    std::array<Match, page_size> rows{};
};
class Shelf final : public pager_app::ArchiveCapturePort {
    struct Catalog {
        unsigned count{};
        std::array<WorkspaceRecord, capacity> records{};
    };
    // Fixed-size host-only scratch reserved once, never on the executor stack.
    // Sole media lease serializes all users; no scratch use on a denied claim.
    struct SealScratch {
        Catalog before{};
        WorkspaceRecord candidate{}, readback{};
    };
    std::unique_ptr<SealScratch> seal_scratch_;
    MountedDirectory& owner_;
    pager_storage::SessionAccess& access_;
    const std::uint64_t lease_;
    static bool read_exact(int fd, WorkspaceRecord& bytes) noexcept {
        struct stat st {};
        unsigned char tail{};
        return ::fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_nlink == 1 &&
               st.st_size == static_cast<off_t>(bytes.size()) &&
               ::pread(fd, bytes.data(), bytes.size(), 0) == static_cast<ssize_t>(bytes.size()) &&
               ::pread(fd, &tail, 1, static_cast<off_t>(bytes.size())) == 0;
    }
    Status scan(Catalog& catalog) noexcept {
        catalog.count = 0;
        bool gap = false;
        for (unsigned i = 0; i < capacity; ++i) {
            const int fd = owner_.open_archive(i, O_RDONLY);
            if (fd < 0) {
                if (errno != ENOENT || !owner_.archive_missing(i)) return Status::unavailable;
                gap = true;
                continue;
            }
            const bool read = read_exact(fd, catalog.records[i]);
            const bool closed = ::close(fd) == 0;
            if (!closed) return Status::unavailable;
            if (!read || gap || !valid(catalog.records[i], i)) return Status::invalid;
            ++catalog.count;
        }
        return catalog.count ? Status::ok : Status::missing;
    }
    // Bounded one-segment scan. A visitor sees validated canonical history
    // only; its output remains private until all leaves and release pass.
    template <class Visitor>
    Status scan_history(Visitor&& visit) noexcept {
        bool gap = false;
        unsigned count = 0;
        WorkspaceRecord record{};
        for (unsigned i = 0; i < capacity; ++i) {
            const int fd = owner_.open_archive(i, O_RDONLY);
            if (fd < 0) {
                if (errno != ENOENT || !owner_.archive_missing(i)) return Status::unavailable;
                gap = true;
                continue;
            }
            const bool read = read_exact(fd, record);
            const bool closed = ::close(fd) == 0;
            if (!closed) return Status::unavailable;
            if (!read || gap || !valid(record, i)) return Status::invalid;
            for (unsigned j = 0; j < record[5]; ++j) {
                pager_app::HistoryEntry row{};
                if (!archive_row(record, j, row)) return Status::invalid;
            }
            if (!visit(i, record)) return Status::invalid;
            ++count;
        }
        return count ? Status::ok : Status::missing;
    }
    Status finish(Status result, bool dispatched = false) noexcept {
        if (dispatched && result != Status::ok) access_.report_uncertain(lease_);
        const bool released = access_.release(lease_);
        return released ? result : dispatched ? Status::uncertain : Status::unavailable;
    }

public:
    // Allocation failure leaves read-only browsing available, never a partial seal.
    Shelf(MountedDirectory& owner, pager_storage::SessionAccess& access,
          bool reserve_seal_scratch = true) noexcept
        : seal_scratch_(reserve_seal_scratch ? new(std::nothrow) SealScratch : nullptr),
          owner_(owner),
          access_(access),
          lease_(owner.identity().generation) {}
    bool can_seal() const noexcept { return bool(seal_scratch_); }
    Shelf(const Shelf&) = delete;
    Shelf& operator=(const Shelf&) = delete;
    // Private unpublished builder: one record at a time, no full Catalog or
    // second browser object. Clear partial results on EVERY failure.
    pager_app::ArchiveRead capture_closed(pager_app::ArchiveBrowser& output) noexcept override {
        using R = pager_app::ArchiveRead;
        if (output.ready()) return R::unavailable;
        output.close();
        if (!access_.acquire(lease_)) return R::unavailable;
        const auto result = finish(scan_history([&](unsigned, const WorkspaceRecord& r) {
            return output.append_segment_rows(r[5], [&](unsigned i, pager_app::HistoryEntry& row) {
                return archive_row(r, i, row);
            });
        }));
        if (result != Status::ok && result != Status::missing) {
            output.close();
            return result == Status::invalid ? R::invalid : R::unavailable;
        }
        output.finish();
        return result == Status::ok ? R::verified : R::empty;
    }
    // Capture all validated entries atomically with respect to the cooperative
    // media owner. Failure leaves output untouched; no cached result from disk
    // is published before the checked release.
    Status snapshot(pager_app::ArchiveBrowser& output) noexcept {
        pager_app::ArchiveBrowser candidate{};
        const auto result = capture_closed(candidate);
        using R = pager_app::ArchiveRead;
        if (result == R::verified || result == R::empty) {
            output = candidate;
            return result == R::verified ? Status::ok : Status::missing;
        }
        return result == R::invalid ? Status::invalid : Status::unavailable;
    }
    Status find(std::optional<dualmesh::Network> network, std::string_view query, unsigned page,
                Page& output) noexcept {
        if ((network && !dualmesh::valid_network(*network)) || query.size() > 32 ||
            !pager_app::workspace_printable(query) || page >= max_entries / page_size)
            return Status::bad_query;
        if (!access_.acquire(lease_)) return Status::unavailable;
        Page candidate{};
        candidate.number = page;
        const auto result = finish(scan_history([&](unsigned segment, const WorkspaceRecord& r) {
            ++candidate.segments;
            candidate.entries += r[5];
            for (unsigned i = 0; i < r[5]; ++i) {
                pager_app::HistoryEntry e{};
                if (!archive_row(r, i, e)) return false;
                if (pager_app::archive_matches(e, network, query)) {
                    const unsigned position = candidate.matches++;
                    if (position >= page * page_size && candidate.count < page_size)
                        candidate.rows[candidate.count++] = {segment, i, e};
                }
            }
            return true;
        }));
        if (result == Status::ok || result == Status::missing) output = candidate;
        return result;
    }
    Status seal_history(const Workspace& source) noexcept override { return seal(source); }
    Status seal(const Workspace& source) noexcept {
        if (!source.history_size()) return Status::empty;
        if (!seal_scratch_ || !access_.acquire(lease_)) return Status::unavailable;
        auto& before = seal_scratch_->before;
        const auto state = scan(before);
        if (state != Status::ok && state != Status::missing) return finish(state);
        auto& candidate = seal_scratch_->candidate;
        for (unsigned i = 0; i < before.count; ++i) {
            if (!pager_storage::encode_record(source, i + 1, candidate, true))
                return finish(Status::invalid);
            if (candidate == before.records[i]) return finish(Status::duplicate);
        }
        if (before.count == capacity) return finish(Status::full);
        const unsigned slot = before.count;
        if (!pager_storage::encode_record(source, slot + 1, candidate, true) ||
            !owner_.archive_missing(slot) || !access_.valid(lease_))
            return finish(Status::unavailable);
        const int fd = owner_.open_archive(slot, O_RDWR | O_CREAT | O_EXCL);
        if (fd < 0) return finish(Status::unavailable);
        auto& readback = seal_scratch_->readback;
        const bool ok = ::write(fd, candidate.data(), candidate.size()) ==
                            static_cast<ssize_t>(candidate.size()) &&
                        ::fsync(fd) == 0 && read_exact(fd, readback) && readback == candidate;
        const bool closed = ::close(fd) == 0;
        if (!ok || !closed || !owner_.sync_directory()) return finish(Status::uncertain, true);
        // Verify every leaf against the exact retained bytes, without a second
        // full Catalog. Missing suffix must still be positively absent.
        for (unsigned i = 0; i < capacity; ++i) {
            if (i > slot) {
                if (!owner_.archive_missing(i)) return finish(Status::uncertain, true);
                continue;
            }
            const int check = owner_.open_archive(i, O_RDONLY);
            if (check < 0) return finish(Status::uncertain, true);
            const bool read = read_exact(check, readback);
            const bool closed_check = ::close(check) == 0;
            if (!read || !closed_check || readback != (i == slot ? candidate : before.records[i]))
                return finish(Status::uncertain, true);
        }
        return finish(Status::ok, true);
    }
};
}  // namespace meshable::simulator::archive
