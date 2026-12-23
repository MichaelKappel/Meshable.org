#include "sealed_workspace.hpp"
#include "mounted_state.hpp"
#include "posix_checkpoint.hpp"
#include <sys/wait.h>
#include <sys/stat.h>
#include <unistd.h>
#include "storage/storage_worker.hpp"
#include "app/runtime.hpp"
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iomanip>
#include <string>
#include <string_view>
#include "check.hpp"
#ifdef MESHABLE_TEST_MBEDTLS
#include "idf_record_entropy.hpp"
#include "idf_vault_custody.hpp"
#include "idf_sealed_probe.hpp"
#ifdef MESHABLE_TEST_REAL_MBEDTLS
#include "mbedtls/version.h"
static_assert(MBEDTLS_VERSION_MAJOR == 3 && MBEDTLS_VERSION_MINOR >= 6,
              "Mbed TLS 3.6+ required; review new major versions");
#else
#include "faults.hpp"
#endif
#endif
using namespace meshable;
using namespace pager_storage;
using namespace pager_app;
using namespace simulator::sealed_workspace;
using simulator::MountedDirectory;
namespace fs = std::filesystem;
using DiskSlots = VfsJournalSlots<SealedSlots, SealedRecord, JournalKind::sealed_workspace>;
// These are deliberately public test inputs, not provisioning material.
static const Key key{1, 2, 3};
static const VaultId id{4, 5, 6};
#ifdef MESHABLE_TEST_MBEDTLS
class TestEntropy final : public native_crypto::Entropy {
public:
    bool fill(std::uint8_t* out, std::size_t n) const noexcept override {
        return openssl_provider().random(out, n);
    }
};
class LeaseSource final : public native_crypto::RecordEntropySource {
public:
    bool qualified{true}, read_ok{true}, release_ok{true};
    unsigned acquisitions{}, reads{}, releases{};
    std::uint8_t value{1};
    bool acquire_qualified() noexcept override {
        ++acquisitions;
        return qualified;
    }
    bool read(std::uint8_t* out, std::size_t n) noexcept override {
        ++reads;
        std::fill_n(out, n, value);
        return read_ok;
    }
    bool release_checked() noexcept override {
        ++releases;
        return release_ok;
    }
};
class KeySource final : public native_crypto::VaultDerivationSource {
public:
    bool enabled{true}, acquire_ok{true}, derive_ok{true}, release_ok{true}, zero{};
    unsigned acquisitions{}, derives{}, releases{};
    bool qualified(const VaultId& vault) const noexcept override { return enabled && vault == id; }
    bool acquire(const VaultId& vault) noexcept override {
        ++acquisitions;
        return qualified(vault) && acquire_ok;
    }
    bool derive_record(const VaultId&, const std::uint8_t* salt, const std::uint8_t* info,
                       std::size_t n, Key& out) noexcept override {
        ++derives;
        return zero ? (out.fill(0), true)
                    : openssl_provider().derive(key, salt, info, n, out) && derive_ok;
    }
    bool release_checked() noexcept override {
        ++releases;
        return release_ok;
    }
};
static const Provider& tested_provider() noexcept {
    static TestEntropy entropy;
    static native_crypto::MbedTls provider(&entropy);
    return provider;
}
#else
static const Provider& tested_provider() noexcept {
    return openssl_provider();
}
#endif
static SealedRecord bytes(const fs::path& path) {
    SealedRecord r{};
    std::ifstream f(path, std::ios::binary);
    f.read(reinterpret_cast<char*>(r.data()), r.size());
    if (!f || f.peek() != EOF) std::abort();
    return r;
}
static void write(const fs::path& path, const SealedRecord& r) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(r.data()), r.size());
    if (!f) std::abort();
}
// Test-only retained witness; survives journal reconstruction in this process,
// not a trusted persistent implementation or a production key store.
class Witness final : public CheckpointOwner {
public:
    Checkpoint value{};
    bool available{true}, reject{}, uncertain{}, lie{};
    unsigned advances{}, reads{};
    bool read(const VaultId& vault, Checkpoint& out) noexcept override {
        ++reads;
        if (!available || vault != id) return false;
        out = value;
        return true;
    }
    bool advance(const VaultId& vault, const Checkpoint& expected,
                 const Checkpoint& next) noexcept override {
        ++advances;
        if (!available || vault != id || reject || value != expected ||
            expected.generation == UINT32_MAX || next.generation != expected.generation + 1)
            return false;
        if (!lie) value = next;
        return !uncertain;
    }
};
class Radio final : public dualmesh::IProtocol {
public:
    explicit Radio(dualmesh::Network n) : n_(n) {}
    dualmesh::Network network() const noexcept override { return n_; }
    bool start() noexcept override { return true; }
    bool stop() noexcept override { return true; }
    dualmesh::Error submit(const dualmesh::Message&) noexcept override {
        return dualmesh::Error::none;
    }
    dualmesh::ServiceState service(dualmesh::DecodedMessage&) noexcept override {
        return dualmesh::ServiceState::idle;
    }

private:
    dualmesh::Network n_;
};
class Power final : public pager_power::RegisterIo, public pager_gauge::WordReader {
public:
    bool read(std::uint8_t, std::uint8_t&) noexcept override { return false; }
    bool write(std::uint8_t, std::uint8_t) noexcept override { return false; }
    bool read(std::uint8_t, std::uint8_t&, std::uint8_t&) noexcept override { return false; }
};
// Public synthetic cross-API oracle only; no user-supplied keys or paths.
template <class Bytes>
static void hex(const Bytes& r) {
    for (auto b : r)
        std::cout << std::hex << std::setw(2) << std::setfill('0') << unsigned(b);
    std::cout << '\n';
}
template <class Bytes>
static bool unhex(std::string_view s, Bytes& r) {
    if (s.size() != 2 * r.size()) return false;
    auto digit = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        return -1;
    };
    for (std::size_t i = 0; i < r.size(); ++i) {
        const auto a = digit(s[2 * i]), b = digit(s[2 * i + 1]);
        if (a < 0 || b < 0) return false;
        r[i] = static_cast<std::uint8_t>(16 * a + b);
    }
    return true;
}
static int oracle(std::string_view mode) {
    Cipher cipher(key, id, tested_provider());
    Workspace sample;
    WorkspaceRecord p{}, out{};
    SealedRecord r{};
    CHECK(sample.put_contact(dualmesh::Network::meshcore, "oracle-peer", "synthetic-label"));
    if (mode == "--oracle") {
        for (unsigned slot = 0; slot < 2; ++slot) {
            Digest hash{};
            CHECK(encode_workspace(sample, slot + 1, p) && cipher.seal(slot, p, r) &&
                  cipher.fingerprint(r, hash));
            hex(p);
            hex(r);
            hex(hash);
        }
        return EXIT_SUCCESS;
    }
    if (mode == "--check-oracle") {
        for (unsigned slot = 0; slot < 2; ++slot) {
            std::string line;
            CHECK(std::getline(std::cin, line) && unhex(line, r) &&
                  encode_workspace(sample, slot + 1, p) && cipher.open(slot, r, out) && p == out);
        }
        return EXIT_SUCCESS;
    }
    return EXIT_FAILURE;
}
// A separately invoked process reopens both the persistent checkpoint and
// the media, using only the public fixture key. No inherited journal state.
static int reopen(const char* checkpoint, const char* media, bool expected) {
    PosixCheckpoint witness(checkpoint, id);
    CHECK(witness.ready());
    Cipher cipher(key, id, tested_provider());
    MountedDirectory owner(media, MountedDirectory::Domain::sealed_workspace);
    SessionAccess access(owner, owner.identity());
    DiskSlots raw(access, 1, owner.path());
    Slots slots(raw, cipher, Slots::Provision::open_existing, witness);
    SdWorkspace journal(slots);
    Workspace live;
    CHECK(live.put_contact(dualmesh::Network::meshcore, "sentinel", "keep"));
    const auto status = journal.load(live);
    if (expected) {
        CHECK(status == StorageRead::ok && live.contact_size() == 1 &&
              live.contact(0)->peer.view() == "persistent-peer");
    } else {
        CHECK(status == StorageRead::unavailable && live.contact_size() == 1 &&
              live.contact(0)->peer.view() == "sentinel" && !journal.save(live));
    }
    return EXIT_SUCCESS;
}
static bool child(const char* executable, const char* mode, const char* checkpoint,
                  const char* media) {
    const pid_t p = fork();
    if (p < 0) return false;
    if (p == 0) {
        execl(executable, executable, mode, checkpoint, media, static_cast<char*>(nullptr));
        _exit(127);
    }
    int status{};
    return waitpid(p, &status, 0) == p && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}
