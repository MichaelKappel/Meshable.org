// SHA-256, X25519 and AES-CCM for Meshtastic PKI direct messages (v0.1.222).
// Published vectors (FIPS 180-4 examples, RFC 7748 sections 5.2 and 6.1,
// RFC 3610 packet vector 1) and AES-256-CCM vectors in the PKI shape (8-byte
// tag, no associated data) produced by Python `cryptography` 50.0.1 AESCCM
// with the key SHA-256(RFC 7748 6.1 shared secret).
#include "check.hpp"
#include "meshable/mesh/ccm.hpp"
#include "meshable/mesh/sha256.hpp"
#include "meshable/mesh/x25519.hpp"
#include <string>
#include <vector>

using namespace meshable::mesh;

namespace {
std::vector<std::uint8_t> hex(const char* s) {
    std::vector<std::uint8_t> out;
    auto v = [](char c) { return c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10; };
    for (; s[0] && s[1]; s += 2)
        out.push_back(static_cast<std::uint8_t>(v(s[0]) << 4 | v(s[1])));
    return out;
}
template <class A>
std::string to_hex(const A& a, std::size_t n) {
    static const char d[] = "0123456789abcdef";
    std::string s;
    for (std::size_t i = 0; i < n; ++i) {
        s += d[a[i] >> 4];
        s += d[a[i] & 15];
    }
    return s;
}
x25519::Key key(const char* s) {
    x25519::Key k{};
    const auto v = hex(s);
    for (std::size_t i = 0; i < 32; ++i)
        k[i] = v[i];
    return k;
}

void sha256_vectors() {
    auto h = [](const std::string& s) {
        const auto d = Sha256::of(reinterpret_cast<const std::uint8_t*>(s.data()), s.size());
        return to_hex(d, 32);
    };
    CHECK(h("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(h("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(h("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
          "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    // One million 'a', fed in uneven pieces.
    Sha256 s;
    const std::string chunk(997, 'a');
    std::size_t left = 1000000;
    while (left) {
        const auto n = left < chunk.size() ? left : chunk.size();
        s.update(reinterpret_cast<const std::uint8_t*>(chunk.data()), n);
        left -= n;
    }
    CHECK(to_hex(s.finish(), 32) ==
          "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

void x25519_vectors() {
    // RFC 7748 5.2, first vector (the scalar is clamped inside).
    const auto out =
        x25519::scalarmult(key("a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4"),
                           key("e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c"));
    CHECK(to_hex(out, 32) == "c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552");
    // RFC 7748 6.1 key agreement.
    const auto alice = key("77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a");
    const auto bob = key("5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb");
    const auto alice_pub = x25519::public_key(alice), bob_pub = x25519::public_key(bob);
    CHECK(to_hex(alice_pub, 32) ==
          "8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a");
    CHECK(to_hex(bob_pub, 32) ==
          "de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f");
    const auto ab = x25519::scalarmult(alice, bob_pub), ba = x25519::scalarmult(bob, alice_pub);
    CHECK(ab == ba &&
          to_hex(ab, 32) == "4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742");
    CHECK(to_hex(Sha256::of(ab.data(), 32), 32) ==
          "dead45a1d43d6902aa9240b43c0d75a0b5fc750660590d6d45461cbfc4010684");
    // Clamping as Meshtastic stores keys; a small-order point gives zero.
    const auto clamped = x25519::private_key(
        key("ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff"));
    CHECK(clamped[0] == 0xf8 && clamped[31] == 0x7f);
    CHECK(x25519::is_zero(x25519::scalarmult(alice, x25519::Key{})) && !x25519::is_zero(ab));
}

void ccm_vectors() {
    // RFC 3610 packet vector 1: AES-128, 8-byte tag, 8 bytes of associated data.
    Aes aes;
    std::uint8_t k[16];
    for (int i = 0; i < 16; ++i)
        k[i] = static_cast<std::uint8_t>(0xc0 + i);
    REQUIRE(aes.set_key(k, 16));
    const auto nonce = hex("00000003020100a0a1a2a3a4a5");
    std::uint8_t aad[8], msg[23], out[23], tag[8];
    for (int i = 0; i < 8; ++i)
        aad[i] = static_cast<std::uint8_t>(i);
    for (int i = 0; i < 23; ++i)
        msg[i] = static_cast<std::uint8_t>(8 + i);
    REQUIRE(ccm::encrypt(aes, nonce.data(), aad, 8, msg, 23, out, tag, 8));
    CHECK(to_hex(out, 23) + to_hex(tag, 8) ==
          "588c979a61c663d2f066d0c2c0f989806d5f6b61dac38417e8d12cfdf926e0");
    std::uint8_t back[23];
    CHECK(ccm::decrypt(aes, nonce.data(), aad, 8, out, 23, tag, 8, back) &&
          std::equal(back, back + 23, msg));
    tag[3] ^= 1;
    CHECK(!ccm::decrypt(aes, nonce.data(), aad, 8, out, 23, tag, 8, back) && back[0] == 0 &&
          back[22] == 0);
    // AES-256-CCM as Meshtastic PKI uses it (oracle vectors).
    const auto pki_key = hex("dead45a1d43d6902aa9240b43c0d75a0b5fc750660590d6d45461cbfc4010684");
    REQUIRE(aes.set_key(pki_key.data(), 32));
    struct V {
        std::size_t size;
        const char* expected;
    };
    const V vs[] = {
        {0, "de300222ea8c8653"},
        {1, "5c8737be9afd5f7f04"},
        {15, "cc485182b9b8b77a155e5f904beb82c63779a184a52290"},
        {16, "6f4d0e18edbc1801d7ca07e1d2c9cc80391e374eb2566753"},
        {17, "9e8944df03d5fdb6ce94ba8d92e363456a5e560a635827a269"},
        {40,
         "a41e4262d3e8954c3232f0e998d47c429fbd3fe32c459abe9c96e41ade7782192d55638100da2865525d30aae"
         "9b72545"},
    };
    for (const auto& v : vs) {
        std::uint8_t n[13], m[64], c[64], t[8];
        for (std::size_t i = 0; i < 13; ++i)
            n[i] = static_cast<std::uint8_t>(v.size + i);
        for (std::size_t i = 0; i < v.size; ++i)
            m[i] = static_cast<std::uint8_t>(7 * i + v.size);
        REQUIRE(ccm::encrypt(aes, n, nullptr, 0, m, v.size, c, t, 8));
        CHECK(to_hex(c, v.size) + to_hex(t, 8) == v.expected);
        // In place, and back.
        std::uint8_t inplace[64];
        std::memcpy(inplace, c, v.size);
        CHECK(ccm::decrypt(aes, n, nullptr, 0, inplace, v.size, t, 8, inplace) &&
              std::equal(inplace, inplace + v.size, m));
    }
    // Refused: odd or out-of-range tag sizes, no key.
    std::uint8_t n[13]{}, t[16];
    CHECK(!ccm::encrypt(aes, n, nullptr, 0, nullptr, 0, nullptr, t, 7));
    CHECK(!ccm::encrypt(aes, n, nullptr, 0, nullptr, 0, nullptr, t, 18));
    Aes none;
    CHECK(!ccm::encrypt(none, n, nullptr, 0, nullptr, 0, nullptr, t, 8));
}
}  // namespace

int main() {
    sha256_vectors();
    x25519_vectors();
    ccm_vectors();
    return meshable_test::summary("pki_crypto");
}
