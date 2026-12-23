#include "idf_hmac_vault.hpp"
#include "idf_nvs_checkpoint.hpp"
#include "idf_qualified_entropy.hpp"
#include "mounted_state.hpp"
#include "faults.hpp"
#include <openssl/hmac.h>
#include <filesystem>
#include <cstdlib>
#include <iostream>
#include "check.hpp"
using namespace meshable::native_crypto;
static const VaultId id{4, 5, 6};
// Independent Python stdlib HMAC/HKDF oracle, public synthetic fixture only.
static const Digest commitment{0xd9, 0xcd, 0x3e, 0xa3, 0x77, 0x3b, 0x3c, 0x94, 0x90, 0x37, 0x2d,
                               0xfc, 0xfc, 0xde, 0xa0, 0x76, 0x89, 0xb5, 0xcf, 0x9d, 0x4a, 0xd3,
                               0x64, 0x2d, 0x64, 0x7a, 0x60, 0x0c, 0x05, 0xcd, 0xee, 0x02};
static const Key expected{0x1c, 0x95, 0xae, 0xd6, 0x27, 0xe1, 0x71, 0x0a, 0xdf, 0x55, 0xc2,
                          0xe2, 0xd7, 0x15, 0x3b, 0xf9, 0xa0, 0x5d, 0xff, 0x97, 0x4f, 0x1c,
                          0x36, 0x40, 0x63, 0x5c, 0x36, 0xdc, 0x1f, 0xe8, 0x49, 0x06};
