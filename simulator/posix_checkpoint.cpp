#include "posix_checkpoint.hpp"
#include "storage/checkpoint_record.hpp"
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <openssl/evp.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
namespace meshable::simulator::sealed_workspace {
namespace {
constexpr char leaf[] = "checkpoint.bin", stage[] = "checkpoint.pending";
namespace cp = checkpoint_record;
bool digest(const std::uint8_t* bytes, std::size_t size, Digest& d) noexcept {
    unsigned n = 0;
    return EVP_Digest(bytes, size, d.data(), &n, EVP_sha256(), nullptr) == 1 && n == d.size();
}
bool absent(int dir, const char* name) noexcept {
    struct stat s {};
    return fstatat(dir, name, &s, AT_SYMLINK_NOFOLLOW) == -1 && errno == ENOENT;
}
bool regular(int fd) noexcept {
    struct stat s {};
    return fstat(fd, &s) == 0 && S_ISREG(s.st_mode) && s.st_uid == geteuid() &&
           (s.st_mode & 07777) == 0600 && s.st_nlink == 1;
}
bool transfer(int fd, std::uint8_t* data, std::size_t n, bool writing) noexcept {
    while (n) {
        const auto done = writing ? ::write(fd, data, n) : ::read(fd, data, n);
        if (done < 0 && errno == EINTR) continue;
        if (done <= 0) return false;
        data += done;
        n -= static_cast<std::size_t>(done);
    }
    return true;
}
}  // namespace
PosixCheckpoint::PosixCheckpoint(const char* path, const VaultId& id) noexcept
    : process_(getpid()), vault_(id) {
    if (!path || path[0] != '/' || std::strlen(path) >= path_.size() ||
        !std::any_of(id.begin(), id.end(), [](auto b) { return b != 0; }))
        return;
    std::strcpy(path_.data(), path);
    directory_ = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (directory_ < 0) return;
    struct stat s {};
    if (fstat(directory_, &s) != 0 || !S_ISDIR(s.st_mode) || s.st_uid != geteuid() ||
        (s.st_mode & 07777) != 0700 || !current_directory() ||
        flock(directory_, LOCK_EX | LOCK_NB) != 0 || !clean_stage() || fsync(directory_) != 0) {
        close(directory_);
        directory_ = -1;
        return;
    }
    fault_ = false;
}
PosixCheckpoint::~PosixCheckpoint() {
    if (directory_ >= 0) close(directory_);
}
bool PosixCheckpoint::current_directory() const noexcept {
    struct stat opened {
    }, named{};
    return fstat(directory_, &opened) == 0 && lstat(path_.data(), &named) == 0 &&
           S_ISDIR(named.st_mode) && opened.st_dev == named.st_dev &&
           opened.st_ino == named.st_ino && opened.st_uid == geteuid() &&
           (opened.st_mode & 07777) == 0700;
}
bool PosixCheckpoint::ready() const noexcept {
    if (directory_ < 0 || fault_ || process_ != getpid()) return false;
    if (!current_directory()) {
        fault_ = true;
        return false;
    }
    return true;
}
bool PosixCheckpoint::clean_stage() const noexcept {
    return absent(directory_, stage);
}
bool PosixCheckpoint::read(const VaultId& id, Checkpoint& out) noexcept {
    if (!ready() || id != vault_ || !clean_stage()) return false;
    const int fd = openat(directory_, leaf, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return false;
    struct stat s {};
    cp::Record r{};
    bool ok = regular(fd) && fstat(fd, &s) == 0 && s.st_size == static_cast<off_t>(r.size()) &&
              transfer(fd, r.data(), r.size(), false);
    std::uint8_t extra{};
    if (ok) ok = ::read(fd, &extra, 1) == 0;
    struct stat after {
    }, named{};
    if (ok)
        ok = regular(fd) && fstat(fd, &after) == 0 &&
             fstatat(directory_, leaf, &named, AT_SYMLINK_NOFOLLOW) == 0 &&
             s.st_dev == after.st_dev && s.st_ino == after.st_ino && s.st_size == after.st_size &&
             s.st_ctim.tv_sec == after.st_ctim.tv_sec &&
             s.st_ctim.tv_nsec == after.st_ctim.tv_nsec && after.st_dev == named.st_dev &&
             after.st_ino == named.st_ino && after.st_size == named.st_size &&
             after.st_ctim.tv_sec == named.st_ctim.tv_sec &&
             after.st_ctim.tv_nsec == named.st_ctim.tv_nsec;
    if (close(fd) != 0) ok = false;
    if (!ok || !ready() || !clean_stage() || !cp::decode(id, r, digest, out)) return false;
    established_ = true;
    return true;
}
bool PosixCheckpoint::persist(const Checkpoint& c, bool create) noexcept {
    cp::Record r{};
    if (!ready() || !clean_stage() || !cp::encode(vault_, c, digest, r)) return false;
    const int fd =
        openat(directory_, stage, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) {
        fault_ = true;
        return false;
    }
    bool ok = regular(fd) && transfer(fd, r.data(), r.size(), true) && fsync(fd) == 0;
    if (close(fd) != 0) ok = false;
    // A failed/ambiguous transaction is never repaired or retried here. An
    // orphan pending file blocks fresh sessions pending explicit review.
    if (ok) ok = ready();
    if (ok) {
        if (create)
            ok = linkat(directory_, stage, directory_, leaf, 0) == 0 &&
                 unlinkat(directory_, stage, 0) == 0;
        else
            ok = renameat(directory_, stage, directory_, leaf) == 0;
    }
    if (ok) ok = fsync(directory_) == 0;
    if (!ok) {
        fault_ = true;
        return false;
    }
    Checkpoint observed{};
    if (!read(vault_, observed) || observed != c) {
        fault_ = true;
        return false;
    }
    return true;
}
bool PosixCheckpoint::provision_empty() noexcept {
    return ready() && !established_ && absent(directory_, leaf) && persist(Checkpoint{}, true);
}
bool PosixCheckpoint::advance(const VaultId& id, const Checkpoint& expected,
                              const Checkpoint& next) noexcept {
    if (!ready() || id != vault_ || !cp::adjacent(expected, next)) return false;
    Checkpoint old{};
    return read(id, old) && old == expected && persist(next, false);
}
}  // namespace meshable::simulator::sealed_workspace
