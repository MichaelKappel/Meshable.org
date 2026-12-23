#include "fixture_vault.hpp"
#include <algorithm>
#include <memory>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/crypto.h>
namespace meshable::simulator::vault {
namespace {
constexpr std::array<unsigned char, 8> magic{{'M', 'V', 'F', 'I', 'X', '0', '0', '1'}};
constexpr int header = 60, payload = 64, tag = 16;
using Ctx = std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)>;
template <std::size_t N>
struct Scratch {
    std::array<unsigned char, N> bytes{};
    ~Scratch() { OPENSSL_cleanse(bytes.data(), bytes.size()); }
};
void put(unsigned char* p, std::uint64_t n, unsigned width) noexcept {
    for (unsigned i = 0; i < width; ++i)
        p[i] = static_cast<unsigned char>(n >> (8 * i));
}
std::uint64_t get(const unsigned char* p, unsigned width) noexcept {
    std::uint64_t n = 0;
    for (unsigned i = 0; i < width; ++i)
        n |= std::uint64_t(p[i]) << (8 * i);
    return n;
}
bool derive(std::string_view phrase, const Record& r, Scratch<32>& key) noexcept {
    return !phrase.empty() && phrase.size() <= 64 &&
           EVP_PBE_scrypt(phrase.data(), phrase.size(), r.data() + 32, 16, 16384, 8, 1,
                          32ULL * 1024 * 1024, key.bytes.data(), key.bytes.size()) == 1;
}
}  // namespace
bool new_id(VaultId& out) noexcept {
    VaultId id{};
    if (RAND_bytes(id.data(), id.size()) != 1 ||
        std::all_of(id.begin(), id.end(), [](auto b) { return b == 0; }))
        return false;
    out = id;
    return true;
}
bool seal(const Decoded& in, std::string_view phrase, Record& out) noexcept {
    if (!in.generation || !in.profile.valid() ||
        std::all_of(in.id.begin(), in.id.end(), [](auto b) { return b == 0; }))
        return false;
    Record r{};
    std::copy(magic.begin(), magic.end(), r.begin());
    put(r.data() + 8, in.generation, 8);
    std::copy(in.id.begin(), in.id.end(), r.begin() + 16);
    if (RAND_bytes(r.data() + 32, 28) != 1) return false;
    Scratch<32> key;
    if (!derive(phrase, r, key)) return false;
    Scratch<payload + 16> plain;
    plain.bytes[0] = 1;
    put(plain.bytes.data() + 1, in.profile.mt, 4);
    put(plain.bytes.data() + 5, in.profile.mc, 4);
    Ctx ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
    int n = 0, tail = 0;
    if (!ctx ||
        EVP_EncryptInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, key.bytes.data(),
                           r.data() + 48) != 1 ||
        EVP_EncryptUpdate(ctx.get(), nullptr, &n, r.data(), header) != 1 ||
        EVP_EncryptUpdate(ctx.get(), r.data() + header, &n, plain.bytes.data(), payload) != 1 ||
        n != payload || EVP_EncryptFinal_ex(ctx.get(), plain.bytes.data() + payload, &tail) != 1 ||
        tail != 0 ||
        EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_GET_TAG, tag, r.data() + header + payload) != 1)
        return false;
    out = r;
    return true;
}
bool open(const Record& r, std::string_view phrase, Decoded& out) noexcept {
    if (!std::equal(magic.begin(), magic.end(), r.begin()) || !get(r.data() + 8, 8)) return false;
    Scratch<32> key;
    if (!derive(phrase, r, key)) return false;
    Scratch<payload + 16> plain;
    std::array<unsigned char, tag> auth{};
    std::copy_n(r.data() + header + payload, tag, auth.data());
    Ctx ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
    int n = 0, tail = 0;
    if (!ctx ||
        EVP_DecryptInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, key.bytes.data(),
                           r.data() + 48) != 1 ||
        EVP_DecryptUpdate(ctx.get(), nullptr, &n, r.data(), header) != 1 ||
        EVP_DecryptUpdate(ctx.get(), plain.bytes.data(), &n, r.data() + header, payload) != 1 ||
        n != payload ||
        EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_SET_TAG, tag, auth.data()) != 1 ||
        EVP_DecryptFinal_ex(ctx.get(), plain.bytes.data() + payload, &tail) != 1 || tail != 0)
        return false;
    Decoded candidate{get(r.data() + 8, 8),
                      {static_cast<std::uint32_t>(get(plain.bytes.data() + 1, 4)),
                       static_cast<std::uint32_t>(get(plain.bytes.data() + 5, 4))}};
    std::copy_n(r.begin() + 16, 16, candidate.id.begin());
    if (plain.bytes[0] != 1 || !candidate.profile.valid() ||
        std::all_of(candidate.id.begin(), candidate.id.end(), [](auto b) { return b == 0; }) ||
        !std::all_of(plain.bytes.begin() + 9, plain.bytes.begin() + payload,
                     [](auto b) { return b == 0; }))
        return false;
    out = candidate;
    return true;
}
}  // namespace meshable::simulator::vault
