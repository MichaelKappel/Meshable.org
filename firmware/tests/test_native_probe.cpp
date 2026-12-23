#include "../native-idf/main/native_probe.hpp"
#include "../native-idf/main/idf_clock.hpp"
#include "bus/pager_pins.hpp"
#include "storage/session_access.hpp"
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include "check.hpp"
using namespace meshable::pager_storage;
class MountedPort final : public MountedMediaPort {
public:
    MountedIdentity current{1, {1}, true};
    bool held{}, release_ok{true}, observation_ok{true}, allow_missing{true}, inhibited{};
    unsigned claims{}, releases{}, recoveries{};
    bool claim() noexcept override {
        if (held || inhibited) return false;
        held = true;
        ++claims;
        return true;
    }
    bool observe(MountedIdentity& out) noexcept override {
        if (!held || !observation_ok) return false;
        out = current;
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
    bool authorize_replace(const char* path) noexcept override {
        return held && !inhibited && permits_path(path);
    }
    bool finish_replace() noexcept override { return held && !inhibited; }
    bool missing(const char* path) noexcept override {
        struct stat info {};
        return held && allow_missing && ::stat(path, &info) < 0 && errno == ENOENT;
    }
    bool relinquish() noexcept override {
        held = false;
        ++releases;
        return release_ok;
    }
    void recovery_required() noexcept override {
        inhibited = true;
        ++recoveries;
    }
};
static std::int64_t clock_raw = 1000;
extern "C" std::int64_t esp_timer_get_time() {
    return clock_raw++;
}
int main() {
    MountedPort port;
    SessionAccess session(port, port.current);
    CHECK(!session.acquire(2) && session.acquire(1));
    port.current.cid[0] = 2;
    CHECK(!session.valid(1) && !session.release(1));
    port.current.cid[0] = 1;
    CHECK(!session.acquire(1) && port.claims == port.releases && port.recoveries == 1);
    MountedPort other;
    SessionAccess uncertain(other, other.current);
    CHECK(uncertain.acquire(1));
    other.release_ok = false;
    CHECK(!uncertain.release(1) && !uncertain.acquire(1) && other.recoveries == 1);
    MountedPort missing;
    SessionAccess absent(missing, missing.current);
    missing.observation_ok = false;
    CHECK(!absent.acquire(1) && !missing.held && missing.claims == missing.releases &&
          missing.recoveries == 1);
    MountedPort ff;
    ff.current.cid.fill(0xff);
    SessionAccess invalid(ff, ff.current);
    CHECK(!invalid.acquire(1) && ff.claims == 0);
    MountedPort delayed;
    SessionAccess publication(delayed, delayed.current);
    CHECK(publication.verify_idle() && delayed.claims == 1 && delayed.releases == 1);
    delayed.release_ok = false;
    CHECK(!publication.verify_idle() && delayed.recoveries == 1 && !publication.acquire(1));
    MountedPort denied;
    SessionAccess denied_check(denied, denied.current);
    denied.held = true;
    CHECK(!denied_check.verify_idle() && denied.recoveries == 1 && !denied_check.acquire(1));

    CHECK(meshable::native_probe::run_once());
    meshable::native_time::IdfClock clock;
    CHECK(meshable::native_probe::run_with_clock([&] { return clock.sample(); }));
    // An unavailable first sample is a failed diagnostic, not a fabricated 0.
    CHECK(!meshable::native_probe::run_with_clock(
        []() -> std::optional<std::uint64_t> { return {}; }));
    CHECK((meshable::pager_board::ExpanderBit{1, 4}.index() == 12));
    CHECK((!meshable::pager_board::ExpanderBit{2, 0}.valid()));
    char dir[] = "/tmp/meshable-vfs-XXXXXX";
    CHECK(::mkdtemp(dir));
    struct Cleanup {
        const char* p;
        ~Cleanup() {
            std::error_code e;
            std::filesystem::remove_all(p, e);
        }
    } cleanup{dir};
    MountedPort owner;
    owner.root = dir;
    SessionAccess mounted(owner, owner.current);
    VfsSdSlots slots(mounted, 1, dir);
    SdSettings journal(slots);
    SettingsBlob out{};
    VfsWorkspaceSlots ws(mounted, 1, dir);
    WorkspaceRecord w{};
    CHECK(ws.begin() && ws.read(0, w) == SlotState::missing && ws.end());
    CHECK(journal.read(out) == StorageRead::missing && owner.recoveries == 0);
    meshable::pager_app::PreferencesState state{};
    auto blob = meshable::pager_app::encode_settings(state);
    CHECK(journal.write(blob));
    CHECK(journal.read(out) == StorageRead::ok && out == blob);
    state.mute = true;
    auto next = meshable::pager_app::encode_settings(state);
    CHECK(journal.write(next));
    CHECK(journal.read(out) == StorageRead::ok && out == next);
    // A positively observed invalid slot is not uncertain I/O.
    auto corrupt = std::filesystem::path(dir) / "meshable-workspace-a.bin";
    CHECK(std::filesystem::create_directory(corrupt));
    CHECK(ws.begin() && ws.read(0, w) == SlotState::invalid && ws.end() && owner.recoveries == 0);
    // Failed open for write must poison the shared mounted session, not just ws.
    CHECK(ws.begin() && !ws.replace(0, w) && !ws.end() && owner.recoveries == 1);
    const auto claims = owner.claims;
    out.fill(0);
    const auto sentinel = out;
    CHECK(journal.read(out) == StorageRead::unavailable && out == sentinel &&
          owner.claims == claims);
    CHECK(!ws.begin() && owner.claims == owner.releases);
    VfsSdSlots another(mounted, 1, dir);
    CHECK(!another.begin());
    // A separately prepared synthetic owner exercises unverified missing.
    MountedPort second;
    second.root = dir;
    second.allow_missing = false;
    SessionAccess second_session(second, second.current);
    VfsWorkspaceSlots fresh(second_session, 1, dir);
    CHECK(fresh.begin());
    w.fill(0x37);
    auto untouched = w;
    CHECK(fresh.read(1, w) == SlotState::unavailable && w == untouched);
    CHECK(fresh.read(0, w) == SlotState::unavailable && !fresh.end() && second.recoveries == 1);
    CHECK(!fresh.begin());
    MountedPort third;
    third.root = dir;
    SessionAccess third_session(third, third.current);
    VfsSdSlots last(third_session, 1, dir);
    SdSettings last_journal(last);
    third.release_ok = false;
    CHECK(last_journal.read(out) == StorageRead::unavailable && out == sentinel);
    CHECK(third.recoveries == 1 && !last.begin());
    MountedPort abandoned;
    abandoned.root = dir;
    {
        SessionAccess active(abandoned, abandoned.current);
        {
            VfsSdSlots temp(active, 1, dir);
            CHECK(temp.begin());
        }
        CHECK(abandoned.recoveries == 1 && !active.valid(1));
    }
    CHECK(abandoned.recoveries == 1 && abandoned.held && abandoned.releases == 0);
    return meshable_test::summary("native_probe");
}
