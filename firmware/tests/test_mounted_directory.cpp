#include "../../simulator/mounted_state.hpp"
#include <cstdlib>
#include <fstream>
#include <iostream>
#include "check.hpp"
using namespace meshable::pager_storage;
using meshable::simulator::MountedDirectory;
namespace fs = std::filesystem;
int main() {
    char tmp[] = "/tmp/meshable-mounted-XXXXXX";
    CHECK(::mkdtemp(tmp));
    const fs::path base(tmp), root = base / "state", old = base / "old";
    struct Cleanup {
        fs::path p;
        ~Cleanup() {
            std::error_code ec;
            fs::remove_all(p, ec);
        }
    } cleanup{base};
    CHECK(fs::create_directory(root));
    {
        MountedDirectory owner(root);
        CHECK(owner.ready());
        MountedDirectory contender(root);
        CHECK(!contender.ready());
        SessionAccess access(owner, owner.identity());
        VfsSdSlots prefs(access, 1, owner.path());
        VfsWorkspaceSlots slots(access, 1, owner.path());
        SdSettings settings(prefs);
        SdWorkspace journal(slots);
        SettingsBlob read{};
        Workspace live;
        const auto outside = base / "unowned";
        CHECK(fs::create_directory(outside));
        {
            std::ofstream f(outside / "meshable-prefs-a.bin");
            f << "sentinel";
        }
        VfsSdSlots wrong(access, 1, outside.c_str());
        VfsWorkspaceSlots wrong_ws(access, 1, outside.c_str());
        CHECK(!wrong.begin() && !wrong_ws.begin() &&
              fs::file_size(outside / "meshable-prefs-a.bin") == 8 && owner.ready());
        CHECK(settings.read(read) == StorageRead::missing);
        CHECK(journal.load(live) == StorageRead::missing);
        auto state = meshable::pager_app::PreferencesState{};
        state.mute = true;
        CHECK(settings.write(meshable::pager_app::encode_settings(state)));
        CHECK(live.put_contact(dualmesh::Network::meshcore, "peer", "label"));
        CHECK(journal.save(live));
        CHECK(fs::exists(root / "meshable-prefs-a.bin") &&
              fs::exists(root / "meshable-workspace-a.bin"));
        // Replace the pathname, not the inode under our held directory lock.
        fs::rename(root, old);
        CHECK(fs::create_directory(root));
        read.fill(9);
        const auto sentinel = read;
        CHECK(settings.read(read) == StorageRead::unavailable && read == sentinel);
        CHECK(!owner.ready() && !journal.save(live));
        CHECK(fs::is_empty(root));
        CHECK(fs::exists(old / "meshable-prefs-a.bin") &&
              fs::exists(old / "meshable-workspace-a.bin"));
        fs::remove(root);
        fs::rename(old, root);
        CHECK(!owner.poll() && !settings.write(meshable::pager_app::encode_settings(state)));
    }
    {
        MountedDirectory owner(root);
        CHECK(owner.ready());
        SessionAccess access(owner, owner.identity());
        VfsSdSlots prefs(access, 1, owner.path());
        VfsWorkspaceSlots slots(access, 1, owner.path());
        SdSettings settings(prefs);
        SdWorkspace journal(slots);
        SettingsBlob read{};
        Workspace live;
        CHECK(settings.read(read) == StorageRead::ok);
        CHECK(journal.load(live) == StorageRead::ok && live.contact_size() == 1);
        // Unsafe alias on either store inhibits both, and the target is unchanged.
        const auto external = base / "outside";
        std::ofstream(external) << "sentinel";
        fs::create_hard_link(external, root / "meshable-workspace-b.bin");
        CHECK(!owner.poll() && !settings.write(read) && !journal.save(live));
        CHECK(fs::file_size(external) == 8);
        fs::remove(root / "meshable-workspace-b.bin");
        CHECK(!owner.poll());
    }
    {
        MountedDirectory owner(root);
        CHECK(owner.ready());
        SessionAccess access(owner, owner.identity());
        VfsSdSlots prefs(access, 1, owner.path());
        SdSettings settings(prefs);
        SettingsBlob read{};
        fs::create_symlink(base / "outside", root / "meshable-prefs-b.bin");
        CHECK(settings.read(read) == StorageRead::unavailable && !owner.ready());
        CHECK(fs::file_size(base / "outside") == 8);
        fs::remove(root / "meshable-prefs-b.bin");
    }
    std::cout << "Mounted directory: exclusive lifetime, verified restart, directory replacement, "
                 "hardlink/symlink rejection, sibling inhibition passed\n";
    return meshable_test::summary("mounted_directory");
}
