#pragma once
namespace crypto_stub {
enum class Fault { none, md, hkdf, setkey, encrypt, decrypt, hash };
extern Fault fault;
extern unsigned contexts;
}  // namespace crypto_stub