class Authority final : public HmacVaultAuthority {
public:
    bool allowed{true}, held{}, deny_acquire{}, deny_release{};
    std::uint64_t epoch{1};
    unsigned faults{}, acquires{}, releases{};
    bool permitted(const VaultId& v, hmac_key_id_t slot, const Digest& d) const noexcept override {
        return allowed && v == id && slot == HMAC_KEY3 && d == commitment;
    }
    bool acquire(const VaultId& v, hmac_key_id_t slot, const Digest& d,
                 std::uint64_t& out) noexcept override {
        if (held || deny_acquire || !permitted(v, slot, d)) return false;
        held = true;
        out = epoch;
        ++acquires;
        return true;
    }
    bool qualified(std::uint64_t e) const noexcept override {
        return allowed && held && e == epoch;
    }
    bool release_checked(std::uint64_t e) noexcept override {
        ++releases;
        if (!qualified(e) || deny_release) return false;
        held = false;
        return true;
    }
    void latch_uncertain() noexcept override {
        ++faults;
        allowed = false;
    }
};
static Authority* changing{};
static bool wrong_key{}, sdk_fail{};
static esp_err_t calculate(hmac_key_id_t slot, const void* p, std::size_t n, std::uint8_t* out) {
    if (slot != HMAC_KEY3) return ESP_ERR_INVALID_STATE;
    Key key{};
    for (unsigned i = 0; i < key.size(); ++i)
        key[i] = static_cast<std::uint8_t>(i + 1);
    if (wrong_key) key[0] ^= 1;
    unsigned len = 0;
    const auto* result = HMAC(EVP_sha256(), key.data(), key.size(),
                              static_cast<const unsigned char*>(p), n, out, &len);
    if (changing) ++changing->epoch;
    return result && len == 32 && !sdk_fail ? ESP_OK : ESP_ERR_INVALID_STATE;
}
class CpAuthority final : public NvsCheckpointAuthority {
public:
    bool allowed{true};
    unsigned faults{};
    bool qualified(const VaultId& v) const noexcept override { return allowed && v == id; }
    void latch_uncertain() noexcept override {
        allowed = false;
        ++faults;
    }
};
class EntropyAuthority final : public IdfEntropyAuthority {
public:
    bool held{}, allowed{true};
    std::uint64_t epoch{1};
    bool acquire(std::uint64_t& e) noexcept override {
        if (held || !allowed) return false;
        held = true;
        e = epoch;
        return true;
    }
    bool qualified(std::uint64_t e) const noexcept override {
        return allowed && held && e == epoch;
    }
    bool release_checked(std::uint64_t e) noexcept override {
        if (!qualified(e)) return false;
        held = false;
        ++epoch;
        ++sdk_random_stub::byte;
        return true;
    }
    void latch_uncertain() noexcept override { allowed = false; }
};
static bool hash(const std::uint8_t* p, std::size_t n, Digest& d) noexcept {
    return mbedtls_sha256(p, n, d.data(), 0) == 0;
}
int main() {
    sdk_hmac_stub::calculate = calculate;
    constexpr char domain[] = "Meshable sealed workspace v1";
    constexpr std::size_t offset = sizeof(domain) - 1;
    std::array<std::uint8_t, offset + 32> info{};
    std::copy_n(domain, offset, info.begin());
    const std::array<std::uint8_t, 8> magic{'M', 'S', 'W', 'S', 'E', 'A', 'L', 1};
    std::copy(magic.begin(), magic.end(), info.begin() + offset);
    info[offset + 12] = 1;
    std::copy(id.begin(), id.end(), info.begin() + offset + 16);
    Key salt{};
    salt.fill(7);
    const Key sentinel{99};
    Key out = sentinel;
    {
        IdfHmacVault detached;
        CHECK(!detached.acquire(id) && sdk_hmac_stub::calls == 0);
    }
    {
        Authority a;
        IdfHmacVault source(a, id, HMAC_KEY3, commitment);
        ScopedVaultKey owner(source, id);
        CHECK(owner.derive(id, salt.data(), info.data(), info.size(), out) && out == expected &&
              a.acquires == 1 && a.releases == 1 && !a.held);
        const auto calls = sdk_hmac_stub::calls;
        out = sentinel;
        for (auto i : {std::size_t{0}, offset, offset + 8, offset + 9, offset + 10, offset + 11,
                       offset + 12, offset + 16}) {
            auto bad = info;
            bad[i] ^= 1;
            CHECK(!owner.derive(id, salt.data(), bad.data(), bad.size(), out) && out == sentinel);
        }
        CHECK(!owner.derive(VaultId{7}, salt.data(), info.data(), info.size(), out) &&
              sdk_hmac_stub::calls == calls);
        CHECK(!owner.derive(id, nullptr, info.data(), info.size(), out) &&
              !owner.derive(id, salt.data(), info.data(), info.size() - 1, out));
    }
    {
        Authority a;
        IdfHmacVault source(a, id, HMAC_KEY3, commitment);
        CHECK(source.acquire(id));
        CHECK(source.derive_record(id, salt.data(), info.data(), info.size(), out));
        out = sentinel;
        CHECK(!source.derive_record(id, salt.data(), info.data(), info.size(), out) &&
              out == sentinel && source.retired() && !source.release_checked() && a.faults == 1);
    }
    {
        Authority a;
        IdfHmacVault source(a, id, HMAC_KEY0, commitment);
        const auto calls = sdk_hmac_stub::calls;
        CHECK(!source.acquire(id) && sdk_hmac_stub::calls == calls);
    }
    for (unsigned mode = 0; mode < 8; ++mode) {
        Authority a;
        IdfHmacVault source(a, id, HMAC_KEY3, commitment);
        ScopedVaultKey owner(source, id);
        out = sentinel;
        if (mode == 0)
            wrong_key = true;
        else if (mode == 1)
            sdk_fail = true;
        else if (mode == 2)
            changing = &a;
        else if (mode == 3)
            a.deny_release = true;
        else if (mode == 4)
            crypto_stub::fault = crypto_stub::Fault::hkdf;
        else if (mode == 5)
            crypto_stub::fault = crypto_stub::Fault::hash;
        else if (mode == 6)
            a.epoch = 0;
        else
            a.deny_acquire = true;
        CHECK(!owner.derive(id, salt.data(), info.data(), info.size(), out) && out == sentinel);
        if (mode != 7) {
            CHECK(source.retired() && a.faults == 1 && !owner.ready(id));
            const auto calls = sdk_hmac_stub::calls;
            CHECK(!owner.derive(id, salt.data(), info.data(), info.size(), out) &&
                  sdk_hmac_stub::calls == calls);
        }
        wrong_key = sdk_fail = false;
        changing = nullptr;
        crypto_stub::fault = crypto_stub::Fault::none;
    }
    {
        Authority a;
        {
            IdfHmacVault source(a, id, HMAC_KEY3, commitment);
            CHECK(source.acquire(id));
        }
        CHECK(a.faults == 1);
    }
    // End-to-end: native adapters, existing sealed v1 journal and host fixture.
    {
        namespace fs = std::filesystem;
        using namespace meshable::pager_storage;
        using meshable::simulator::MountedDirectory;
        using DiskSlots = VfsJournalSlots<SealedSlots, SealedRecord, JournalKind::sealed_workspace>;
        char path[] = "/tmp/meshable-hmac-XXXXXX";
        CHECK(::mkdtemp(path));
        const fs::path media(path);
        struct Cleanup {
            fs::path p;
            ~Cleanup() {
                std::error_code e;
                fs::remove_all(p, e);
            }
        } cleanup{media};
        auto& nvs = sdk_nvs_stub::state;
        nvs = {};
        CHECK(checkpoint_record::encode(id, Checkpoint{}, hash, nvs.bytes));
        Workspace sample;
        CHECK(sample.put_contact(dualmesh::Network::meshcore, "first", "public fixture"));
        {
            Authority a;
            IdfHmacVault source(a, id, HMAC_KEY3, commitment);
            ScopedVaultKey keys(source, id);
            EntropyAuthority ea;
            IdfQualifiedEntropy random(ea);
            RecordEntropy entropy(random);
            MbedTls provider(&entropy);
            Cipher cipher(keys, id, provider);
            CpAuthority ca;
            IdfNvsCheckpoint cp(ca, id);
            CheckedCheckpoint guard(cp, id);
            MountedDirectory mount(media, MountedDirectory::Domain::sealed_workspace);
            CHECK(mount.ready());
            SessionAccess access(mount, mount.identity());
            DiskSlots raw(access, 1, mount.path());
            Slots slots(raw, cipher, Slots::Provision::create_new, guard);
            SdWorkspace journal(slots);
            Workspace live;
            CHECK(journal.load(live) == StorageRead::missing && journal.save(sample));
            CHECK(sample.put_contact(dualmesh::Network::meshcore, "second", "public fixture") &&
                  journal.save(sample));
            Checkpoint observed{};
            CHECK(cp.read(id, observed) && observed.generation == 2 && nvs.commits == 2 && !a.held);
        }
        for (bool wrong : {false, true}) {
            wrong_key = wrong;
            Authority a;
            IdfHmacVault source(a, id, HMAC_KEY3, commitment);
            ScopedVaultKey keys(source, id);
            MbedTls provider;
            Cipher cipher(keys, id, provider);
            CpAuthority ca;
            IdfNvsCheckpoint cp(ca, id);
            CheckedCheckpoint guard(cp, id);
            MountedDirectory mount(media, MountedDirectory::Domain::sealed_workspace);
            SessionAccess access(mount, mount.identity());
            DiskSlots raw(access, 1, mount.path());
            Slots slots(raw, cipher, Slots::Provision::open_existing, guard);
            SdWorkspace journal(slots);
            Workspace live;
            CHECK(live.put_contact(dualmesh::Network::meshcore, "sentinel", "keep"));
            if (wrong) {
                CHECK(journal.load(live) == StorageRead::unavailable &&
                      live.contact(0)->peer.view() == "sentinel" && !journal.save(sample) &&
                      source.retired());
            } else
                CHECK(journal.load(live) == StorageRead::ok && live.contact_size() == 2);
            CHECK(nvs.commits == 2);
        }
        wrong_key = false;
    }
    return meshable_test::summary("idf_hmac_vault");
}
