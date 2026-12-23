#pragma once
#include "storage/sealed_workspace.hpp"
#include "mbedtls/gcm.h"
#include "mbedtls/hkdf.h"
#include "mbedtls/sha256.h"
#include "mbedtls/platform_util.h"
namespace meshable::native_crypto {
using namespace pager_storage::sealed_workspace;
// External, serialized entropy owner. No esp_fill_random fallback: a true
// entropy source or reviewed seeded DRBG must be proven separately.
class Entropy {
public:
    virtual ~Entropy() = default;
    virtual bool fill(std::uint8_t*, std::size_t) const noexcept = 0;
};
class MbedTls final : public Provider {
public:
    explicit MbedTls(const Entropy* entropy = nullptr) noexcept : entropy_(entropy) {}
    bool random(std::uint8_t* out, std::size_t n) const noexcept override {
        return entropy_ && entropy_->fill(out, n);
    }
    bool fingerprint(const SealedRecord& r, Digest& out) const noexcept override {
        return mbedtls_sha256(r.data(), r.size(), out.data(), 0) == 0;
    }
    void wipe(void* p, std::size_t n) const noexcept override { mbedtls_platform_zeroize(p, n); }
    bool derive(const Key& master, const std::uint8_t* salt, const std::uint8_t* info,
                std::size_t len, Key& derived) const noexcept override {
        const auto* md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
        return md && mbedtls_hkdf(md, salt, 32, master.data(), master.size(), info, len,
                                  derived.data(), derived.size()) == 0;
    }
    bool encrypt(const Key& key, const pager_storage::WorkspaceRecord& plain,
                 SealedRecord& r) const noexcept override {
        Gcm ctx;
        return mbedtls_gcm_setkey(&ctx.value, MBEDTLS_CIPHER_ID_AES, key.data(), 256) == 0 &&
               mbedtls_gcm_crypt_and_tag(&ctx.value, MBEDTLS_GCM_ENCRYPT, plain.size(),
                                         r.data() + 64, 12, r.data(), header_size, plain.data(),
                                         r.data() + header_size, tag_size,
                                         r.data() + header_size + plain.size()) == 0;
    }
    bool decrypt(const Key& key, const SealedRecord& r,
                 pager_storage::WorkspaceRecord& plain) const noexcept override {
        Gcm ctx;
        return mbedtls_gcm_setkey(&ctx.value, MBEDTLS_CIPHER_ID_AES, key.data(), 256) == 0 &&
               mbedtls_gcm_auth_decrypt(&ctx.value, plain.size(), r.data() + 64, 12, r.data(),
                                        header_size, r.data() + header_size + plain.size(),
                                        tag_size, r.data() + header_size, plain.data()) == 0;
    }

private:
    struct Gcm {
        mbedtls_gcm_context value;
        Gcm() { mbedtls_gcm_init(&value); }
        ~Gcm() { mbedtls_gcm_free(&value); }
        Gcm(const Gcm&) = delete;
        Gcm& operator=(const Gcm&) = delete;
    };
    const Entropy* const entropy_;
};
}  // namespace meshable::native_crypto
