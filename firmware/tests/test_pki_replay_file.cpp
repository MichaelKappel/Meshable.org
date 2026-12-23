#include "pki_replay_file.hpp"
#include "mt_pki_vectors.hpp"
#include <cstdlib>
#include <fstream>
#include <iostream>
#include "check.hpp"
using namespace meshable::simulator;
using namespace meshable::simulator::pki;
using namespace dualmesh;
namespace fs = std::filesystem;
wire::Frame fixture(const char* hex) {
    wire::Frame f{};
    CHECK(wire::decode_hex(Network::meshtastic, hex, f) == wire::Status::ok);
    return f;
}
void rejected(Receiver& rx, const wire::Frame& f, Status expected) {
    Result out{};
    CHECK(out.text.text.assign("sentinel"));
    const auto count = rx.accepted();
    CHECK(rx.accept(f, out) == expected);
    CHECK(rx.accepted() == count && out.text.text.view() == "sentinel");
}
class FailingStore final : public ReplayStore {
public:
    StoreState load(ReplayState&) noexcept override { return StoreState::ready; }
    bool initialize() noexcept override { return false; }
    bool append(const ReplayState&, std::uint32_t) noexcept override {
        ++writes;
        return false;
    }
    unsigned writes{};
};
int main() {
    char tmp[] = "/tmp/meshable-replay-XXXXXX";
    CHECK(::mkdtemp(tmp));
    const fs::path base(tmp), root = base / "state", other = base / "other", full = base / "full",
                              leaf = MountedDirectory::replay_leaf;
    struct Cleanup {
        fs::path p;
        ~Cleanup() {
            std::error_code ec;
            fs::remove_all(p, ec);
        }
    } cleanup{base};
    CHECK(fs::create_directory(root) && fs::create_directory(full));
    const auto msg = fixture(pki_vectors::message), routing = fixture(pki_vectors::routing);
    Result out{};
    {
        FailingStore store;
        Receiver rx(&store);
        auto bad = msg;
        bad.bytes[20] ^= 1;
        rejected(rx, bad, Status::authentication_failed);
        CHECK(store.writes == 0);
        rejected(rx, msg, Status::storage_blocked);
        CHECK(store.writes == 1);
        rejected(rx, routing, Status::storage_blocked);
        CHECK(store.writes == 1 && !rx.initialize());
    }
    {
        MountedDirectory owner(root);
        meshable::pager_storage::SessionAccess session(owner, owner.identity());
        ReplayFile file(owner, session);
        Receiver rx(&file);
        rejected(rx, msg, Status::storage_blocked);
        CHECK(!fs::exists(root / leaf));
        CHECK(rx.initialize());
        CHECK(!rx.initialize());
        CHECK(fs::file_size(root / leaf) == 8);
        auto bad = msg;
        bad.bytes[20] ^= 1;
        rejected(rx, bad, Status::authentication_failed);
        CHECK(fs::file_size(root / leaf) == 8);
        CHECK(rx.accept(msg, out) == Status::text && fs::file_size(root / leaf) == 44);
        rejected(rx, fixture(pki_vectors::same_id), Status::replay);
        CHECK(rx.accept(routing, out) == Status::routing && fs::file_size(root / leaf) == 80);
        CHECK(rx.accepted() == 2);
        ReplayState stale{};
        CHECK(!file.append(stale, 123));
        CHECK(fs::file_size(root / leaf) == 80);
    }
    {
        MountedDirectory owner(root);
        meshable::pager_storage::SessionAccess session(owner, owner.identity());
        ReplayFile file(owner, session);
        Receiver rx(&file);
        CHECK(rx.accepted() == 2 && !rx.initialize());
        rejected(rx, msg, Status::replay);
        rejected(rx, routing, Status::replay);
        fs::rename(root, other);
        CHECK(fs::create_directory(root));
        rejected(rx, fixture(pki_vectors::max_ui), Status::storage_blocked);
        CHECK(fs::is_empty(root) && fs::file_size(other / leaf) == 80);
        fs::remove(root);
        fs::rename(other, root);
        rejected(rx, fixture(pki_vectors::max_ui), Status::storage_blocked);
    }
    {
        std::ofstream f(root / leaf, std::ios::app | std::ios::binary);
        f.put('x');
    }
    {
        MountedDirectory owner(root);
        meshable::pager_storage::SessionAccess session(owner, owner.identity());
        ReplayFile file(owner, session);
        Receiver rx(&file);
        rejected(rx, msg, Status::storage_blocked);
        CHECK(!rx.initialize() && fs::file_size(root / leaf) == 81);
    }
    fs::resize_file(root / leaf, 80);
    {
        std::fstream f(root / leaf, std::ios::in | std::ios::out | std::ios::binary);
        f.seekp(12);
        f.put('x');
    }
    {
        MountedDirectory owner(root);
        meshable::pager_storage::SessionAccess session(owner, owner.identity());
        ReplayFile file(owner, session);
        Receiver rx(&file);
        rejected(rx, msg, Status::storage_blocked);
        CHECK(!rx.initialize());
    }
    {
        MountedDirectory owner(full);
        meshable::pager_storage::SessionAccess session(owner, owner.identity());
        ReplayFile file(owner, session);
        Receiver rx(&file);
        CHECK(rx.initialize());
        for (std::size_t i = 0; i < replay_capacity; ++i)
            CHECK(rx.accept(fixture(pki_vectors::capacity[i]), out) == Status::text);
        CHECK(fs::file_size(full / leaf) == 8 + 64 * 36);
        rejected(rx, fixture(pki_vectors::capacity[64]), Status::exhausted);
    }
    {
        MountedDirectory owner(full);
        meshable::pager_storage::SessionAccess session(owner, owner.identity());
        ReplayFile file(owner, session);
        Receiver rx(&file);
        CHECK(rx.accepted() == 64);
        rejected(rx, fixture(pki_vectors::capacity[0]), Status::replay);
        rejected(rx, fixture(pki_vectors::capacity[64]), Status::exhausted);
    }
    std::cout << "Persistent public fixture replay: explicit init, commit failure, readback, "
                 "restart, corruption, media replacement and exhaustion passed\n";
    return meshable_test::summary("pki_replay_file");
}