int main(int argc, char** argv) {
    if (argc == 4) {
        const std::string_view mode = argv[1];
        if (mode == "--reopen" || mode == "--deny")
            return reopen(argv[2], argv[3], mode == "--reopen");
        if (mode == "--locked") {
            PosixCheckpoint witness(argv[2], id);
            return witness.ready() ? EXIT_FAILURE : EXIT_SUCCESS;
        }
        return EXIT_FAILURE;
    }
    const bool checkpoint_oracle = argc == 2 && std::string_view(argv[1]) == "--checkpoint-oracle";
    if (argc == 2 && !checkpoint_oracle) return oracle(argv[1]);
    if (argc != 1 && !checkpoint_oracle) return EXIT_FAILURE;
    using dualmesh::Network;
    using Provision = Slots::Provision;
    char tmp[] = "/tmp/meshable-sealed-XXXXXX";
    CHECK(::mkdtemp(tmp));
    const fs::path root(tmp);
    struct Cleanup {
        fs::path p;
        ~Cleanup() {
            std::error_code e;
            fs::remove_all(p, e);
        }
    } cleanup{root};
    const auto a = root / MountedDirectory::sealed_leaves[0],
               b = root / MountedDirectory::sealed_leaves[1];
    Cipher cipher(key, id, tested_provider()), wrong(Key{9}, id, tested_provider()),
        other(key, VaultId{9}, tested_provider()), empty(Key{}, id, tested_provider());
    Workspace sample;
    CHECK(sample.put_contact(Network::meshcore, "synthetic-peer", "synthetic-private-label"));
    CHECK(sample.save_draft(Network::meshtastic, "synthetic-peer", "synthetic-body"));
    WorkspaceRecord plain{}, out{};
    CHECK(encode_workspace(sample, 1, plain));
    SealedRecord r{}, r2{};
    CHECK(cipher.ready() && !empty.ready() && cipher.seal(0, plain, r) &&
          cipher.seal(0, plain, r2) && r != r2 && cipher.open(0, r, out) && out == plain);
    CHECK(!cipher.seal(1, plain, r2) && !empty.seal(0, plain, r2));
    const auto sentinel = out;
    CHECK(!wrong.open(0, r, out) && !other.open(0, r, out) && !cipher.open(1, r, out) &&
          out == sentinel);
    // Exhaustive one-bit mutations across metadata, salt, nonce, ciphertext and tag.
    for (std::size_t i = 0; i < r.size(); ++i) {
        auto damaged = r;
        damaged[i] ^= 1;
        CHECK(!cipher.open(0, damaged, out) && out == sentinel);
    }
    // Retirement is permanent for this cipher instance, after serialized drain.
    {
        Cipher retired(key, id, tested_provider());
        retired.retire();
        const auto before = r2;
        CHECK(!retired.ready() && !retired.seal(0, plain, r2) && r2 == before &&
              !retired.open(0, r, out) && out == sentinel);
    }
#ifdef MESHABLE_TEST_MBEDTLS
    CHECK(native_crypto::public_vector_probe());
    {
        KeySource source;
        native_crypto::ScopedVaultKey owner(source, id);
        Cipher scoped(owner, id, tested_provider());
        const auto before = out;
        CHECK(scoped.ready() && scoped.open(0, r, out) && out == plain && source.releases == 1);
        source.acquire_ok = false;
        CHECK(!scoped.open(0, r, out) && out == before && source.derives == 1 &&
              source.releases == 1);
        source.acquire_ok = true;
        source.enabled = false;
        CHECK(!scoped.ready() && !scoped.open(0, r, out) && out == before);
        source.enabled = true;
        owner.retire();
        CHECK(!scoped.ready());
    }
    for (unsigned mode = 0; mode < 3; ++mode) {
        KeySource source;
        native_crypto::ScopedVaultKey owner(source, id);
        Cipher scoped(owner, id, tested_provider());
        source.derive_ok = mode != 0;
        source.release_ok = mode != 1;
        source.zero = mode == 2;
        const auto before = r2;
        CHECK(!scoped.seal(0, plain, r2) && r2 == before && !scoped.ready() &&
              source.releases == 1);
        CHECK(!scoped.seal(0, plain, r2) && source.acquisitions == 1);
    }
    {
        Witness backend;
        native_crypto::CheckedCheckpoint guard(backend, id);
        Checkpoint empty{}, one{1, {Digest{1}, Digest{}}}, two{2, {Digest{1}, Digest{2}}},
            observed{};
        CHECK(!guard.advance(id, empty, one) && guard.read(id, observed) && observed == empty);
        CHECK(!guard.advance(id, empty, two) && guard.advance(id, empty, one) &&
              guard.advance(id, one, two));
        backend.value = one;
        observed = two;
        CHECK(!guard.read(id, observed) && observed == two && guard.retired());
        backend.value = two;
        CHECK(!guard.read(id, observed));
    }
    {
        Witness backend;
        native_crypto::CheckedCheckpoint guard(backend, id);
        Checkpoint empty{}, one{1, {Digest{1}, Digest{}}}, observed{};
        CHECK(guard.read(id, observed));
        backend.lie = true;
        CHECK(!guard.advance(id, empty, one) && guard.retired());
    }
    // Real journal uses the scoped native provider and session checkpoint guard.
    {
        KeySource source;
        native_crypto::ScopedVaultKey keys(source, id);
        Cipher scoped(keys, id, tested_provider());
        Witness backend;
        native_crypto::CheckedCheckpoint guard(backend, id);
        MountedDirectory owner(root, MountedDirectory::Domain::sealed_workspace);
        SessionAccess access(owner, owner.identity());
        DiskSlots raw(access, 1, owner.path());
        Slots slots(raw, scoped, Provision::create_new, guard);
        SdWorkspace journal(slots);
        Workspace live;
        CHECK(journal.load(live) == StorageRead::missing && journal.save(sample) &&
              backend.value.generation == 1);
        CHECK(journal.load(live) == StorageRead::ok && live.contact_size() == 1);
        backend.value = {};
        CHECK(journal.load(live) == StorageRead::unavailable && guard.retired() &&
              !journal.save(sample));
    }
    fs::remove(a);
    fs::remove(b);
    // Qualified source lease, scratch-only publication and failure retirement.
    {
        LeaseSource source;
        native_crypto::RecordEntropy entropy(source);
        native_crypto::MbedTls provider(&entropy);
        Cipher guarded(key, id, provider);
        auto before = r2;
        source.qualified = false;
        CHECK(!guarded.seal(0, plain, r2) && r2 == before && source.reads == 0 &&
              source.releases == 0);
        source.qualified = true;
        CHECK(guarded.seal(0, plain, r2) && source.releases == 1 && guarded.open(0, r2, out) &&
              out == plain);
        before = r2;
        CHECK(!guarded.seal(0, plain, r2) && r2 == before && entropy.retired() &&
              source.releases == 2);
        source.value = 2;
        CHECK(!guarded.seal(0, plain, r2) && r2 == before && source.reads == 2);
    }
    for (unsigned mode = 0; mode < 3; ++mode) {
        LeaseSource source;
        native_crypto::RecordEntropy entropy(source);
        source.read_ok = mode != 0;
        source.release_ok = mode != 1;
        if (mode == 2) source.value = 0;
        std::array<std::uint8_t, 44> data{};
        data.fill(0xA5);
        const auto before = data;
        CHECK(!entropy.fill(data.data(), data.size()) && data == before && entropy.retired() &&
              source.releases == 1);
        CHECK(!entropy.fill(data.data(), data.size()) && source.reads == 1);
    }
    {
        LeaseSource source;
        native_crypto::RecordEntropy entropy(source);
        std::array<std::uint8_t, 44> data{};
        CHECK(!entropy.fill(nullptr, 44) && !entropy.fill(data.data(), 43) &&
              source.acquisitions == 0);
        CHECK(entropy.fill(data.data(), 44));
        source.value = 2;
        CHECK(entropy.fill(data.data(), 44) && source.releases == 2);
        entropy.retire();
        CHECK(!entropy.fill(data.data(), 44) && source.acquisitions == 2);
    }

#ifndef MESHABLE_TEST_REAL_MBEDTLS
    CHECK(crypto_stub::contexts == 0);
    // Failures can modify provider scratch; caller buffers must remain unchanged.
    for (auto fault : {crypto_stub::Fault::md, crypto_stub::Fault::hkdf, crypto_stub::Fault::setkey,
                       crypto_stub::Fault::encrypt}) {
        const auto before = r2;
        crypto_stub::fault = fault;
        CHECK(!cipher.seal(0, plain, r2) && r2 == before && crypto_stub::contexts == 0);
    }
    for (auto fault : {crypto_stub::Fault::md, crypto_stub::Fault::hkdf, crypto_stub::Fault::setkey,
                       crypto_stub::Fault::decrypt}) {
        crypto_stub::fault = fault;
        CHECK(!cipher.open(0, r, out) && out == sentinel && crypto_stub::contexts == 0);
    }
    crypto_stub::fault = crypto_stub::Fault::none;
#endif
    {
        native_crypto::MbedTls no_entropy;
        Cipher detached(key, id, no_entropy);
        const auto before = r2;
        CHECK(!detached.seal(0, plain, r2) && r2 == before && detached.open(0, r, out) &&
              out == plain);
    }
#endif
    const std::string label = "synthetic-private-label";
    CHECK(std::search(r.begin(), r.end(), label.begin(), label.end()) == r.end());
    {
        MountedDirectory owner(root, MountedDirectory::Domain::sealed_workspace);
        CHECK(owner.ready());
        SessionAccess access(owner, owner.identity());
        DiskSlots raw(access, 1, owner.path());
        Slots slots(raw, cipher, Provision::open_existing);
        SdWorkspace journal(slots);
        Workspace live;
        CHECK(journal.load(live) == StorageRead::unavailable && !journal.save(sample) &&
              fs::is_empty(root));
    }
    SealedRecord first{}, second{};
    {
        MountedDirectory owner(root, MountedDirectory::Domain::sealed_workspace);
        CHECK(owner.ready());
        SessionAccess access(owner, owner.identity());
        DiskSlots raw(access, 1, owner.path());
        Slots slots(raw, cipher, Provision::create_new);
        SdWorkspace journal(slots);
        Workspace live;
        // Actual controller -> authorized storage worker -> VFS -> checked publication.
        Radio mt(Network::meshtastic), mc(Network::meshcore);
        dualmesh::MessagingService messages(mt, mc);
        dualmesh::Inbox inbox;
        Power power;
        pager_monitor::Monitor monitor(power, power);
        Shell shell(messages, inbox, monitor, &live);
        Controller c(shell);
        StorageWorker worker(nullptr, &journal, nullptr, nullptr, &access);
        CHECK(journal.load(live) == StorageRead::missing);
        c.workspace_loaded(StorageRead::missing);
        auto save = [&]() {
            return c.request_workspace_save() && worker.capture(c) && worker.dispatch(c) &&
                   worker.publish(c)->verified;
        };
        CHECK(live.put_contact(Network::meshcore, "synthetic-peer", "synthetic-private-label") &&
              save());
        first = bytes(a);
        CHECK(!fs::exists(b) && !c.workspace_changes_pending());
        CHECK(live.save_draft(Network::meshtastic, "synthetic-peer", "synthetic-body") && save());
        second = bytes(b);
        CHECK(bytes(a) == first && !c.workspace_changes_pending());
        CHECK(journal.save(live) && bytes(a) == first &&
              bytes(b) == second);  // no-op does not reseal
        CHECK(cipher.open(1, second, out) && workspace_word(out, 8) == 2);
        CHECK(std::search(second.begin(), second.end(), label.begin(), label.end()) ==
              second.end());
        // A distinct, valid envelope for the identical plaintext is not the exact baseline.
        CHECK(cipher.seal(1, out, r2) && r2 != second);
        write(b, r2);
        CHECK(journal.revalidate() == BaselineCheck::changed && !journal.save(live) &&
              bytes(b) == r2);
        Workspace tentative;
        CHECK(journal.read_candidate(tentative) == StorageRead::ok);
        journal.finish_candidate(false);
        CHECK(journal.revalidate() == BaselineCheck::changed && !journal.save(live));
        // Explicit accepted reload may establish the new baseline, never implicit write.
        CHECK(journal.load(tentative) == StorageRead::ok &&
              journal.revalidate() == BaselineCheck::matched);
        CHECK(journal.save(tentative) && bytes(b) == r2);
        write(b, second);
        // No legacy journal paths admitted even with an active encrypted owner.
        VfsWorkspaceSlots legacy(access, 1, owner.path());
        CHECK(!legacy.begin());
    }
    {
        MountedDirectory legacy(root);
        CHECK(legacy.ready() && !legacy.poll());
    }
    auto load_status = [&](const Cipher& c, Provision provision) {
        MountedDirectory owner(root, MountedDirectory::Domain::sealed_workspace);
        SessionAccess access(owner, owner.identity());
        DiskSlots raw(access, 1, owner.path());
        Slots slots(raw, c, provision);
        SdWorkspace journal(slots);
        Workspace live;
        if (!live.put_contact(Network::meshcore, "sentinel", "keep")) std::abort();
        const auto status = journal.load(live);
        if (status != StorageRead::ok &&
            (live.contact_size() != 1 || live.contact(0)->peer.view() != "sentinel" ||
             journal.save(sample)))
            std::abort();
        return status;
    };
    CHECK(load_status(cipher, Provision::open_existing) == StorageRead::ok);
    CHECK(load_status(wrong, Provision::open_existing) == StorageRead::unavailable &&
          load_status(other, Provision::open_existing) == StorageRead::unavailable);
    CHECK(load_status(cipher, Provision::create_new) == StorageRead::unavailable &&
          bytes(a) == first && bytes(b) == second);
    auto damaged = second;
    damaged.back() ^= 1;
    write(b, damaged);
    CHECK(load_status(cipher, Provision::open_existing) == StorageRead::unavailable);
    write(b, second);
    write(a, second);
    write(b, first);
    CHECK(load_status(cipher, Provision::open_existing) == StorageRead::unavailable);
    write(a, first);
    write(b, second);
    CHECK(encode_workspace(sample, 5, plain) && cipher.seal(0, plain, r));
    write(a, r);
    CHECK(load_status(cipher, Provision::open_existing) == StorageRead::unavailable);
    write(a, first);
    fs::remove(a);
    CHECK(load_status(cipher, Provision::open_existing) == StorageRead::unavailable);
    write(a, first);
    // A complete old authenticated snapshot can still be replayed after restart.
    // A single generation-1 record is indistinguishable from a genuine first save.
    fs::remove(b);
    CHECK(load_status(cipher, Provision::open_existing) == StorageRead::ok);
    write(b, second);
    {
        std::ofstream mixed(root / "meshable-workspace-a.bin");
        mixed << "legacy";
    }
    CHECK(load_status(cipher, Provision::open_existing) == StorageRead::unavailable);
    fs::remove(root / "meshable-workspace-a.bin");
    fs::remove(a);
    fs::remove(b);
    CHECK(load_status(cipher, Provision::open_existing) == StorageRead::unavailable &&
          fs::is_empty(root));
    // A retired cipher cannot acquire the journal even with a still-mounted owner.
    {
        MountedDirectory owner(root, MountedDirectory::Domain::sealed_workspace);
        SessionAccess access(owner, owner.identity());
        DiskSlots raw(access, 1, owner.path());
        Cipher retired(key, id, tested_provider());
        Slots slots(raw, retired, Provision::create_new);
        SdWorkspace journal(slots);
        Workspace live;
        CHECK(journal.load(live) == StorageRead::missing);
        retired.retire();
        CHECK(!journal.save(sample) && fs::is_empty(root));
    }
    // External per-vault witness is opt-in and never falls back when unavailable.
    Witness witness;
    SealedRecord anchored_a{}, anchored_b{};
    Checkpoint generation_one{}, generation_two{};
    {
        MountedDirectory owner(root, MountedDirectory::Domain::sealed_workspace);
        SessionAccess access(owner, owner.identity());
        DiskSlots raw(access, 1, owner.path());
        Slots slots(raw, cipher, Provision::create_new, witness);
        SdWorkspace journal(slots);
        Workspace live;
        Radio mt(Network::meshtastic), mc(Network::meshcore);
        dualmesh::MessagingService messages(mt, mc);
        dualmesh::Inbox inbox;
        Power power;
        pager_monitor::Monitor monitor(power, power);
        Shell shell(messages, inbox, monitor, &live);
        Controller c(shell);
        StorageWorker worker(nullptr, &journal, nullptr, nullptr, &access);
        CHECK(journal.load(live) == StorageRead::missing);
        c.workspace_loaded(StorageRead::missing);
        auto save = [&]() {
            return c.request_workspace_save() && worker.capture(c) && worker.dispatch(c) &&
                   worker.publish(c)->verified;
        };
        CHECK(live.put_contact(Network::meshcore, "anchor-peer", "first") && save());
        anchored_a = bytes(a);
        generation_one = witness.value;
        CHECK(generation_one.generation == 1 && witness.advances == 1 && journal.save(live) &&
              witness.advances == 1);
        CHECK(live.save_draft(Network::meshcore, "anchor-peer", "second") && save());
        anchored_b = bytes(b);
        generation_two = witness.value;
        Digest digest{};
        CHECK(cipher.fingerprint(anchored_a, digest) && digest == generation_two.slots[0]);
        CHECK(cipher.fingerprint(anchored_b, digest) && digest == generation_two.slots[1] &&
              generation_two.generation == 2 && witness.advances == 2);
        CHECK(journal.save(live) && witness.advances == 2);
    }
    auto anchored_load = [&](const Cipher& selected, Provision provision) {
        MountedDirectory owner(root, MountedDirectory::Domain::sealed_workspace);
        SessionAccess access(owner, owner.identity());
        DiskSlots raw(access, 1, owner.path());
        Slots slots(raw, selected, provision, witness);
        SdWorkspace journal(slots);
        Workspace live;
        if (!live.put_contact(Network::meshcore, "sentinel", "keep")) std::abort();
        auto status = journal.load(live);
        if (status != StorageRead::ok && status != StorageRead::missing &&
            (live.contact_size() != 1 || live.contact(0)->peer.view() != "sentinel" ||
             journal.save(sample)))
            std::abort();
        return status;
    };
    CHECK(anchored_load(cipher, Provision::open_existing) == StorageRead::ok);
    CHECK(anchored_load(other, Provision::open_existing) == StorageRead::unavailable);
    fs::remove(b);
    CHECK(anchored_load(cipher, Provision::open_existing) == StorageRead::unavailable);
    write(b, anchored_b);
    witness.value = generation_one;
    CHECK(anchored_load(cipher, Provision::open_existing) == StorageRead::unavailable);
    witness.value = generation_two;
    CHECK(cipher.open(1, anchored_b, out) && cipher.seal(1, out, r2) && r2 != anchored_b);
    write(b, r2);
    CHECK(anchored_load(cipher, Provision::open_existing) == StorageRead::unavailable);
    write(b, anchored_b);
    witness.available = false;
    CHECK(anchored_load(cipher, Provision::open_existing) == StorageRead::unavailable);
    witness.available = true;
#ifdef MESHABLE_TEST_MBEDTLS
#ifndef MESHABLE_TEST_REAL_MBEDTLS
    crypto_stub::fault = crypto_stub::Fault::hash;
    CHECK(anchored_load(cipher, Provision::open_existing) == StorageRead::unavailable);
    crypto_stub::fault = crypto_stub::Fault::none;
#endif
#endif
    // Failure windows: card write may finish, but no successful save is
    // published without durable checkpoint advance and exact readback.
    for (unsigned scenario = 0; scenario < 3; ++scenario) {
        write(a, anchored_a);
        write(b, anchored_b);
        witness.value = generation_two;
        witness.reject = scenario == 0;
        witness.uncertain = scenario == 1;
        witness.lie = scenario == 2;
        {
            MountedDirectory owner(root, MountedDirectory::Domain::sealed_workspace);
            SessionAccess access(owner, owner.identity());
            DiskSlots raw(access, 1, owner.path());
            Slots slots(raw, cipher, Provision::open_existing, witness);
            SdWorkspace journal(slots);
            Workspace live;
            CHECK(journal.load(live) == StorageRead::ok &&
                  live.save_draft(Network::meshcore, "anchor-peer", "third"));
            CHECK(!journal.save(live) && bytes(a) != anchored_a && bytes(b) == anchored_b);
            CHECK(!journal.save(live) && journal.revalidate() == BaselineCheck::no_baseline);
        }
        witness.reject = witness.uncertain = witness.lie = false;
        CHECK(anchored_load(cipher, Provision::open_existing) ==
              (scenario == 1 ? StorageRead::ok : StorageRead::unavailable));
        // A committed-but-unacknowledged advance may be opened only by a fresh
        // explicitly reviewed session; never retry the retired journal.
    }
    witness.value = generation_two;
    fs::remove(a);
    fs::remove(b);
    CHECK(anchored_load(cipher, Provision::create_new) == StorageRead::unavailable &&
          fs::is_empty(root));
    // Actual persistent host owner, separate directory and process lifetime.
    char cpdir[] = "/tmp/meshable-checkpoint-XXXXXX";
    CHECK(::mkdtemp(cpdir));
    Cleanup cpcleanup{cpdir};
    const fs::path cp = fs::path(cpdir) / "checkpoint.bin",
                   pending = fs::path(cpdir) / "checkpoint.pending";
    SealedRecord persisted_a{}, persisted_b{};
    Checkpoint persisted{};
    {
        PosixCheckpoint external(cpdir, id);
        CHECK(external.ready());
        Checkpoint unchanged{99, {}};
        CHECK(!external.read(id, unchanged) && unchanged.generation == 99);
        CHECK(external.provision_empty() && !external.provision_empty());
        CHECK(child(argv[0], "--locked", cpdir, tmp));
        MountedDirectory owner(root, MountedDirectory::Domain::sealed_workspace);
        SessionAccess access(owner, owner.identity());
        DiskSlots raw(access, 1, owner.path());
        Slots slots(raw, cipher, Provision::create_new, external);
        SdWorkspace journal(slots);
        Workspace live;
        Radio mt(Network::meshtastic), mc(Network::meshcore);
        dualmesh::MessagingService messages(mt, mc);
        dualmesh::Inbox inbox;
        Power power;
        pager_monitor::Monitor monitor(power, power);
        Shell shell(messages, inbox, monitor, &live);
        Controller c(shell);
        StorageWorker worker(nullptr, &journal, nullptr, nullptr, &access);
        CHECK(journal.load(live) == StorageRead::missing);
        c.workspace_loaded(StorageRead::missing);
        auto save = [&]() {
            return c.request_workspace_save() && worker.capture(c) && worker.dispatch(c) &&
                   worker.publish(c)->verified;
        };
        CHECK(live.put_contact(Network::meshcore, "persistent-peer", "first") && save());
        persisted_a = bytes(a);
        CHECK(live.save_draft(Network::meshcore, "persistent-peer", "second") && save());
        persisted_b = bytes(b);
        CHECK(external.read(id, persisted) && persisted.generation == 2 && journal.save(live));
        auto invalid = persisted;
        invalid.generation = 3;
        invalid.slots[1][0] ^= 1;
        CHECK(!external.advance(id, persisted, invalid));
        Checkpoint actual{};
        CHECK(external.read(id, actual) && actual == persisted);
    }
    CHECK(fs::file_size(cp) == 124 && !fs::exists(pending));
    CHECK(child(argv[0], "--reopen", cpdir, tmp));
    fs::remove(b);
    CHECK(child(argv[0], "--deny", cpdir, tmp));
    write(b, persisted_b);
    CHECK(child(argv[0], "--reopen", cpdir, tmp) && bytes(a) == persisted_a &&
          bytes(b) == persisted_b);
    {
        PosixCheckpoint wrong_vault(cpdir, VaultId{8});
        Checkpoint unchanged{99, {}};
        CHECK(wrong_vault.ready() && !wrong_vault.read(VaultId{8}, unchanged) &&
              unchanged.generation == 99 && !wrong_vault.provision_empty());
    }
    // Corrupt/truncate/replace the trusted checkpoint: fail closed, no reset.
    std::array<char, 124> checkpoint_bytes{};
    {
        std::ifstream f(cp, std::ios::binary);
        f.read(checkpoint_bytes.data(), checkpoint_bytes.size());
        CHECK(f && f.peek() == EOF);
    }
    auto restore_checkpoint = [&]() {
        std::ofstream f(cp, std::ios::binary | std::ios::trunc);
        f.write(checkpoint_bytes.data(), checkpoint_bytes.size());
        return bool(f);
    };
    {
        std::ofstream f(cp, std::ios::binary | std::ios::trunc);
        f << "bad";
    }
    CHECK(child(argv[0], "--deny", cpdir, tmp) && restore_checkpoint());
    {
        std::fstream f(cp, std::ios::binary | std::ios::in | std::ios::out);
        f.seekp(30);
        f.put(static_cast<char>(checkpoint_bytes[30] ^ 1));
        CHECK(f);
    }
    CHECK(child(argv[0], "--deny", cpdir, tmp) && restore_checkpoint());
    fs::rename(cp, pending);
    {
        PosixCheckpoint orphan(cpdir, id);
        CHECK(!orphan.ready());
    }
    fs::rename(pending, cp);
    CHECK(chmod(cp.c_str(), 0644) == 0 && child(argv[0], "--deny", cpdir, tmp) &&
          chmod(cp.c_str(), 0600) == 0);
    fs::rename(cp, fs::path(cpdir) / "saved");
    fs::create_symlink("saved", cp);
    CHECK(child(argv[0], "--deny", cpdir, tmp));
    fs::remove(cp);
    fs::rename(fs::path(cpdir) / "saved", cp);
    CHECK(child(argv[0], "--reopen", cpdir, tmp));
    {
        PosixCheckpoint external(cpdir, id);
        CHECK(external.ready());
        const auto renamed = fs::path(std::string(cpdir) + "-moved");
        fs::rename(cpdir, renamed);
        CHECK(!external.ready());
        Checkpoint unchanged{99, {}};
        CHECK(!external.read(id, unchanged) && unchanged.generation == 99);
        fs::rename(renamed, cpdir);
        CHECK(!external.ready());
    }
    std::cout << "Persistent host checkpoint: checked worker saves, exclusive process lock, fresh "
                 "exec recovery, stale media and malformed witness denial passed\n";
    std::cout << "Anchored workspace: exact pair, restart rollback, forward mismatch, "
                 "failed/uncertain advance and readback passed\n";
    std::cout << "Sealed workspace: authenticated envelope mutations, exact physical baseline, "
                 "real VFS worker, restart and fail-closed domains passed\n";
    if (checkpoint_oracle) {
        std::array<std::uint8_t, 124> record{};
        std::ifstream f(cp, std::ios::binary);
        f.read(reinterpret_cast<char*>(record.data()), record.size());
        CHECK(f && f.peek() == EOF);
        hex(record);
        hex(persisted_a);
        hex(persisted_b);
    }
    // --checkpoint-oracle output ends with three hex lines that
    // tools/check_checkpoint_oracle.py reads: no summary line after them.
    return checkpoint_oracle ? meshable_test::status() : meshable_test::summary("sealed_workspace");
}
