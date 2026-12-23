#pragma once
#include <cstddef>
// Test-only documented API shape; not real Mbed TLS headers or ABI.
int mbedtls_sha256(const unsigned char*, std::size_t, unsigned char*, int);
