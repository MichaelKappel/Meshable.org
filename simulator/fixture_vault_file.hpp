#pragma once
#include "fixture_vault.hpp"
#include "mounted_state.hpp"
#include <limits>
namespace meshable::simulator::vault {
// Cooperative Linux owner. No repair, implicit initialization, rollback protection or target
// linkage.
class File final {
    enum class Read { absent, valid, failed };
    struct Slot {
        bool present{};
        Record bytes{};
        Decoded value{};
    };
    using Pair = std::array<Slot, 2>;
    MountedDirectory& owner_;
    pager_storage::SessionAccess& session_;
    const std::uint64_t lease_;
    Pair observed_{};
    Profile live_{};
    unsigned current_{};
    bool unlocked_{}, blocked_{};
    static bool exact_fd(int fd) noexcept {
        struct stat st {};
        return ::fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_nlink == 1 &&
               st.st_size == static_cast<off_t>(record_size);
    }
    static bool read_bytes(int fd, Record& out) noexcept {
        unsigned char extra{};
        return exact_fd(fd) &&
               ::pread(fd, out.data(), out.size(), 0) == static_cast<ssize_t>(out.size()) &&
               ::pread(fd, &extra, 1, out.size()) == 0;
    }
    Read read_slot(unsigned n, Slot& out) noexcept {
        const int fd = owner_.open_vault(n, O_RDONLY);
        if (fd < 0) return errno == ENOENT && owner_.vault_missing(n) ? Read::absent : Read::failed;
        Slot slot{};
        const bool read = read_bytes(fd, slot.bytes);
        const bool closed = ::close(fd) == 0;
        if (!read || !closed || !vault::open(slot.bytes, fixture_phrase, slot.value) ||
            ((slot.value.generation - 1) & 1) != n)
            return Read::failed;
        slot.present = true;
        out = slot;
        return Read::valid;
    }
    bool scan(Pair& out, unsigned& latest) noexcept {
        Pair p{};
        const auto a = read_slot(0, p[0]), b = read_slot(1, p[1]);
        if (a == Read::failed || b == Read::failed) return false;
        if (!p[0].present && p[1].present) return false;
        if (p[0].present && !p[1].present && p[0].value.generation != 1) return false;
        latest = 0;
        if (p[1].present) {
            if (p[0].value.id != p[1].value.id) return false;
            const auto x = p[0].value.generation, y = p[1].value.generation;
            if (x > y) {
                if (x - y != 1) return false;
            } else {
                if (y - x != 1) return false;
                latest = 1;
            }
        }
        out = p;
        return true;
    }
    static bool equal(const Pair& a, const Pair& b) noexcept {
        for (unsigned i = 0; i < 2; ++i) {
            if (a[i].present != b[i].present || (a[i].present && a[i].bytes != b[i].bytes))
                return false;
        }
        return true;
    }
    bool end(bool ok, bool dispatched = false) noexcept {
        if (!ok && dispatched) session_.report_uncertain(lease_);
        const bool released = session_.release(lease_);
        if (!ok || !released) {
            block();
            return false;
        }
        return true;
    }
    bool replace(unsigned slot, const Pair& before, const Decoded& value, Pair& after) noexcept {
        Record bytes{};
        if (!seal(value, fixture_phrase, bytes)) return end(false);
        const bool exists = before[slot].present;
        const int fd = owner_.open_vault(slot, exists ? O_RDWR : O_RDWR | O_CREAT | O_EXCL);
        if (fd < 0) return end(false);
        // Exclusive creation itself is a dispatched mutation. Existing slot must still match before
        // write.
        bool dispatched = !exists;
        Record previous{};
        bool ok = (!exists || (read_bytes(fd, previous) && previous == before[slot].bytes)) &&
                  session_.valid(lease_);
        if (ok) {
            dispatched = true;
            ok =
                ::pwrite(fd, bytes.data(), bytes.size(), 0) == static_cast<ssize_t>(bytes.size()) &&
                ::fsync(fd) == 0;
        }
        Record readback{};
        ok = ok && read_bytes(fd, readback) && readback == bytes;
        const bool closed = ::close(fd) == 0;
        unsigned latest = 0;
        Pair verified{};
        ok = ok && closed && owner_.sync_directory() && scan(verified, latest) && latest == slot &&
             verified[slot].bytes == bytes &&
             verified[1 - slot].present == before[1 - slot].present &&
             verified[1 - slot].bytes == before[1 - slot].bytes;
        if (!end(ok, dispatched)) return false;
        after = verified;
        return true;
    }

public:
    File(MountedDirectory& owner, pager_storage::SessionAccess& session) noexcept
        : owner_(owner), session_(session), lease_(owner.identity().generation) {}
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    bool unlocked() const noexcept { return unlocked_; }
    bool blocked() const noexcept { return blocked_; }
    bool dirty() const noexcept {
        return unlocked_ && !(live_ == observed_[current_].value.profile);
    }
    std::uint64_t generation() const noexcept {
        return unlocked_ ? observed_[current_].value.generation : 0;
    }
    Profile profile() const noexcept { return unlocked_ ? live_ : Profile{0, 0}; }
    void lock() noexcept {
        observed_ = {};
        live_ = {0, 0};
        current_ = 0;
        unlocked_ = false;
    }
    void block() noexcept {
        lock();
        blocked_ = true;
    }
    bool initialize() noexcept {
        if (blocked_ || unlocked_ || !session_.acquire(lease_)) return false;
        // Refuse any present entry, even if corrupt; never overwrite or repair.
        if (!owner_.vault_missing(0) || !owner_.vault_missing(1)) {
            const bool released = session_.release(lease_);
            if (!released) block();
            return false;
        }
        Pair empty{}, after{};
        Decoded initial{1, Profile{}, {}};
        if (!new_id(initial.id)) return end(false);
        return replace(0, empty, initial, after);
    }
    bool unlock(std::string_view phrase) noexcept {
        if (blocked_ || unlocked_ || phrase != fixture_phrase || !session_.acquire(lease_))
            return false;
        Pair candidate{};
        unsigned latest = 0;
        const bool ok = scan(candidate, latest);
        if (!end(ok)) return false;
        if (!candidate[latest].present) return false;
        observed_ = candidate;
        current_ = latest;
        live_ = candidate[latest].value.profile;
        unlocked_ = true;
        return true;
    }
    bool edit(Profile p) noexcept {
        if (!unlocked_ || !p.valid()) return false;
        live_ = p;
        return true;
    }
    bool save() noexcept {
        if (!unlocked_ || blocked_) return false;
        if (!session_.acquire(lease_)) {
            block();
            return false;
        }
        Pair actual{};
        unsigned latest = 0;
        if (!scan(actual, latest) || latest != current_ || !equal(actual, observed_))
            return end(false);
        if (!dirty()) return end(true);
        const auto gen = generation();
        if (gen == std::numeric_limits<std::uint64_t>::max()) return end(false);
        Pair after{};
        const unsigned target = 1 - current_;
        if (!replace(target, actual, {gen + 1, live_, observed_[current_].value.id}, after))
            return false;
        observed_ = after;
        current_ = target;
        return true;
    }
};
}  // namespace meshable::simulator::vault
