// Linux host-only syscall fault injection; never linked into firmware.
#include "storage/vfs_sd.hpp"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <vector>
#include "check.hpp"
using namespace meshable::pager_storage;
enum class Fault { none, short_read, short_write, sync, close_after_write, readback, final_scan };
static Fault fault = Fault::none;
static int write_fd = -1;
static bool wrote = false;
static unsigned after_write_reads = 0, hits = 0;
extern "C" ssize_t __real_read(int, void*, size_t);
extern "C" ssize_t __real_write(int, const void*, size_t);
extern "C" int __real_fsync(int);
extern "C" int __real_close(int);
extern "C" ssize_t __wrap_read(int fd, void* buf, size_t n) {
    if (fault == Fault::short_read && n > 1) {
        fault = Fault::none;
        ++hits;
        return __real_read(fd, buf, n - 1);
    }
    const auto got = __real_read(fd, buf, n);
    if (wrote && got > 0) {
        ++after_write_reads;
        if ((fault == Fault::readback && after_write_reads == 1) ||
            (fault == Fault::final_scan && after_write_reads == 3)) {
            static_cast<unsigned char*>(buf)[0] ^= 1;
            fault = Fault::none;
            ++hits;
        }
    }
    return got;
}
extern "C" ssize_t __wrap_write(int fd, const void* buf, size_t n) {
    write_fd = fd;
    wrote = true;
    if (fault == Fault::short_write && n > 1) {
        fault = Fault::none;
        ++hits;
        return __real_write(fd, buf, n - 1);
    }
    return __real_write(fd, buf, n);
}
extern "C" int __wrap_fsync(int fd) {
    if (fault == Fault::sync && fd == write_fd) {
        fault = Fault::none;
        ++hits;
        errno = EIO;
        return -1;
    }
    return __real_fsync(fd);
}
extern "C" int __wrap_close(int fd) {
    const int result = __real_close(fd);
    // Simulate an uncertain reported completion after actually closing the host fd.
    if (fault == Fault::close_after_write && fd == write_fd) {
        fault = Fault::none;
        ++hits;
        errno = EIO;
        return -1;
    }
    return result;
}
class Owner final : public MountedMediaPort {
public:
    MountedIdentity identity{1, {1}, true};
    bool held{}, inhibited{};
    unsigned claims{}, releases{}, recoveries{};
    std::uint64_t epoch{};
    std::uint64_t publication_epoch() const noexcept override { return inhibited ? 0 : epoch; }
    bool claim() noexcept override {
        if (held || inhibited) return false;
        held = true;
        ++claims;
        return true;
    }
    bool observe(MountedIdentity& out) noexcept override {
        if (!held || inhibited) return false;
        out = identity;
        return true;
    }
    std::string root;
    bool permits_path(const char* path) const noexcept override {
        if (!path || root.empty()) return false;
        const std::string_view v(path);
        return v.size() > root.size() && v.substr(0, root.size()) == root &&
               v[root.size()] == '/' &&
               v.substr(root.size() + 1).find('/') == std::string_view::npos;
    }
    enum class Surprise { none, create, resize, remove };
    Surprise surprise{Surprise::none};
    unsigned authorizations{}, finished{};
    bool authorize_replace(const char* path) noexcept override {
        if (!held || inhibited || !permits_path(path)) return false;
        ++authorizations;
        if (surprise == Surprise::create || surprise == Surprise::resize) {
            // Inject a violation of the cooperating-owner contract after scan.
            std::ofstream changed(path, std::ios::binary | std::ios::trunc);
            changed << "unexpected bytes";
        } else if (surprise == Surprise::remove)
            ::unlink(path);
        return true;
    }
    bool finish_replace() noexcept override {
        ++finished;
        return held && !inhibited;
    }
    bool missing(const char* path) noexcept override {
        struct stat st {};
        return held && !inhibited && ::stat(path, &st) < 0 && errno == ENOENT;
    }
    bool relinquish() noexcept override {
        held = false;
        ++releases;
        return true;
    }
    void recovery_required() noexcept override {
        inhibited = true;
        ++recoveries;
    }
};
static std::vector<char> bytes(const std::filesystem::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
static bool scenario(Fault mode, bool workspace) {
    char dir[] = "/tmp/meshable-vfs-fault-XXXXXX";
    CHECK(::mkdtemp(dir));
    struct Cleanup {
        const char* p;
        ~Cleanup() {
            std::error_code e;
            std::filesystem::remove_all(p, e);
        }
    } cleanup{dir};
    Owner owner;
    owner.root = dir;
    SessionAccess session(owner, owner.identity);
    VfsSdSlots prefs(session, 1, dir);
    VfsWorkspaceSlots slots(session, 1, dir);
    SdSettings settings(prefs);
    SdWorkspace journal(slots);
    SettingsBlob result{};
    Workspace live{};
    CHECK(settings.read(result) == StorageRead::missing);
    CHECK(journal.load(live) == StorageRead::missing);
    meshable::pager_app::PreferencesState p{};
    CHECK(settings.write(meshable::pager_app::encode_settings(p)));
    CHECK(journal.save(live));
    const auto pref_path = std::filesystem::path(dir) / "meshable-prefs-a.bin";
    const auto ws_path = std::filesystem::path(dir) / "meshable-workspace-a.bin";
    const auto old_prefs = bytes(pref_path), old_ws = bytes(ws_path);
    CHECK(old_prefs.size() == Record{}.size() && old_ws.size() == WorkspaceRecord{}.size());
    p.mute = true;
    live.set_recording(true);
    result.fill(0x57);
    const auto sentinel = result;
    wrote = false;
    write_fd = -1;
    after_write_reads = hits = 0;
    fault = mode;
    if (mode == Fault::short_read) {
        if (workspace) {
            CHECK(journal.load(live) == StorageRead::unavailable && live.recording());
        } else {
            CHECK(settings.read(result) == StorageRead::unavailable && result == sentinel);
        }
    } else if (workspace) {
        CHECK(!journal.save(live) && live.recording());
    } else {
        CHECK(!settings.write(meshable::pager_app::encode_settings(p)));
    }
    CHECK(hits == 1 && fault == Fault::none && owner.inhibited && owner.recoveries == 1);
    const auto claims = owner.claims;
    CHECK(settings.read(result) == StorageRead::unavailable && result == sentinel);
    CHECK(journal.load(live) == StorageRead::unavailable && live.recording());
    CHECK(!prefs.begin() && !slots.begin() && owner.claims == claims && owner.releases == claims &&
          owner.recoveries == 1);
    CHECK(bytes(pref_path) == old_prefs && bytes(ws_path) == old_ws);
    return true;
}
static bool replacement_surprise(Owner::Surprise surprise, bool workspace) {
    char dir[] = "/tmp/meshable-vfs-window-XXXXXX";
    CHECK(::mkdtemp(dir));
    struct Cleanup {
        const char* p;
        ~Cleanup() {
            std::error_code e;
            std::filesystem::remove_all(p, e);
        }
    } cleanup{dir};
    Owner owner;
    owner.root = dir;
    SessionAccess session(owner, owner.identity);
    VfsSdSlots ps(session, 1, dir);
    VfsWorkspaceSlots ws(session, 1, dir);
    SdSettings prefs(ps);
    SdWorkspace disk(ws);
    SettingsBlob blob{};
    Workspace live;
    CHECK(prefs.read(blob) == StorageRead::missing && disk.load(live) == StorageRead::missing);
    CHECK(owner.authorizations == 0 && owner.finished == 0);
    meshable::pager_app::PreferencesState p{};
    auto save = [&] {
        return workspace ? disk.save(live) : prefs.write(meshable::pager_app::encode_settings(p));
    };
    auto name = [&](char slot) {
        return std::filesystem::path(dir) /
               (std::string(workspace ? "meshable-workspace-" : "meshable-prefs-") + slot + ".bin");
    };
    CHECK(save());
    p.volume = 40;
    live.set_recording(true);
    if (surprise != Owner::Surprise::create) {
        CHECK(save());
        p.volume = 80;
        live.set_recording(false);
    }
    const auto target = name(surprise == Owner::Surprise::create ? 'b' : 'a');
    const auto other = name(surprise == Owner::Surprise::create ? 'a' : 'b');
    const auto old = bytes(other);
    const auto auth = owner.authorizations, finished = owner.finished;
    owner.surprise = surprise;
    wrote = false;
    write_fd = -1;
    CHECK(!save() && !wrote && owner.inhibited && owner.recoveries == 1);
    CHECK(owner.authorizations == auth + 1 && owner.finished == finished && bytes(other) == old);
    if (surprise == Owner::Surprise::remove)
        CHECK(!std::filesystem::exists(target));
    else {
        const std::string expected = "unexpected bytes";
        CHECK(bytes(target) == std::vector<char>(expected.begin(), expected.end()));
    }
    CHECK(!ps.begin() && !ws.begin());
    return true;
}
// Once an idle native guard binds custody, direct journal clients must
// still honor it between executor calls. The legacy unbound POSIX test
// paths above deliberately do not claim continuous ownership.
static bool bound_session_fault(bool during_claim) {
    Owner owner;
    owner.epoch = 9;
    SessionAccess access(owner, owner.identity);
    CHECK(access.guard_idle_publication() && owner.claims == 0);
    if (during_claim) CHECK(access.acquire(1));
    ++owner.epoch;
    if (during_claim) {
        CHECK(!access.release(1) && owner.releases == 1);
    } else
        CHECK(!access.acquire(1) && owner.claims == 0);
    CHECK(owner.inhibited && owner.recoveries == 1 && !access.guard_idle_publication());
    owner.epoch = 9;
    CHECK(!access.acquire(1) && owner.recoveries == 1);
    return true;
}
int main() {
    for (bool during_claim : {false, true})
        if (!bound_session_fault(during_claim)) return EXIT_FAILURE;
    for (auto f : {Fault::short_read, Fault::short_write, Fault::sync, Fault::close_after_write,
                   Fault::readback})
        for (bool workspace : {false, true})
            if (!scenario(f, workspace)) return EXIT_FAILURE;
    for (bool workspace : {false, true})
        if (!scenario(Fault::final_scan, workspace)) return EXIT_FAILURE;
    for (auto surprise :
         {Owner::Surprise::create, Owner::Surprise::resize, Owner::Surprise::remove})
        for (bool workspace : {false, true})
            if (!replacement_surprise(surprise, workspace)) return EXIT_FAILURE;
    std::cout << "18 VFS fault scenarios and two bound-session custody cases passed: actual host "
                 "calls, injected reported faults, sibling inhibition and old slots preserved\n";
    return meshable_test::summary("vfs_faults");
}
