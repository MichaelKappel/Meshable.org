#pragma once
#include "media_access.hpp"
#include <array>
namespace meshable::pager_storage {
// Physical implementation must supply positive fresh observations (including
// insertion generation and CID), exclusive mount ownership and missing proof.
// This logical session does not hold a physical SPI mutex over FAT operations.
struct MountedIdentity {
    std::uint64_t generation{};
    std::array<std::uint8_t, 16> cid{};
    bool mounted{};
    bool usable() const noexcept {
        if (!generation || !mounted) return false;
        bool nonzero = false, not_ff = false;
        for (auto b : cid) {
            nonzero |= b != 0;
            not_ff |= b != 0xff;
        }
        return nonzero && not_ff;
    }
    bool same(const MountedIdentity& other) const noexcept {
        return usable() && other.usable() && generation == other.generation && cid == other.cid;
    }
};
class MountedMediaPort {
public:
    virtual ~MountedMediaPort() = default;
    // Optional continuous custody evidence for executor-only publication.
    // Pure, bounded, non-I/O observation. Zero means unknown. An unchanged
    // nonzero epoch proves uninterrupted card, namespace, electrical and
    // authorization custody, including transient loss, reset and clock/I2C
    // uncertainty. Never recycle epochs within this owner's lifetime.
    virtual std::uint64_t publication_epoch() const noexcept { return 0; }
    virtual bool claim() noexcept = 0;  // nonblocking exclusive logical ownership
    virtual bool observe(
        MountedIdentity&) noexcept = 0;  // positive fresh evidence, not cached presence
    // Exact owned namespace/leaf check, pure and immutable during this session.
    virtual bool permits_path(const char*) const noexcept = 0;
    // One explicit replacement window inside a read-only claim. The port
    // must deny data mutation outside this window; it is not a file-sector ACL.
    virtual bool authorize_replace(const char*) noexcept = 0;
    virtual bool finish_replace() noexcept = 0;
    virtual bool missing(const char*) noexcept = 0;  // positive directory scan, under claim
    // Logical claim release only; must not resume clients after recovery_required.
    virtual bool relinquish() noexcept = 0;
    // Inhibit mounted-media operations across all clients, even after a failed
    // relinquish. No reset, unmount, rail change or automatic cleanup here.
    virtual void recovery_required() noexcept = 0;
};
// One storage worker; recreate this object and journals after any media change.
class SessionAccess final : public MediaAccess {
public:
    SessionAccess(MountedMediaPort& port, const MountedIdentity& expected) noexcept
        : port_(port), expected_(expected) {}
    SessionAccess(const SessionAccess&) = delete;
    SessionAccess& operator=(const SessionAccess&) = delete;
    ~SessionAccess() {
        if (held_) invalidate();
    }  // logical inhibition only; owner must outlive session
    bool acquire(std::uint64_t lease) noexcept override {
        if (held_ || invalid_ || !expected_.usable() || lease != expected_.generation ||
            !custody_current() || !port_.claim())
            return false;
        held_ = true;
        write_used_ = writing_ = false;
        if (!valid(lease)) {
            release(lease);
            return false;
        }
        return true;
    }
    bool valid(std::uint64_t lease) noexcept override {
        if (!held_ || invalid_ || lease != expected_.generation || !custody_current()) return false;
        MountedIdentity current{};
        if (!port_.observe(current) || !expected_.same(current) || !custody_current()) {
            invalidate();
            return false;
        }
        return true;
    }
    bool release(std::uint64_t lease) noexcept override {
        if (!held_ || lease != expected_.generation) return false;
        if (writing_) invalidate();
        const bool current = valid(lease);
        const bool released = port_.relinquish();
        held_ = writing_ = false;
        if (!current || !released) {
            invalidate();
            return false;
        }
        return true;
    }
    // Exclusively owned fresh claim/release. Legacy coordinator or authorized
    // executor only. This is point-in-time identity, not a media lock.
    bool verify_idle() noexcept {
        if (held_ || !acquire(expected_.generation)) {
            invalidate();
            return false;
        }
        return release(expected_.generation);
    }
    std::uint64_t publication_epoch() const noexcept {
        if (held_ || invalid_ || !expected_.usable()) return 0;
        const auto epoch = port_.publication_epoch();
        return publication_session_epoch_ && epoch != publication_session_epoch_ ? 0 : epoch;
    }
    // Idle coordinator only, without an outstanding executor. Bind the first
    // positive epoch for this session lifetime, even before a request.
    bool guard_idle_publication() noexcept {
        const auto epoch = publication_epoch();
        if (execution_epoch_ || !epoch) {
            invalidate();
            return false;
        }
        publication_session_epoch_ = epoch;
        return true;
    }
    // Executor binds the same admission epoch before touching any journal.
    bool begin_publication(std::uint64_t epoch) noexcept {
        if (execution_epoch_ || !epoch || publication_epoch() != epoch) {
            invalidate();
            return false;
        }
        publication_session_epoch_ = execution_epoch_ = epoch;
        return true;
    }
    // Called only by the exclusively authorized executor. Preserve the full
    // fresh claim/observe/release sequence, then bracket it with continuity.
    bool verify_publication(std::uint64_t epoch) noexcept {
        const bool verified = epoch && execution_epoch_ == epoch && publication_epoch() == epoch &&
                              verify_idle() && publication_epoch() == epoch;
        execution_epoch_ = 0;
        if (!verified) invalidate();
        return verified;
    }
    // Logical fault latch only; no media access or cleanup on the coordinator.
    void reject_publication() noexcept { invalidate(); }
    bool permits_path(const char* path) const noexcept {
        return path && !invalid_ && expected_.usable() && port_.permits_path(path);
    }
    bool authorize_replace(const char* path) noexcept {
        if (write_used_ || writing_ || !permits_path(path) || !valid(expected_.generation))
            return false;
        if (!port_.authorize_replace(path)) {
            invalidate();
            return false;
        }
        writing_ = write_used_ = true;
        return valid(expected_.generation);
    }
    bool finish_replace() noexcept {
        if (!writing_ || !valid(expected_.generation)) return false;
        writing_ = false;
        if (!port_.finish_replace()) {
            invalidate();
            return false;
        }
        return valid(expected_.generation);
    }
    bool missing_verified(const char* path) noexcept override {
        if (!permits_path(path) || !valid(expected_.generation)) return false;
        const bool result = port_.missing(path);
        return valid(expected_.generation) && result;
    }
    // Called by a journal under its current claim on uncertain VFS I/O. The
    // shared session, not just the individual journal, becomes unusable.
    void report_uncertain(std::uint64_t lease) noexcept {
        if (held_ && lease == expected_.generation) invalidate();
    }

private:
    bool custody_current() noexcept {
        // Once bound, the session epoch remains authoritative even outside an
        // executor operation. Legacy unbound host clients keep fresh checks.
        const auto expected = execution_epoch_ ? execution_epoch_ : publication_session_epoch_;
        if (!expected || port_.publication_epoch() == expected) return true;
        invalidate();
        return false;
    }
    void invalidate() noexcept {
        if (!invalid_) {
            invalid_ = true;
            port_.recovery_required();
        }
    }
    MountedMediaPort& port_;
    const MountedIdentity expected_;
    std::uint64_t publication_session_epoch_{}, execution_epoch_{};
    bool held_{}, invalid_{}, write_used_{}, writing_{};
};
}  // namespace meshable::pager_storage
