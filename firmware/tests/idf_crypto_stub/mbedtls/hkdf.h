#pragma once
#include <cstddef>
// Test-only documented API shape. Not Mbed TLS headers or ABI.
struct mbedtls_md_info_t {};
constexpr int MBEDTLS_MD_SHA256 = 1;
const mbedtls_md_info_t* mbedtls_md_info_from_type(int);
int mbedtls_hkdf(const mbedtls_md_info_t*, const unsigned char*, std::size_t, const unsigned char*,
                 std::size_t, const unsigned char*, std::size_t, unsigned char*, std::size_t);
