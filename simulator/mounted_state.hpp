#pragma once
// Linux simulator only. The directory identity is a host surrogate, not SD CID.
#include "storage/vfs_sd.hpp"
#include <sys/file.h>
#include <filesystem>
namespace meshable::simulator {
class MountedDirectory final : public pager_storage::MountedMediaPort {
public:
    enum class Domain { legacy, sealed_workspace };
    explicit MountedDirectory(const std::filesystem::path& root, Domain domain = Domain::legacy)
        : root_(std::filesystem::absolute(root).lexically_normal().string()), domain_(domain) {
        if (root_ == "/" ||
            root_.size() + 1 +
                    (domain_ == Domain::sealed_workspace ? sizeof("meshable-sealed-workspace-a.bin")
                                                         : sizeof("meshable-workspace-a.bin")) >
                128)
            return;
        fd_ = ::open(root_.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (fd_ < 0) return;
        if (::flock(fd_, LOCK_EX | LOCK_NB) != 0 || ::fstat(fd_, &initial_) != 0 || !current())
            return;
        // Identity is local to this owner lifetime; never persist as a card identity.
        identity_.generation = 1;
        identity_.mounted = true;
        auto dev = static_cast<std::uint64_t>(initial_.st_dev),
             ino = static_cast<std::uint64_t>(initial_.st_ino);
        for (unsigned i = 0; i < 8; ++i) {
            identity_.cid[i] = static_cast<std::uint8_t>(dev >> (8 * i));
            identity_.cid[8 + i] = static_cast<std::uint8_t>(ino >> (8 * i));
        }
        ready_ = identity_.usable();
    }
    MountedDirectory(const MountedDirectory&) = delete;
    MountedDirectory& operator=(const MountedDirectory&) = delete;
    ~MountedDirectory() {
        if (fd_ >= 0) ::close(fd_);
    }
    bool ready() const noexcept { return ready_ && !inhibited_; }
    bool poll() noexcept {
        if (!ready()) return false;
        if (!current() || !safe_slots()) {
            recovery_required();
            return false;
        }
        return true;
    }
    const auto& identity() const noexcept { return identity_; }
    const char* path() const noexcept { return root_.c_str(); }
    bool claim() noexcept override {
        if (!ready() || held_) return false;
        if (!poll()) return false;
        held_ = true;
        return true;
    }
    bool observe(pager_storage::MountedIdentity& out) noexcept override {
        if (!held_ || !ready()) return false;
        if (!poll()) return false;
        out = identity_;
        return true;
    }
    bool permits_path(const char* path) const noexcept override {
        if (!path) return false;
        const std::string_view full(path), base(root_);
        if (full.size() <= base.size() || full.substr(0, base.size()) != base ||
            full[base.size()] != '/')
            return false;
        if (domain_ == Domain::sealed_workspace) {
            for (auto* leaf : sealed_leaves)
                if (full.substr(base.size() + 1) == leaf) return true;
        } else
            for (unsigned i = 0; i < 4; ++i)
                if (full.substr(base.size() + 1) == leaves_[i]) return true;
        return false;
    }
    bool authorize_replace(const char* path) noexcept override {
        return held_ && permits_path(path) && poll();
    }
    bool finish_replace() noexcept override {
        return held_ && poll() && (domain_ != Domain::sealed_workspace || sync_directory());
    }
    bool missing(const char* path) noexcept override {
        if (!held_ || !ready() || !current() || !path) return false;
        if (!permits_path(path)) return false;
        const auto* leaf = path + root_.size() + 1;
        struct stat st {};
        return ::fstatat(fd_, leaf, &st, AT_SYMLINK_NOFOLLOW) < 0 && errno == ENOENT;
    }
    static constexpr const char* sealed_leaves[2] = {"meshable-sealed-workspace-a.bin",
                                                     "meshable-sealed-workspace-b.bin"};
    // Two fixed public-fixture identifier domains; descriptor-relative under the same claim.
    enum class IdentifierDomain { incoming, outgoing };
    static constexpr const char* replay_leaf = "meshable-pki-replay.bin";
    static constexpr const char* sequence_leaf = "meshable-pki-outgoing.bin";
    int open_replay(int flags, IdentifierDomain domain = IdentifierDomain::incoming) noexcept {
        const auto* leaf = identifier_leaf(domain);
        if (!leaf || domain_ != Domain::legacy) {
            errno = EINVAL;
            return -1;
        }
        if (flags != O_RDONLY && flags != O_RDWR && flags != (O_RDWR | O_CREAT | O_EXCL)) {
            errno = EINVAL;
            return -1;
        }
        if (!held_ || !poll()) {
            errno = EIO;
            return -1;
        }
        return ::openat(fd_, leaf, flags | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC, 0600);
    }
    bool replay_missing(IdentifierDomain domain = IdentifierDomain::incoming) noexcept {
        const auto* leaf = identifier_leaf(domain);
        if (!leaf || domain_ != Domain::legacy) return false;
        if (!held_ || !poll()) return false;
        struct stat st {};
        return ::fstatat(fd_, leaf, &st, AT_SYMLINK_NOFOLLOW) < 0 && errno == ENOENT;
    }
    static constexpr const char* vault_leaves[2] = {"meshable-vault-a.bin", "meshable-vault-b.bin"};
    int open_vault(unsigned slot, int flags) noexcept {
        if (domain_ != Domain::legacy || slot > 1 ||
            (flags != O_RDONLY && flags != O_RDWR && flags != (O_RDWR | O_CREAT | O_EXCL))) {
            errno = EINVAL;
            return -1;
        }
        if (!held_ || !poll()) {
            errno = EIO;
            return -1;
        }
        return ::openat(fd_, vault_leaves[slot], flags | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC, 0600);
    }
    bool vault_missing(unsigned slot) noexcept {
        if (domain_ != Domain::legacy || slot > 1 || !held_ || !poll()) return false;
        struct stat st {};
        return ::fstatat(fd_, vault_leaves[slot], &st, AT_SYMLINK_NOFOLLOW) < 0 && errno == ENOENT;
    }
    static constexpr unsigned archive_slots = 8;
    static constexpr const char* archive_leaves[archive_slots] = {
        "meshable-archive-0.bin", "meshable-archive-1.bin", "meshable-archive-2.bin",
        "meshable-archive-3.bin", "meshable-archive-4.bin", "meshable-archive-5.bin",
        "meshable-archive-6.bin", "meshable-archive-7.bin"};
    int open_archive(unsigned slot, int flags) noexcept {
        if (domain_ != Domain::legacy || slot >= archive_slots ||
            (flags != O_RDONLY && flags != (O_RDWR | O_CREAT | O_EXCL))) {
            errno = EINVAL;
            return -1;
        }
        if (!held_ || !poll()) {
            errno = EIO;
            return -1;
        }
        return ::openat(fd_, archive_leaves[slot], flags | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC,
                        0600);
    }
    bool archive_missing(unsigned slot) noexcept {
        if (domain_ != Domain::legacy || slot >= archive_slots || !held_ || !poll()) return false;
        struct stat st {};
        return ::fstatat(fd_, archive_leaves[slot], &st, AT_SYMLINK_NOFOLLOW) < 0 &&
               errno == ENOENT;
    }
    bool sync_directory() noexcept { return held_ && poll() && ::fsync(fd_) == 0 && poll(); }
    bool relinquish() noexcept override {
        if (!held_) return false;
        held_ = false;
        return ready();
    }
    void recovery_required() noexcept override { inhibited_ = true; }

private:
    static const char* identifier_leaf(IdentifierDomain domain) noexcept {
        switch (domain) {
            case IdentifierDomain::incoming:
                return replay_leaf;
            case IdentifierDomain::outgoing:
                return sequence_leaf;
        }
        return nullptr;
    }
    bool current() const noexcept {
        struct stat st {};
        return ::lstat(root_.c_str(), &st) == 0 && S_ISDIR(st.st_mode) &&
               st.st_dev == initial_.st_dev && st.st_ino == initial_.st_ino;
    }
    bool safe_slots() const noexcept {
        // A sealed workspace has its own isolated directory. Never silently
        // switch to a plaintext journal or admit a mixed backup domain.
        auto allowed = [&](const char* leaf, bool permitted) {
            struct stat st {};
            if (::fstatat(fd_, leaf, &st, AT_SYMLINK_NOFOLLOW) == 0)
                return permitted && S_ISREG(st.st_mode) && st.st_nlink == 1;
            return errno == ENOENT;
        };
        for (auto* leaf : leaves_)
            if (!allowed(leaf, domain_ == Domain::legacy)) return false;
        for (auto* leaf : archive_leaves)
            if (!allowed(leaf, domain_ == Domain::legacy)) return false;
        for (auto* leaf : sealed_leaves)
            if (!allowed(leaf, domain_ == Domain::sealed_workspace)) return false;
        return true;
    }
    static constexpr const char* leaves_[] = {"meshable-prefs-a.bin",
                                              "meshable-prefs-b.bin",
                                              "meshable-workspace-a.bin",
                                              "meshable-workspace-b.bin",
                                              replay_leaf,
                                              sequence_leaf,
                                              vault_leaves[0],
                                              vault_leaves[1]};
    std::string root_;
    const Domain domain_;
    int fd_{-1};
    struct stat initial_ {};
    pager_storage::MountedIdentity identity_{};
    bool ready_{}, held_{}, inhibited_{};
};
}  // namespace meshable::simulator
