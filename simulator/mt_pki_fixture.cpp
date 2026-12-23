#include "mt_pki_fixture.hpp"
#include <openssl/evp.h>
#include <openssl/crypto.h>
#include <algorithm>
#include <memory>
namespace meshable::simulator::pki {
namespace {
using Key = std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)>;
using Derive = std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)>;
using Cipher = std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)>;
template <std::size_t N>
struct Scratch {
    std::array<unsigned char, N> bytes{};
    ~Scratch() { OPENSSL_cleanse(bytes.data(), bytes.size()); }
};
// Deliberately public, deterministic fixture-only inputs (never real credentials).
bool fixture_key(Scratch<32>& key) noexcept {
    Scratch<32> local, remote, secret;
    for (unsigned i = 0; i < 32; ++i) {
        local.bytes[i] = static_cast<unsigned char>(i + 1);
        remote.bytes[i] = static_cast<unsigned char>(i + 33);
    }
    Key ours(EVP_PKEY_new_raw_private_key(EVP_PKEY_X25519, nullptr, local.bytes.data(), 32),
             EVP_PKEY_free);
    Key theirs(EVP_PKEY_new_raw_private_key(EVP_PKEY_X25519, nullptr, remote.bytes.data(), 32),
               EVP_PKEY_free);
    if (!ours || !theirs) return false;
    std::array<unsigned char, 32> pub{};
    std::size_t n = pub.size();
    if (EVP_PKEY_get_raw_public_key(theirs.get(), pub.data(), &n) != 1 || n != pub.size())
        return false;
    Key peer(EVP_PKEY_new_raw_public_key(EVP_PKEY_X25519, nullptr, pub.data(), pub.size()),
             EVP_PKEY_free);
    Derive ctx(EVP_PKEY_CTX_new(ours.get(), nullptr), EVP_PKEY_CTX_free);
    n = secret.bytes.size();
    if (!peer || !ctx || EVP_PKEY_derive_init(ctx.get()) != 1 ||
        EVP_PKEY_derive_set_peer(ctx.get(), peer.get()) != 1 ||
        EVP_PKEY_derive(ctx.get(), secret.bytes.data(), &n) != 1 || n != secret.bytes.size() ||
        std::all_of(secret.bytes.begin(), secret.bytes.end(), [](auto v) { return v == 0; }))
        return false;
    unsigned length = 0;
    return EVP_Digest(secret.bytes.data(), secret.bytes.size(), key.bytes.data(), &length,
                      EVP_sha256(), nullptr) == 1 &&
           length == key.bytes.size();
}
bool decrypt(const dualmesh::wire::Frame& f, const dualmesh::wire::Envelope& e,
             Scratch<dualmesh::wire::mt_data_capacity>& plain) noexcept {
    Scratch<32> key;
    if (!fixture_key(key)) return false;
    const auto n = e.payload_length - pki_overhead;
    const auto* data = f.bytes.data() + e.payload_offset;
    // Tagged legacy PKI format: packet ID, extra nonce, sender, zero (13 bytes).
    // No AAD in that protocol: routing header metadata is NOT authenticated.
    std::array<unsigned char, 13> nonce{};
    for (unsigned i = 0; i < 4; ++i) {
        nonce[i] = static_cast<unsigned char>(e.packet_id >> (i * 8));
        nonce[4 + i] = data[n + 8 + i];
        nonce[8 + i] = static_cast<unsigned char>(e.sender >> (i * 8));
    }
    std::array<unsigned char, 8> tag{};
    std::copy_n(data + n, tag.size(), tag.begin());
    Cipher ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
    int length = 0;
    const auto size = static_cast<int>(n);
    // CCM verifies at DecryptUpdate, not at a later GCM-style final step.
    return ctx &&
           EVP_DecryptInit_ex(ctx.get(), EVP_aes_256_ccm(), nullptr, nullptr, nullptr) == 1 &&
           EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_AEAD_SET_IVLEN, static_cast<int>(nonce.size()),
                               nullptr) == 1 &&
           EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_AEAD_SET_TAG, static_cast<int>(tag.size()),
                               tag.data()) == 1 &&
           EVP_DecryptInit_ex(ctx.get(), nullptr, nullptr, key.bytes.data(), nonce.data()) == 1 &&
           EVP_DecryptUpdate(ctx.get(), nullptr, &length, nullptr, size) == 1 &&
           EVP_DecryptUpdate(ctx.get(), plain.bytes.data(), &length, data, size) == 1 &&
           length == size;
}
}  // namespace
Status encode_direct(std::uint32_t id, std::string_view text, dualmesh::wire::Frame& out) noexcept {
    using namespace dualmesh;
    if (!id || text.empty() || text.size() > max_text ||
        !std::all_of(text.begin(), text.end(), [](unsigned char c) { return c >= 32 && c <= 126; }))
        return Status::unsupported_data;
    wire::TextData data{};
    data.length = text.size();
    std::copy(text.begin(), text.end(), data.bytes.begin());
    wire::PlainData plain{};
    if (wire::encode_text_data(data, plain) != wire::DataStatus::ok ||
        plain.length > wire::mt_data_capacity - pki_overhead)
        return Status::unsupported_data;
    Scratch<32> key;
    if (!fixture_key(key)) return Status::authentication_failed;
    wire::Frame f{};
    f.network = Network::meshtastic;
    f.length = wire::mt_header + plain.length + pki_overhead;
    // This constant extra nonce is intentional PUBLIC fixture material. IDs
    // must not repeat within a DirectSession; restart is not nonce custody.
    constexpr std::uint32_t extra = 0x01020304;
    std::array<unsigned char, 13> nonce{};
    auto put = [](auto* p, std::uint32_t v) {
        for (unsigned i = 0; i < 4; ++i)
            p[i] = static_cast<unsigned char>(v >> (i * 8));
    };
    put(f.bytes.data(), peer_node);
    put(f.bytes.data() + 4, local_node);
    put(f.bytes.data() + 8, id);
    f.bytes[12] = 0x0b;
    put(nonce.data(), id);
    put(nonce.data() + 4, extra);
    put(nonce.data() + 8, local_node);
    auto* ciphertext = f.bytes.data() + wire::mt_header;
    const auto size = static_cast<int>(plain.length);
    Cipher ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
    int n = 0, final = 0;
    if (!ctx || EVP_EncryptInit_ex(ctx.get(), EVP_aes_256_ccm(), nullptr, nullptr, nullptr) != 1 ||
        EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_AEAD_SET_IVLEN, static_cast<int>(nonce.size()),
                            nullptr) != 1 ||
        EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_AEAD_SET_TAG, 8, nullptr) != 1 ||
        EVP_EncryptInit_ex(ctx.get(), nullptr, nullptr, key.bytes.data(), nonce.data()) != 1 ||
        EVP_EncryptUpdate(ctx.get(), nullptr, &n, nullptr, size) != 1 ||
        EVP_EncryptUpdate(ctx.get(), ciphertext, &n, plain.bytes.data(), size) != 1 || n != size ||
        EVP_EncryptFinal_ex(ctx.get(), ciphertext + n, &final) != 1 || final != 0 ||
        EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_AEAD_GET_TAG, 8, ciphertext + size) != 1)
        return Status::authentication_failed;
    put(ciphertext + size + 8, extra);
    out = f;
    return Status::text;
}
bool ReplayState::valid() const noexcept {
    if (count > ids.size()) return false;
    for (std::size_t i = 0; i < ids.size(); ++i) {
        if (i < count) {
            if (!ids[i] || std::find(ids.begin(), ids.begin() + i, ids[i]) != ids.begin() + i)
                return false;
        } else if (ids[i])
            return false;
    }
    return true;
}
Receiver::Receiver(ReplayStore* store) noexcept : store_(store) {
    if (store_) {
        ReplayState loaded{};
        state_ = store_->load(loaded);
        if (state_ == StoreState::ready && loaded.valid())
            seen_ = loaded;
        else if (state_ != StoreState::missing)
            state_ = StoreState::blocked;
    }
}
bool Receiver::initialize() noexcept {
    if (!store_ || state_ != StoreState::missing) return false;
    if (!store_->initialize()) {
        state_ = StoreState::blocked;
        return false;
    }
    ReplayState loaded{};
    state_ = store_->load(loaded);
    if (state_ != StoreState::ready || !loaded.valid() || loaded.count != 0) {
        state_ = StoreState::blocked;
        return false;
    }
    seen_ = loaded;
    return true;
}
const char* Receiver::storage_status() const noexcept {
    if (!store_) return "volatile only (restart clears fixture IDs)";
    switch (state_) {
        case StoreState::missing:
            return "uninitialized (explicit fixture setup required)";
        case StoreState::ready:
            return "persistent fixture ledger ready";
        case StoreState::blocked:
            return "persistent fixture ledger blocked";
    }
    return "persistent fixture ledger blocked";
}
Status Receiver::accept(const dualmesh::wire::Frame& f, Result& out) noexcept {
    using namespace dualmesh;
    if (state_ != StoreState::ready) return Status::storage_blocked;
    wire::Envelope e{};
    if (f.network != Network::meshtastic || wire::inspect(f, e) != wire::Status::ok ||
        e.payload_length <= pki_overhead)
        return Status::bad_frame;
    if (e.destination != local_node || e.sender != peer_node || e.channel != 0 || e.via_mqtt ||
        !e.packet_id)
        return Status::wrong_peer;
    // No unauthenticated header can consume replay capacity. A full ledger fails closed.
    Scratch<wire::mt_data_capacity> plain;
    if (!decrypt(f, e, plain)) return Status::authentication_failed;
    if (std::find(seen_.ids.begin(), seen_.ids.begin() + seen_.count, e.packet_id) !=
        seen_.ids.begin() + seen_.count)
        return Status::replay;
    if (seen_.count == seen_.ids.size()) return Status::exhausted;
    Result candidate{};
    wire::TextData text{};
    const auto n = e.payload_length - pki_overhead;
    Status result = Status::unsupported_data;
    if (wire::decode_text_data(plain.bytes.data(), n, text) == wire::DataStatus::ok) {
        // Current handheld renderer is ASCII; never truncate or substitute Unicode.
        if (text.length > max_text ||
            !std::all_of(text.bytes.begin(), text.bytes.begin() + text.length,
                         [](auto v) { return v >= 32 && v <= 126; }))
            return result;
        candidate.text.origin = dualmesh::IngressOrigin::public_pki_fixture;
        if (!candidate.text.sender.assign(dualmesh::pki_fixture_label) ||
            !candidate.text.text.assign(
                {reinterpret_cast<const char*>(text.bytes.data()), text.length}))
            return result;
        result = Status::text;
    } else if (wire::decode_routing_data(plain.bytes.data(), n, candidate.routing) ==
               wire::DataStatus::ok) {
        result = Status::routing;
    }
    if (result == Status::unsupported_data) return result;
    if (store_ && !store_->append(seen_, e.packet_id)) {
        state_ = StoreState::blocked;
        return Status::storage_blocked;
    }
    seen_.ids[seen_.count++] = e.packet_id;
    out = candidate;
    return result;
}
const char* provider_headers() noexcept {
    return OPENSSL_VERSION_TEXT;
}
const char* provider_runtime() noexcept {
    return OpenSSL_version(OPENSSL_VERSION);
}
bool provider_versions_match() noexcept {
    return OPENSSL_VERSION_NUMBER == OpenSSL_version_num();
}
const char* status_name(Status s) noexcept {
    switch (s) {
        case Status::text:
            return "verified test text";
        case Status::routing:
            return "verified test routing (not delivery)";
        case Status::bad_frame:
            return "bad frame";
        case Status::wrong_peer:
            return "wrong fixture peer or header";
        case Status::authentication_failed:
            return "authentication failed";
        case Status::unsupported_data:
            return "unsupported authenticated data";
        case Status::replay:
            return "fixture replay";
        case Status::exhausted:
            return "fixture replay ledger exhausted";
        case Status::storage_blocked:
            return "fixture replay storage blocked";
    }
    return "unknown fixture result";
}
}  // namespace meshable::simulator::pki
