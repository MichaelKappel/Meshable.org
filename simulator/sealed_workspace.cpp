#include "sealed_workspace.hpp"
#include <algorithm>
#include <memory>
#include <climits>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/kdf.h>
#include <openssl/rand.h>
namespace meshable::simulator::sealed_workspace {
namespace {
using Kdf = std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)>;
using Ctx = std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)>;
class OpenSsl final : public Provider {
public:
    bool fingerprint(const SealedRecord& r, Digest& out) const noexcept override {
        unsigned n = 0;
        return EVP_Digest(r.data(), r.size(), out.data(), &n, EVP_sha256(), nullptr) == 1 &&
               n == out.size();
    }
    void wipe(void* p, std::size_t n) const noexcept override { OPENSSL_cleanse(p, n); }
    bool random(std::uint8_t* out, std::size_t n) const noexcept override {
        return n <= INT_MAX && RAND_bytes(out, static_cast<int>(n)) == 1;
    }
    bool derive(const Key& master, const std::uint8_t* salt, const std::uint8_t* info,
                std::size_t len, Key& derived) const noexcept override {
        Kdf k(EVP_PKEY_CTX_new_id(EVP_PKEY_HKDF, nullptr), EVP_PKEY_CTX_free);
        std::size_t n = derived.size();
        return len <= INT_MAX && k && EVP_PKEY_derive_init(k.get()) == 1 &&
               EVP_PKEY_CTX_set_hkdf_md(k.get(), EVP_sha256()) == 1 &&
               EVP_PKEY_CTX_set1_hkdf_salt(k.get(), salt, 32) == 1 &&
               EVP_PKEY_CTX_set1_hkdf_key(k.get(), master.data(), master.size()) == 1 &&
               EVP_PKEY_CTX_add1_hkdf_info(k.get(), info, static_cast<int>(len)) == 1 &&
               EVP_PKEY_derive(k.get(), derived.data(), &n) == 1 && n == derived.size();
    }
    bool encrypt(const Key& key, const WorkspaceRecord& plain,
                 SealedRecord& r) const noexcept override {
        Ctx ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
        int n = 0, tail = 0;
        std::array<std::uint8_t, 16> scratch{};
        const bool ok = ctx &&
                        EVP_EncryptInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, key.data(),
                                           r.data() + 64) == 1 &&
                        EVP_EncryptUpdate(ctx.get(), nullptr, &n, r.data(), header_size) == 1 &&
                        EVP_EncryptUpdate(ctx.get(), r.data() + header_size, &n, plain.data(),
                                          plain.size()) == 1 &&
                        n == static_cast<int>(plain.size()) &&
                        EVP_EncryptFinal_ex(ctx.get(), scratch.data(), &tail) == 1 && tail == 0 &&
                        EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_GET_TAG, tag_size,
                                            r.data() + header_size + workspace_size) == 1;
        wipe(scratch.data(), scratch.size());
        return ok;
    }
    bool decrypt(const Key& key, const SealedRecord& r,
                 WorkspaceRecord& plain) const noexcept override {
        Ctx ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
        int n = 0, tail = 0;
        std::array<std::uint8_t, 16> scratch{}, auth{};
        std::copy_n(r.data() + header_size + workspace_size, tag_size, auth.data());
        const bool ok =
            ctx &&
            EVP_DecryptInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, key.data(), r.data() + 64) ==
                1 &&
            EVP_DecryptUpdate(ctx.get(), nullptr, &n, r.data(), header_size) == 1 &&
            EVP_DecryptUpdate(ctx.get(), plain.data(), &n, r.data() + header_size,
                              workspace_size) == 1 &&
            n == static_cast<int>(workspace_size) &&
            EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_SET_TAG, tag_size, auth.data()) == 1 &&
            EVP_DecryptFinal_ex(ctx.get(), scratch.data(), &tail) == 1 && tail == 0;
        wipe(scratch.data(), scratch.size());
        return ok;
    }
};
}  // namespace
const Provider& openssl_provider() noexcept {
    static const OpenSsl provider;
    return provider;
}
}  // namespace meshable::simulator::sealed_workspace
