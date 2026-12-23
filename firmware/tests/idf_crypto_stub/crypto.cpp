#include "mbedtls/gcm.h"
#include "mbedtls/hkdf.h"
#include "mbedtls/sha256.h"
#include "mbedtls/platform_util.h"
#include "faults.hpp"
#include "sealed_workspace.hpp"
#include <algorithm>
#include <cstdlib>
#include <openssl/crypto.h>
#include <openssl/evp.h>
namespace crypto_stub {
Fault fault = Fault::none;
unsigned contexts = 0;
}  // namespace crypto_stub
using namespace meshable::simulator::sealed_workspace;
using namespace meshable::pager_storage;
using crypto_stub::Fault;
// Wipe remains available at static destruction, even after the host provider
// object has been destroyed. Do not dispatch through its virtual interface.
void mbedtls_platform_zeroize(void* p, std::size_t n) {
    OPENSSL_cleanse(p, n);
}
const mbedtls_md_info_t* mbedtls_md_info_from_type(int type) {
    static mbedtls_md_info_t md;
    return type == MBEDTLS_MD_SHA256 && crypto_stub::fault != Fault::md ? &md : nullptr;
}
int mbedtls_hkdf(const mbedtls_md_info_t* md, const unsigned char* salt, std::size_t sn,
                 const unsigned char* ikm, std::size_t kn, const unsigned char* info,
                 std::size_t in, unsigned char* out, std::size_t on) {
    if (!md || sn != 32 || kn != 32 || on != 32 || in != 60) return -1;
    Key master{}, derived{};
    std::copy_n(ikm, kn, master.begin());
    bool ok = openssl_provider().derive(master, salt, info, in, derived);
    std::copy(derived.begin(), derived.end(), out);
    mbedtls_platform_zeroize(master.data(), master.size());
    mbedtls_platform_zeroize(derived.data(), derived.size());
    return ok && crypto_stub::fault != Fault::hkdf ? 0 : -1;
}
void mbedtls_gcm_init(mbedtls_gcm_context* c) {
    *c = {};
    ++crypto_stub::contexts;
}
void mbedtls_gcm_free(mbedtls_gcm_context* c) {
    if (!crypto_stub::contexts) std::abort();
    --crypto_stub::contexts;
    mbedtls_platform_zeroize(c->key.data(), c->key.size());
    c->keyed = false;
}
int mbedtls_gcm_setkey(mbedtls_gcm_context* c, int id, const unsigned char* key, unsigned bits) {
    if (id != MBEDTLS_CIPHER_ID_AES || bits != 256 || crypto_stub::fault == Fault::setkey)
        return -1;
    std::copy_n(key, 32, c->key.begin());
    c->keyed = true;
    return 0;
}
int mbedtls_gcm_crypt_and_tag(mbedtls_gcm_context* c, int mode, std::size_t n,
                              const unsigned char* iv, std::size_t ivn, const unsigned char* aad,
                              std::size_t an, const unsigned char* in, unsigned char* out,
                              std::size_t tn, unsigned char* tag) {
    if (!c->keyed || mode != MBEDTLS_GCM_ENCRYPT || n != workspace_size || ivn != 12 ||
        an != header_size || tn != tag_size || !std::equal(iv, iv + ivn, aad + 64))
        return -1;
    WorkspaceRecord plain{};
    SealedRecord r{};
    std::copy_n(aad, an, r.begin());
    std::copy_n(in, n, plain.begin());
    const bool ok = openssl_provider().encrypt(c->key, plain, r);
    std::copy_n(r.data() + header_size, n, out);
    std::copy_n(r.data() + header_size + n, tn, tag);
    mbedtls_platform_zeroize(plain.data(), plain.size());
    return ok && crypto_stub::fault != Fault::encrypt ? 0 : -1;
}
int mbedtls_gcm_auth_decrypt(mbedtls_gcm_context* c, std::size_t n, const unsigned char* iv,
                             std::size_t ivn, const unsigned char* aad, std::size_t an,
                             const unsigned char* tag, std::size_t tn, const unsigned char* in,
                             unsigned char* out) {
    if (!c->keyed || n != workspace_size || ivn != 12 || an != header_size || tn != tag_size ||
        !std::equal(iv, iv + ivn, aad + 64))
        return -1;
    WorkspaceRecord plain{};
    SealedRecord r{};
    std::copy_n(aad, an, r.begin());
    std::copy_n(in, n, r.begin() + header_size);
    std::copy_n(tag, tn, r.begin() + header_size + n);
    const bool ok = openssl_provider().decrypt(c->key, r, plain);
    std::copy(plain.begin(), plain.end(), out);
    mbedtls_platform_zeroize(plain.data(), plain.size());
    return ok && crypto_stub::fault != Fault::decrypt ? 0 : -1;
}

int mbedtls_sha256(const unsigned char* in, std::size_t n, unsigned char* out, int is224) {
    if (!in || !out || is224 || (n != SealedRecord{}.size() && n != 92 && n != 32)) return -1;
    unsigned size = 0;
    const bool ok = EVP_Digest(in, n, out, &size, EVP_sha256(), nullptr) == 1 && size == 32;
    return ok && crypto_stub::fault != Fault::hash ? 0 : -1;
}
