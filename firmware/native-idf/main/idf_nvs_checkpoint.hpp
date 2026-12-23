#pragma once
#include "storage/checkpoint_record.hpp"
#include "mbedtls/sha256.h"
#include "nvs.h"
namespace meshable::native_crypto {
using namespace pager_storage::sealed_workspace;
// External board owner must establish exact-vault authorization, exclusive
// lifetime ownership, independently reviewed initialized/encrypted storage,
// and freshness for the stated threat model. This interface does not infer
// qualification from successful NVS calls. Latch is logical, never repair.
class NvsCheckpointAuthority {
public:
    virtual ~NvsCheckpointAuthority() = default;
    virtual bool qualified(const VaultId&) const noexcept = 0;
    virtual void latch_uncertain() noexcept = 0;
};
// Existing record only. Fixed single-vault candidate partition/namespace/key;
// the partition is NOT added or initialized here. No provisioning, erase,
// retry, reset, generic default NVS or fallback. Use under CheckedCheckpoint
// and an exclusive storage lifetime. NVS encryption/readback alone cannot
// protect against rollback of all internal flash or prove power-cut behavior.
class IdfNvsCheckpoint final : public CheckpointOwner {
public:
    IdfNvsCheckpoint() = default;
    IdfNvsCheckpoint(NvsCheckpointAuthority& authority, const VaultId& vault) noexcept
        : authority_(&authority), vault_(vault) {}
    IdfNvsCheckpoint(const IdfNvsCheckpoint&) = delete;
    IdfNvsCheckpoint& operator=(const IdfNvsCheckpoint&) = delete;
    bool read(const VaultId& id, Checkpoint& out) noexcept override {
        if (id != vault_ || !ready()) return false;
        Checkpoint c{};
        if (!read_existing(c) || !ready()) {
            fail();
            return false;
        }
        out = c;
        return true;
    }
    bool advance(const VaultId& id, const Checkpoint& expected,
                 const Checkpoint& next) noexcept override {
        if (id != vault_ || !ready() || !checkpoint_record::adjacent(expected, next)) return false;
        Record bytes{};
        Checkpoint old{};
        if (!checkpoint_record::encode(vault_, next, hash, bytes) || !read_existing(old) ||
            !ready()) {
            fail();
            return false;
        }
        if (old != expected) {
            fail();
            return false;
        }
        // A read-only open must first find the existing namespace and key;
        // the exclusive lifetime contract prevents their removal in between.
        Handle h;
        if (!h.open(NVS_READWRITE)) {
            fail();
            return false;
        }
        if (!read_handle(h.value, old) || old != expected || !ready()) {
            h.close();
            fail();
            return false;
        }
        // Set can alter flash even before commit; any uncertainty is latched.
        const bool ok = nvs_set_blob(h.value, key, bytes.data(), bytes.size()) == ESP_OK &&
                        ready() && nvs_commit(h.value) == ESP_OK && ready();
        h.close();
        if (!ok || !read_existing(old) || old != next || !ready()) {
            fail();
            return false;
        }
        return true;
    }
    bool retired() const noexcept { return retired_; }

private:
    using Record = checkpoint_record::Record;
    static constexpr char partition[] = "meshable_cp", space[] = "vault", key[] = "checkpoint";
    struct Handle {
        nvs_handle_t value{};
        bool opened{};
        bool open(nvs_open_mode_t mode) noexcept {
            opened = nvs_open_from_partition(partition, space, mode, &value) == ESP_OK;
            return opened;
        }
        void close() noexcept {
            if (opened) {
                nvs_close(value);
                opened = false;
            }
        }
        ~Handle() { close(); }
        Handle() = default;
        Handle(const Handle&) = delete;
        Handle& operator=(const Handle&) = delete;
    };
    static bool hash(const std::uint8_t* p, std::size_t n, Digest& d) noexcept {
        return mbedtls_sha256(p, n, d.data(), 0) == 0;
    }
    bool ready() noexcept {
        if (!authority_ || retired_ || !checkpoint_record::nonzero(vault_)) return false;
        if (!authority_->qualified(vault_)) {
            if (observed_) fail();
            return false;
        }
        observed_ = true;
        return true;
    }
    bool read_handle(nvs_handle_t h, Checkpoint& c) noexcept {
        Record r{};
        std::size_t size = r.size();
        return nvs_get_blob(h, key, r.data(), &size) == ESP_OK && size == r.size() &&
               checkpoint_record::decode(vault_, r, hash, c);
    }
    bool read_existing(Checkpoint& c) noexcept {
        if (!ready()) return false;
        Handle h;
        if (!h.open(NVS_READONLY)) return false;
        const bool ok = read_handle(h.value, c);
        h.close();
        return ok && ready();
    }
    void fail() noexcept {
        if (!retired_) {
            retired_ = true;
            if (authority_) authority_->latch_uncertain();
        }
    }
    NvsCheckpointAuthority* authority_{};
    const VaultId vault_{};
    bool observed_{}, retired_{};
};
}  // namespace meshable::native_crypto
