#include "mc_group_fixture.hpp"
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/crypto.h>
#include <algorithm>
#include <memory>
namespace meshable::simulator::mc_group {
namespace {
using namespace dualmesh;
constexpr auto key = [] {
    std::array<unsigned char, 32> k{};
    for (unsigned i = 0; i < 16; ++i)
        k[i] = static_cast<unsigned char>(0xa0 + i);
    return k;
}();
constexpr std::size_t max_cipher = 176;
using Cipher = std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)>;
struct Scratch {
    std::array<unsigned char, max_cipher + 16> data{};
    ~Scratch() { OPENSSL_cleanse(data.data(), data.size()); }
};
bool digest(const unsigned char* data, std::size_t n, std::array<unsigned char, 32>& out) noexcept {
    unsigned size = 0;
    return EVP_Digest(data, n, out.data(), &size, EVP_sha256(), nullptr) == 1 && size == out.size();
}
bool mac(const unsigned char* data, std::size_t n, std::array<unsigned char, 32>& out) noexcept {
    unsigned size = 0;
    return HMAC(EVP_sha256(), key.data(), static_cast<int>(key.size()), data, n, out.data(),
                &size) != nullptr &&
           size == out.size();
}
bool crypt(bool encrypt, const unsigned char* in, std::size_t n, unsigned char* out) noexcept {
    Cipher ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
    int first = 0, last = 0;
    return ctx &&
           EVP_CipherInit_ex(ctx.get(), EVP_aes_128_ecb(), nullptr, key.data(), nullptr,
                             encrypt ? 1 : 0) == 1 &&
           EVP_CIPHER_CTX_set_padding(ctx.get(), 0) == 1 &&
           EVP_CipherUpdate(ctx.get(), out, &first, in, static_cast<int>(n)) == 1 && first >= 0 &&
           static_cast<std::size_t>(first) == n &&
           EVP_CipherFinal_ex(ctx.get(), out + first, &last) == 1 && last == 0;
}
bool valid_text(std::string_view s) noexcept {
    const auto separator = s.find(": ");
    return !s.empty() && s.size() <= max_text && separator != std::string_view::npos &&
           separator > 0 && separator + 2 < s.size() &&
           std::all_of(s.begin(), s.end(), [](unsigned char c) { return c >= 32 && c <= 126; });
}
}  // namespace
Status encode(std::uint32_t timestamp, std::string_view text, dualmesh::wire::Frame& out) noexcept {
    if (!timestamp || !valid_text(text)) return Status::unsupported_text;
    Scratch plain, cipher;
    for (unsigned i = 0; i < 4; ++i)
        plain.data[i] = static_cast<unsigned char>(timestamp >> (8 * i));
    std::copy(text.begin(), text.end(), plain.data.begin() + 5);
    const auto n = ((5 + text.size() + 15) / 16) * 16;
    std::array<unsigned char, 32> hash{}, tag{};
    if (!digest(key.data(), 16, hash) || !crypt(true, plain.data.data(), n, cipher.data.data()) ||
        !mac(cipher.data.data(), n, tag))
        return Status::provider_error;
    std::array<unsigned char, wire::max_frame> raw{};
    raw[0] = 0x15;  // v1 flood group text, empty path
    raw[2] = hash[0];
    raw[3] = tag[0];
    raw[4] = tag[1];
    std::copy_n(cipher.data.begin(), n, raw.begin() + 5);
    return wire::decode(Network::meshcore, raw.data(), n + 5, out) == wire::Status::ok
               ? Status::accepted
               : Status::bad_frame;
}
Status decode(const dualmesh::wire::Frame& f, Result& out) noexcept {
    wire::Envelope e{};
    if (f.network != Network::meshcore || wire::inspect(f, e) != wire::Status::ok || e.type != 5 ||
        e.payload_length < 19)
        return Status::bad_frame;
    const auto n = e.payload_length - 3;
    if (n > max_cipher || n % 16) return Status::bad_frame;
    const auto* payload = f.bytes.data() + e.payload_offset;
    std::array<unsigned char, 32> hash{}, tag{};
    if (!digest(key.data(), 16, hash)) return Status::provider_error;
    if (payload[0] != hash[0]) return Status::wrong_channel;
    if (!mac(payload + 3, n, tag)) return Status::provider_error;
    if (CRYPTO_memcmp(payload + 1, tag.data(), 2) != 0) return Status::bad_mac;
    Scratch plain;
    if (!crypt(false, payload + 3, n, plain.data.data())) return Status::provider_error;
    std::uint32_t timestamp = 0;
    for (unsigned i = 0; i < 4; ++i)
        timestamp |= std::uint32_t(plain.data[i]) << (8 * i);
    const auto first = plain.data.begin() + 5, end = plain.data.begin() + n,
               zero = std::find(first, end, 0);
    const auto len = static_cast<std::size_t>(zero - first);
    const std::string_view text(reinterpret_cast<const char*>(plain.data.data() + 5), len);
    // Strict fixture subset: flags zero and shortest zero-padded encoding.
    if (!timestamp || plain.data[4] != 0 || !valid_text(text) || ((5 + len + 15) / 16) * 16 != n ||
        !std::all_of(zero, end, [](auto b) { return b == 0; }))
        return Status::unsupported_text;
    Result candidate{};
    candidate.timestamp = timestamp;
    candidate.message.origin = dualmesh::IngressOrigin::public_group_fixture;
    if (!candidate.message.sender.assign(channel_label) || !candidate.message.text.assign(text))
        return Status::unsupported_text;
    out = candidate;
    return Status::accepted;
}
Status Receiver::accept(const dualmesh::wire::Frame& frame, Result& out) noexcept {
    Result candidate{};
    const auto status = decode(frame, candidate);
    if (status != Status::accepted) return status;
    wire::Envelope e{};
    if (wire::inspect(frame, e) != wire::Status::ok) return Status::bad_frame;
    std::array<unsigned char, 32> hash{};
    if (!digest(frame.bytes.data() + e.payload_offset, e.payload_length, hash))
        return Status::provider_error;
    if (std::find(seen_.begin(), seen_.begin() + count_, hash) != seen_.begin() + count_)
        return Status::replay;
    if (count_ == seen_.size()) return Status::exhausted;
    seen_[count_++] = hash;
    out = candidate;
    return Status::accepted;
}
const char* status_name(Status s) noexcept {
    switch (s) {
        case Status::accepted:
            return "accepted public group (sender unverified)";
        case Status::bad_frame:
            return "bad group frame";
        case Status::wrong_channel:
            return "wrong public channel";
        case Status::bad_mac:
            return "group MAC mismatch";
        case Status::unsupported_text:
            return "unsupported group text";
        case Status::replay:
            return "group fixture replay";
        case Status::exhausted:
            return "group fixture ledger exhausted";
        case Status::provider_error:
            return "provider error";
    }
    return "unknown group result";
}
}  // namespace meshable::simulator::mc_group
