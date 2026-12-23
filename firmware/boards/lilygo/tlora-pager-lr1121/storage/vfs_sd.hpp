#pragma once
#include "session_access.hpp"
#include "sd_settings.hpp"
#include "sd_workspace.hpp"
#include <array>
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <type_traits>
namespace meshable::pager_storage {
// ESP-IDF FAT VFS candidate. Only an already-mounted, positively identified FAT
// volume can be supplied by the future physical owner. No mount or format here.
// Single storage worker only; never execute in the radio/UI/audio task.
enum class JournalKind { settings, workspace, sealed_workspace };
template <class Port, class Blob,
          JournalKind Kind =
              std::is_same_v<Blob, Record> ? JournalKind::settings : JournalKind::workspace>
class VfsJournalSlots final : public Port {
public:
    VfsJournalSlots(SessionAccess& owner, std::uint64_t lease, const char* mount) noexcept
        : owner_(owner), lease_(lease) {
        if (!mount || mount[0] != '/' || !mount[1]) {
            lease_ = 0;
            return;
        }
        for (unsigned i = 0; i < 2; ++i) {
            const char* leaf =
                Kind == JournalKind::settings
                    ? (i ? "meshable-prefs-b.bin" : "meshable-prefs-a.bin")
                : Kind == JournalKind::sealed_workspace
                    ? (i ? "meshable-sealed-workspace-b.bin" : "meshable-sealed-workspace-a.bin")
                    : (i ? "meshable-workspace-b.bin" : "meshable-workspace-a.bin");
            const int n = std::snprintf(paths_[i].data(), paths_[i].size(), "%s/%s", mount, leaf);
            if (n < 0 || static_cast<std::size_t>(n) >= paths_[i].size()) lease_ = 0;
        }
    }
    VfsJournalSlots(const VfsJournalSlots&) = delete;
    VfsJournalSlots& operator=(const VfsJournalSlots&) = delete;
    ~VfsJournalSlots() {
        if (held_) uncertain();
    }  // no automatic release or physical recovery
    bool begin() noexcept override {
        if (held_ || !lease_ || !owner_.permits_path(paths_[0].data()) ||
            !owner_.permits_path(paths_[1].data()) || !owner_.acquire(lease_))
            return false;
        if (!owner_.permits_path(paths_[0].data()) || !owner_.permits_path(paths_[1].data())) {
            (void)owner_.release(lease_);
            lease_ = 0;
            return false;
        }
        held_ = true;
        fault_ = false;
        seen_.fill(SlotState::unavailable);
        return true;
    }
    bool end() noexcept override {
        if (!held_) return false;
        const bool current = owner_.valid(lease_);
        const bool released = owner_.release(lease_);
        held_ = false;
        if (!current || !released || fault_) {
            lease_ = 0;
            return false;
        }
        return true;
    }
    void commit_uncertain() noexcept override {
        if (held_) uncertain();
    }
    SlotState read(unsigned slot, Blob& out) noexcept override {
        if (slot > 1 || !usable()) return SlotState::unavailable;
        const char* path = paths_[slot].data();
#if defined(__linux__) && !defined(ESP_PLATFORM)
        const int fd = ::open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
#else
        const int fd = ::open(path, O_RDONLY);
#endif
        if (fd < 0) {
            const bool missing = errno == ENOENT && owner_.missing_verified(path);
            if (usable() && missing) return seen_[slot] = SlotState::missing;
            uncertain();
            return SlotState::unavailable;
        }
        struct stat info {};
        SlotState state = SlotState::unavailable;
        if (usable() && ::fstat(fd, &info) == 0) {
            if (!S_ISREG(info.st_mode) || info.st_size < 0 ||
                static_cast<std::uintmax_t>(info.st_size) != candidate_.size())
                state = SlotState::invalid;
            else if (usable() && ::read(fd, candidate_.data(), candidate_.size()) ==
                                     static_cast<ssize_t>(candidate_.size()))
                state = SlotState::ok;
        }
        if (::close(fd) != 0) state = SlotState::unavailable;
        if (!usable() || state == SlotState::unavailable) {
            uncertain();
            return SlotState::unavailable;
        }
        if (state == SlotState::ok) out = candidate_;
        return seen_[slot] = state;
    }
    bool replace(unsigned slot, const Blob& in) noexcept override {
        if (slot > 1 || !usable()) return false;
        // Require a positive read in this claim. Existing fixed-size slots
        // are overwritten in place without truncation; missing slots use
        // exclusive creation. The same continuous owner excludes other writers.
        const auto prior = seen_[slot];
        if ((prior != SlotState::ok && prior != SlotState::missing) ||
            !owner_.authorize_replace(paths_[slot].data())) {
            uncertain();
            return false;
        }
        const int create = prior == SlotState::missing ? (O_CREAT | O_EXCL) : 0;
#if defined(__linux__) && !defined(ESP_PLATFORM)
        const int fd =
            ::open(paths_[slot].data(), O_WRONLY | create | O_NOFOLLOW | O_NONBLOCK, 0600);
#else
        const int fd = ::open(paths_[slot].data(), O_WRONLY | create, 0600);
#endif
        if (fd < 0) {
            uncertain();
            return false;
        }
        struct stat info {};
        const bool writable = usable() && ::fstat(fd, &info) == 0 && S_ISREG(info.st_mode) &&
                              info.st_size == static_cast<decltype(info.st_size)>(
                                                  prior == SlotState::missing ? 0 : in.size())
#if defined(__linux__) && !defined(ESP_PLATFORM)
                              && info.st_nlink == 1
#endif
            ;
        const bool written = writable && usable() &&
                             ::write(fd, in.data(), in.size()) == static_cast<ssize_t>(in.size());
        const bool synced = written && usable() && ::fsync(fd) == 0;
        const bool closed = ::close(fd) == 0;
        if (!usable() || !synced || !closed || !owner_.finish_replace()) {
            uncertain();
            return false;
        }
        seen_[slot] = SlotState::unavailable;  // must read back before any further observation
        return true;
    }

private:
    void uncertain() noexcept {
        fault_ = true;
        owner_.report_uncertain(lease_);
    }
    bool usable() noexcept {
        if (!held_ || fault_) return false;
        if (!owner_.valid(lease_)) {
            fault_ = true;
            return false;
        }
        return true;
    }
    SessionAccess& owner_;
    std::uint64_t lease_;
    Blob candidate_{};
    std::array<SlotState, 2> seen_{};
    std::array<std::array<char, 128>, 2> paths_{};
    bool held_{}, fault_{};
};
using VfsSdSlots = VfsJournalSlots<SlotIo, Record>;
using VfsWorkspaceSlots = VfsJournalSlots<WorkspaceSlots, WorkspaceRecord>;
}  // namespace meshable::pager_storage
