#include "fixture_vault_file.hpp"
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <csignal>
#include <sys/resource.h>
#include "check.hpp"
using namespace meshable;
using namespace meshable::simulator;
using namespace meshable::simulator::vault;
namespace fs = std::filesystem;
Record bytes(const fs::path& p) {
    Record r{};
    std::ifstream f(p, std::ios::binary);
    CHECK(f.read(reinterpret_cast<char*>(r.data()), r.size()));
    CHECK(f.peek() == EOF);
    return r;
}
void write(const fs::path& p, const Record& r) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    CHECK(f.write(reinterpret_cast<const char*>(r.data()), r.size()));
}
int main() {
    const Decoded d{7, {123, 456}, {1, 2, 3, 4}};
    Record r{}, r2{};
    CHECK(seal(d, fixture_phrase, r) && seal(d, fixture_phrase, r2) && r != r2);
    Decoded got{};
    CHECK(vault::open(r, fixture_phrase, got) && got.generation == 7 && got.profile == d.profile);
    CHECK(!vault::open(r, "WRONG PUBLIC FIXTURE", got) && got.generation == 7 &&
          got.profile == d.profile);
    CHECK(!seal({0, {1, 1}}, fixture_phrase, r2) && !seal({1, {0, 1}}, fixture_phrase, r2));
    for (auto offset : {0, 8, 16, 31, 32, 47, 48, 59, 60, 91, 123, 124, 139}) {
        auto bad = r;
        bad[offset] ^= 1;
        CHECK(!vault::open(bad, fixture_phrase, got) && got.generation == 7 &&
              got.profile == d.profile);
    }
    char tmp[] = "/tmp/meshable-vault-XXXXXX";
    CHECK(::mkdtemp(tmp));
    const fs::path base(tmp), root = base / "state", moved = base / "moved";
    struct Cleanup {
        fs::path p;
        ~Cleanup() {
            std::error_code ec;
            fs::remove_all(p, ec);
        }
    } cleanup{base};
    CHECK(fs::create_directory(root));
    const auto a = root / MountedDirectory::vault_leaves[0],
               b = root / MountedDirectory::vault_leaves[1];
    Record old_a{}, old_b{};
    {
        MountedDirectory owner(root);
        CHECK(owner.ready());
        pager_storage::SessionAccess session(owner, owner.identity());
        File f(owner, session);
        CHECK(!f.unlock(fixture_phrase) && !f.blocked() && !fs::exists(a));
        CHECK(!f.edit({2, 2}) && !f.save());
        CHECK(f.initialize() && !f.initialize() && !f.unlocked() && !fs::exists(b));
        old_a = bytes(a);
        CHECK(!f.unlock("wrong") && f.unlock(fixture_phrase) && f.generation() == 1 && !f.dirty());
        CHECK(!f.edit({0, 1}));
        CHECK(f.edit({9, 10}) && f.dirty() && f.save() && !f.dirty() && f.generation() == 2 &&
              bytes(a) == old_a);
        old_b = bytes(b);
        CHECK(f.save() && bytes(b) == old_b && f.generation() == 2);
        CHECK(f.edit({12, 13}));
        f.lock();
        CHECK(!f.unlocked() && !f.dirty());
        CHECK(f.unlock(fixture_phrase) && f.profile().mt == 9 && f.profile().mc == 10);
        CHECK(f.edit({20, 21}) && f.save() && f.generation() == 3 && bytes(b) == old_b);
        old_a = bytes(a);
        MountedDirectory competitor(root);
        CHECK(!competitor.ready());
    }
    {
        MountedDirectory owner(root);
        pager_storage::SessionAccess session(owner, owner.identity());
        File f(owner, session);
        CHECK(f.unlock(fixture_phrase) && f.generation() == 3 && f.profile().mt == 20);
        CHECK(f.edit({30, 31}));
        // Exact observation rejects a different, valid record, even if the generation is unchanged.
        Record changed{};
        CHECK(vault::open(old_a, fixture_phrase, got) &&
              seal({3, {22, 23}, got.id}, fixture_phrase, changed));
        write(a, changed);
        CHECK(!f.save() && f.blocked() && !f.unlocked() && bytes(a) == changed &&
              bytes(b) == old_b);
        CHECK(!f.initialize() && !f.unlock(fixture_phrase));
    }
    write(a, old_a);
    {
        auto bad = old_b;
        bad[124] ^= 1;
        write(b, bad);
        MountedDirectory owner(root);
        pager_storage::SessionAccess session(owner, owner.identity());
        File f(owner, session);
        CHECK(!f.initialize() && !f.unlock(fixture_phrase) && f.blocked() && bytes(a) == old_a &&
              bytes(b) == bad);
    }
    write(b, old_b);
    {
        MountedDirectory owner(root);
        pager_storage::SessionAccess session(owner, owner.identity());
        File f(owner, session);
        CHECK(f.unlock(fixture_phrase) && f.edit({55, 56}));
        fs::rename(root, moved);
        CHECK(fs::create_directory(root));
        CHECK(!f.save() && f.blocked() && !f.unlocked() && fs::is_empty(root) &&
              bytes(moved / a.filename()) == old_a);
    }
    // Both valid but non-adjacent generations cannot be selected.
    write(a, old_a);
    Record future{};
    CHECK(vault::open(old_a, fixture_phrase, got) &&
          seal({8, {1, 2}, got.id}, fixture_phrase, future));
    write(b, future);
    {
        MountedDirectory owner(root);
        pager_storage::SessionAccess session(owner, owner.identity());
        File f(owner, session);
        CHECK(!f.unlock(fixture_phrase) && f.blocked());
    }
    // Adjacent but unrelated vault identifiers must not mix.
    CHECK(seal({2, {1, 2}, {9, 8, 7}}, fixture_phrase, future));
    write(b, future);
    {
        MountedDirectory owner(root);
        pager_storage::SessionAccess session(owner, owner.identity());
        File f(owner, session);
        CHECK(!f.unlock(fixture_phrase) && f.blocked());
    }
    // Torn record and missing slot are not repair/initialization authority.
    fs::remove(b);
    {
        std::ofstream f(b);
        f << "torn";
    }
    {
        MountedDirectory owner(root);
        pager_storage::SessionAccess session(owner, owner.identity());
        File f(owner, session);
        CHECK(!f.initialize() && !f.unlock(fixture_phrase) && f.blocked() && fs::file_size(b) == 4);
    }
    // Real host short-write fault: exclusive B creation dispatches before pwrite completes.
    const auto fault = base / "fault";
    CHECK(fs::create_directory(fault));
    {
        MountedDirectory owner(fault);
        pager_storage::SessionAccess session(owner, owner.identity());
        File f(owner, session);
        CHECK(f.initialize() && f.unlock(fixture_phrase) && f.edit({77, 88}));
        const auto before = bytes(fault / a.filename());
        struct rlimit original {};
        CHECK(::getrlimit(RLIMIT_FSIZE, &original) == 0);
        auto limited = original;
        limited.rlim_cur = 60;
        auto handler = std::signal(SIGXFSZ, SIG_IGN);
        CHECK(handler != SIG_ERR);
        CHECK(::setrlimit(RLIMIT_FSIZE, &limited) == 0);
        const bool saved = f.save();
        CHECK(::setrlimit(RLIMIT_FSIZE, &original) == 0);
        CHECK(std::signal(SIGXFSZ, handler) != SIG_ERR);
        CHECK(!saved && f.blocked() && !f.unlocked() && !owner.ready() &&
              bytes(fault / a.filename()) == before);
        CHECK(fs::file_size(fault / b.filename()) == 60 && !f.initialize() && !f.save());
    }
    {
        MountedDirectory owner(fault);
        pager_storage::SessionAccess session(owner, owner.identity());
        File f(owner, session);
        CHECK(!f.unlock(fixture_phrase) && f.blocked() &&
              fs::file_size(fault / b.filename()) == 60);
    }
    std::cout << "Public fixture vault codec, A/B, stale observation, authentication and ownership "
                 "passed\n";
    return meshable_test::summary("fixture_vault");
}
