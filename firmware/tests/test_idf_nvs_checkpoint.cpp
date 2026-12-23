#include "idf_nvs_checkpoint.hpp"
#include "idf_vault_custody.hpp"
#include "mounted_state.hpp"
#include "sealed_workspace.hpp"
#include <filesystem>
#include <fstream>
#include <cstdlib>
#include <iostream>
#include "check.hpp"
using namespace meshable::native_crypto;
using CheckpointBytes = checkpoint_record::Record;
static const VaultId id{4, 5, 6};
static const Checkpoint zero{}, one{1, {Digest{1}, Digest{}}}, two{2, {Digest{1}, Digest{2}}};
static bool hash(const std::uint8_t* p, std::size_t n, Digest& d) noexcept {
    return mbedtls_sha256(p, n, d.data(), 0) == 0;
}
class Authority final : public NvsCheckpointAuthority {
public:
    bool permitted{true};
    unsigned faults{};
    bool qualified(const VaultId& v) const noexcept override { return permitted && v == id; }
    void latch_uncertain() noexcept override {
        ++faults;
        permitted = false;
    }
};
static Authority* revoked{};
static void revoke() {
    revoked->permitted = false;
}
int main() {
    auto& s = sdk_nvs_stub::state;
    CheckpointBytes r{};
    CHECK(checkpoint_record::encode(id, zero, hash, r));
    auto reset = [&]() {
        s = {};
        s.bytes = r;
    };
    reset();
    Checkpoint out = two;
    {
        IdfNvsCheckpoint detached;
        CHECK(!detached.read(id, out) && !detached.advance(id, zero, one) && s.opens == 0 &&
              out == two);
    }
    {
        Authority a;
        a.permitted = false;
        IdfNvsCheckpoint owner(a, id);
        CHECK(!owner.read(id, out) && s.opens == 0 && out == two);
    }
    {
        Authority a;
        IdfNvsCheckpoint owner(a, id);
        CheckedCheckpoint checked(owner, id);
        CHECK(!checked.read(VaultId{1}, out) && s.opens == 0);
        CHECK(checked.read(id, out) && out == zero && s.write_opens == 0);
        CHECK(!checked.advance(id, zero, two) && s.sets == 0);
        CHECK(checked.advance(id, zero, one) && s.sets == 1 && s.commits == 1 && !s.held);
        CHECK(checked.advance(id, one, two) && s.sets == 2 && s.commits == 2 &&
              s.opens == s.closes);
        CHECK(checked.read(id, out) && out == two && a.faults == 0);
    }
    // Reconstruct owner against retained fixture bytes, no implicit provisioning.
    {
        Authority a;
        IdfNvsCheckpoint owner(a, id);
        CHECK(owner.read(id, out) && out == two && s.sets == 2);
    }
    // Wrong vault and malformed records fail without mutating caller output.
    for (unsigned i = 0; i < r.size(); ++i) {
        reset();
        s.bytes[i] ^= 1;
        Authority a;
        IdfNvsCheckpoint owner(a, id);
        out = two;
        CHECK(!owner.read(id, out) && out == two && owner.retired() && a.faults == 1 &&
              s.write_opens == 0 && s.sets == 0 && !s.held);
    }
    for (unsigned mode = 0; mode < 5; ++mode) {
        reset();
        Authority a;
        IdfNvsCheckpoint owner(a, id);
        out = two;
        if (mode == 0)
            s.present = false;
        else if (mode == 1)
            s.space_exists = false;
        else if (mode == 2)
            s.length = 123;
        else if (mode == 3)
            s.open_fail = true;
        else
            s.read_fail = true;
        CHECK(!owner.read(id, out) && out == two && owner.retired() && s.write_opens == 0 &&
              s.sets == 0 && !s.held);
    }
    // No write if the existing record no longer equals the expected generation.
    {
        reset();
        Authority a;
        IdfNvsCheckpoint owner(a, id);
        CHECK(!owner.advance(id, one, two) && owner.retired() && s.write_opens == 0);
    }
    for (unsigned mode = 0; mode < 5; ++mode) {
        reset();
        Authority a;
        IdfNvsCheckpoint owner(a, id);
        if (mode == 0)
            s.set_fail = true;
        else if (mode == 1)
            s.commit_fail = true;
        else if (mode == 2)
            s.commit_lies = true;
        else if (mode == 3)
            s.corrupt_after_commit = true;
        else {
            revoked = &a;
            s.after_set = revoke;
        }
        CHECK(!owner.advance(id, zero, one) && owner.retired() && a.faults == 1 && s.sets == 1 &&
              !s.held && s.opens == s.closes);
        const auto opens = s.opens;
        CHECK(!owner.read(id, out) && !owner.advance(id, zero, one) && s.opens == opens);
    }
    // Readback and release of authority are separate from persistence.
    {
        reset();
        Authority a;
        IdfNvsCheckpoint owner(a, id);
        CHECK(owner.read(id, out));
        a.permitted = false;
        CHECK(!owner.read(id, out) && owner.retired() && a.faults == 1);
    }
    // Format parity and malformed-generation shape are independently checked.
    {
        CheckpointBytes b{};
        CHECK(checkpoint_record::encode(id, two, hash, b) && b[24] == 2 && b[28] == 1 &&
              b[60] == 2);
        CHECK(checkpoint_record::decode(id, b, hash, out) && out == two);
        const auto before = b;
        CHECK(!checkpoint_record::encode(id, Checkpoint{1, {Digest{}, Digest{2}}}, hash, b) &&
              b == before);
    }
    // Connected host-filesystem journal + actual native crypto adapter/API
    // double + NVS API double. The files are public synthetic test records.
    {
        namespace fs = std::filesystem;
        using meshable::simulator::MountedDirectory;
        using meshable::simulator::sealed_workspace::openssl_provider;
        using namespace meshable::pager_storage;
        using DiskSlots = VfsJournalSlots<SealedSlots, SealedRecord, JournalKind::sealed_workspace>;
        class EntropyFixture final : public Entropy {
        public:
            bool fill(std::uint8_t* p, std::size_t n) const noexcept override {
                return openssl_provider().random(p, n);
            }
        } entropy;
        MbedTls provider(&entropy);
        Cipher cipher(Key{1, 2, 3}, id, provider);
        char path[] = "/tmp/meshable-nvs-XXXXXX";
        CHECK(::mkdtemp(path));
        const fs::path media(path);
        struct Cleanup {
            fs::path p;
            ~Cleanup() {
                std::error_code e;
                fs::remove_all(p, e);
            }
        } cleanup{media};
        const auto second = media / MountedDirectory::sealed_leaves[1];
        reset();
        Workspace sample;
        CHECK(sample.put_contact(dualmesh::Network::meshcore, "first", "synthetic"));
        {
            Authority a;
            IdfNvsCheckpoint owner(a, id);
            CheckedCheckpoint guard(owner, id);
            MountedDirectory mount(media, MountedDirectory::Domain::sealed_workspace);
            CHECK(mount.ready());
            SessionAccess access(mount, mount.identity());
            DiskSlots raw(access, 1, mount.path());
            Slots slots(raw, cipher, Slots::Provision::create_new, guard);
            SdWorkspace journal(slots);
            Workspace live;
            CHECK(journal.load(live) == StorageRead::missing && journal.save(sample));
            CHECK(sample.put_contact(dualmesh::Network::meshcore, "second", "synthetic") &&
                  journal.save(sample));
            CHECK(owner.read(id, out) && out.generation == 2 && s.commits == 2);
        }
        const auto current = s.bytes;
        {
            Authority a;
            IdfNvsCheckpoint owner(a, id);
            CheckedCheckpoint guard(owner, id);
            MountedDirectory mount(media, MountedDirectory::Domain::sealed_workspace);
            SessionAccess access(mount, mount.identity());
            DiskSlots raw(access, 1, mount.path());
            Slots slots(raw, cipher, Slots::Provision::open_existing, guard);
            SdWorkspace journal(slots);
            Workspace live;
            CHECK(journal.load(live) == StorageRead::ok && live.contact_size() == 2);
        }
        const auto saved = media / "synthetic-backup";
        fs::rename(second, saved);
        {
            Authority a;
            IdfNvsCheckpoint owner(a, id);
            CheckedCheckpoint guard(owner, id);
            MountedDirectory mount(media, MountedDirectory::Domain::sealed_workspace);
            SessionAccess access(mount, mount.identity());
            DiskSlots raw(access, 1, mount.path());
            Slots slots(raw, cipher, Slots::Provision::open_existing, guard);
            SdWorkspace journal(slots);
            Workspace live;
            CHECK(live.put_contact(dualmesh::Network::meshcore, "sentinel", "keep"));
            CHECK(journal.load(live) == StorageRead::unavailable &&
                  live.contact(0)->peer.view() == "sentinel" && !journal.save(sample) &&
                  s.commits == 2);
        }
        fs::rename(saved, second);
        {
            Authority a;
            IdfNvsCheckpoint owner(a, id);
            CheckedCheckpoint guard(owner, id);
            MountedDirectory mount(media, MountedDirectory::Domain::sealed_workspace);
            SessionAccess access(mount, mount.identity());
            DiskSlots raw(access, 1, mount.path());
            Slots slots(raw, cipher, Slots::Provision::open_existing, guard);
            SdWorkspace journal(slots);
            Workspace live;
            CHECK(journal.load(live) == StorageRead::ok);
            s.commit_lies = true;
            CHECK(sample.put_contact(dualmesh::Network::meshcore, "third", "synthetic") &&
                  !journal.save(sample));
            CHECK(owner.retired() && guard.retired() && a.faults == 1 && s.bytes == current &&
                  !journal.save(sample));
        }
        // Media is ahead of retained witness: even a new fixture session must
        // not silently accept or repair that interrupted journal transaction.
        {
            Authority a;
            IdfNvsCheckpoint owner(a, id);
            CheckedCheckpoint guard(owner, id);
            MountedDirectory mount(media, MountedDirectory::Domain::sealed_workspace);
            SessionAccess access(mount, mount.identity());
            DiskSlots raw(access, 1, mount.path());
            Slots slots(raw, cipher, Slots::Provision::open_existing, guard);
            SdWorkspace journal(slots);
            Workspace live;
            CHECK(journal.load(live) == StorageRead::unavailable && !journal.save(sample) &&
                  s.commits == 3);
        }
    }
    return meshable_test::summary("idf_nvs_checkpoint");
}
