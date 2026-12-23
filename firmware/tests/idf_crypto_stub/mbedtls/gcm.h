#pragma once
#include <array>
#include <cstddef>
// Test-only shape, intentionally not binary compatible with the SDK.
struct mbedtls_gcm_context {
    std::array<unsigned char, 32> key{};
    bool keyed{};
};
constexpr int MBEDTLS_CIPHER_ID_AES = 1, MBEDTLS_GCM_ENCRYPT = 1;
void mbedtls_gcm_init(mbedtls_gcm_context*);
void mbedtls_gcm_free(mbedtls_gcm_context*);
int mbedtls_gcm_setkey(mbedtls_gcm_context*, int, const unsigned char*, unsigned);
int mbedtls_gcm_crypt_and_tag(mbedtls_gcm_context*, int, std::size_t, const unsigned char*,
                              std::size_t, const unsigned char*, std::size_t, const unsigned char*,
                              unsigned char*, std::size_t, unsigned char*);
int mbedtls_gcm_auth_decrypt(mbedtls_gcm_context*, std::size_t, const unsigned char*, std::size_t,
                             const unsigned char*, std::size_t, const unsigned char*, std::size_t,
                             const unsigned char*, unsigned char*);
