#pragma once
// MeshCore wire format (v0.1.232): packets, payload encryption, adverts,
// direct and channel text, acknowledgements and path returns. Facts only,
// checked against meshcore-dev/MeshCore 0ec908371c9e (2026-12-10, MIT):
// src/Packet.cpp, src/Mesh.cpp, src/Utils.cpp, src/Identity.cpp,
// src/helpers/BaseChatMesh.cpp, src/helpers/AdvertDataHelpers.cpp and
// src/helpers/radiolib/RadioLibWrappers.h. No code is copied.
//
// Packet: header (version 2 bits | payload type 4 bits | route 2 bits),
// two little-endian 16-bit transport codes on transport routes only, a path
// length byte ((hash size - 1) << 6 | hash count, hash size 4 reserved),
// the path (hash size x count bytes, at most 64), then the payload (at
// least 1 and at most 184 bytes). The whole frame is at most 255 bytes.
//
// Payload encryption (Utils::encryptThenMAC): AES-128-ECB with the first 16
// bytes of a 32-byte secret, the last block zero-padded; a 2-byte MAC, the
// first two bytes of HMAC-SHA256 keyed with all 32 secret bytes over the
// ciphertext, goes in front. Peer secrets come from ed25519::key_exchange;
// channel secrets are the 16-byte channel key followed by 16 zero bytes.
#include "meshable/mesh/aes.hpp"
#include "meshable/mesh/ed25519.hpp"
#include "meshable/mesh/sha256.hpp"
#include "meshable/mesh/meshtastic.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace meshable::mesh::meshcore {

inline constexpr std::uint8_t route_transport_flood = 0, route_flood = 1, route_direct = 2,
                              route_transport_direct = 3;
inline constexpr std::uint8_t type_req = 0, type_response = 1, type_txt = 2, type_ack = 3,
                              type_advert = 4, type_grp_txt = 5, type_grp_data = 6,
                              type_anon_req = 7, type_path = 8, type_trace = 9, type_multipart = 10,
                              type_control = 11, type_raw = 15;
inline constexpr std::size_t max_payload = 184, max_path = 64, max_frame = 255, max_text = 160,
                             max_advert_data = 32, mac_size = 2, block_size = 16, hash_size = 8;
inline constexpr std::uint8_t sync_word = 0x12;  // RadioLib "private" LoRa sync word
inline constexpr std::uint8_t advert_chat = 1, advert_repeater = 2, advert_room = 3,
                              advert_sensor = 4;
inline constexpr std::uint8_t advert_location = 0x10, advert_feature1 = 0x20,
                              advert_feature2 = 0x40, advert_name = 0x80;
inline constexpr std::uint8_t txt_plain = 0;
inline constexpr std::uint8_t path_unknown = 0xff;  // out path not learned yet
// Preamble: longer for low spreading factors (RadioLibWrappers::preambleLengthForSF).
inline constexpr std::uint16_t preamble_for(std::uint8_t sf) noexcept {
    return sf <= 8 ? 32 : 16;
}

using Secret = std::array<std::uint8_t, 32>;
using Hash = std::array<std::uint8_t, hash_size>;

inline bool valid_path_len(std::uint8_t path_len) noexcept {
    const unsigned size = (path_len >> 6) + 1u, count = path_len & 63u;
    return size != 4 && size * count <= max_path;
}
inline std::size_t path_bytes(std::uint8_t path_len) noexcept {
    return static_cast<std::size_t>((path_len >> 6) + 1u) * (path_len & 63u);
}

struct Packet {
    std::uint8_t header{};
    std::uint16_t transport[2]{};
    std::uint8_t path_len{};
    std::array<std::uint8_t, max_path> path{};
    std::size_t payload_len{};
    std::array<std::uint8_t, max_payload> payload{};

    std::uint8_t route() const noexcept { return header & 3; }
    std::uint8_t type() const noexcept { return (header >> 2) & 15; }
    std::uint8_t version() const noexcept { return header >> 6; }
    bool has_transport() const noexcept {
        return route() == route_transport_flood || route() == route_transport_direct;
    }
    bool flood() const noexcept {
        return route() == route_flood || route() == route_transport_flood;
    }
    bool direct() const noexcept { return !flood(); }
    std::uint8_t path_count() const noexcept { return path_len & 63; }
    void set(std::uint8_t type, std::uint8_t route) noexcept {
        header = static_cast<std::uint8_t>(((type & 15) << 2) | (route & 3));
    }
};

inline bool parse(const std::uint8_t* in, std::size_t n, Packet& p) noexcept {
    if (!in || n < 2 || n > max_frame) return false;
    p = Packet{};
    std::size_t i = 0;
    p.header = in[i++];
    if (p.has_transport()) {
        if (n < i + 4) return false;
        p.transport[0] = static_cast<std::uint16_t>(in[i] | in[i + 1] << 8);
        p.transport[1] = static_cast<std::uint16_t>(in[i + 2] | in[i + 3] << 8);
        i += 4;
    }
    if (i >= n) return false;
    p.path_len = in[i++];
    if (!valid_path_len(p.path_len)) return false;
    const auto pb = path_bytes(p.path_len);
    if (i + pb >= n) return false;  // a payload must follow
    std::memcpy(p.path.data(), in + i, pb);
    i += pb;
    p.payload_len = n - i;
    if (p.payload_len > max_payload) return false;
    std::memcpy(p.payload.data(), in + i, p.payload_len);
    return true;
}

inline std::size_t serialize(const Packet& p, std::uint8_t* out, std::size_t cap) noexcept {
    if (!out || !valid_path_len(p.path_len) || !p.payload_len || p.payload_len > max_payload)
        return 0;
    const std::size_t pb = path_bytes(p.path_len);
    const std::size_t total = 1 + (p.has_transport() ? 4 : 0) + 1 + pb + p.payload_len;
    if (total > cap || total > max_frame) return 0;
    std::size_t i = 0;
    out[i++] = p.header;
    if (p.has_transport()) {
        for (int k = 0; k < 2; ++k) {
            out[i++] = static_cast<std::uint8_t>(p.transport[k]);
            out[i++] = static_cast<std::uint8_t>(p.transport[k] >> 8);
        }
    }
    out[i++] = p.path_len;
    std::memcpy(out + i, p.path.data(), pb);
    i += pb;
    std::memcpy(out + i, p.payload.data(), p.payload_len);
    return i + p.payload_len;
}

// Duplicate detection key (Packet::calculatePacketHash): SHA-256 over the
// payload type, the path length for TRACE only, and the payload.
inline Hash packet_hash(const Packet& p) noexcept {
    Sha256 h;
    const std::uint8_t t = p.type();
    h.update(&t, 1);
    if (t == type_trace) h.update(&p.path_len, 1);
    h.update(p.payload.data(), p.payload_len);
    const auto d = h.finish();
    Hash out{};
    std::memcpy(out.data(), d.data(), out.size());
    return out;
}

// ---- payload encryption ------------------------------------------------------
// Returns MAC + ciphertext size (2 + n rounded up to 16), 0 if it won't fit.
inline std::size_t encrypt_then_mac(const Secret& secret, std::uint8_t* out, std::size_t cap,
                                    const std::uint8_t* in, std::size_t n) noexcept {
    const std::size_t blocks = (n + block_size - 1) / block_size;
    const std::size_t total = mac_size + blocks * block_size;
    if (!out || !n || total > cap) return 0;
    Aes aes;
    if (!aes.set_key(secret.data(), 16)) return 0;
    for (std::size_t b = 0; b < blocks; ++b) {
        std::uint8_t blk[16]{};
        const std::size_t take = n - b * 16 < 16 ? n - b * 16 : 16;
        std::memcpy(blk, in + b * 16, take);
        aes.encrypt_block(blk, out + mac_size + b * 16);
    }
    const auto mac =
        hmac_sha256(secret.data(), secret.size(), {{out + mac_size, blocks * block_size}});
    out[0] = mac[0];
    out[1] = mac[1];
    return total;
}
// Returns the plaintext size (a multiple of 16, zero padding included), 0 if
// the MAC does not match or the size is wrong.
inline std::size_t mac_then_decrypt(const Secret& secret, std::uint8_t* out, std::size_t cap,
                                    const std::uint8_t* in, std::size_t n) noexcept {
    if (!out || !in || n <= mac_size || (n - mac_size) % block_size) return 0;
    const std::size_t len = n - mac_size;
    if (len > cap) return 0;
    const auto mac = hmac_sha256(secret.data(), secret.size(), {{in + mac_size, len}});
    if (mac[0] != in[0] || mac[1] != in[1]) return 0;
    Aes aes;
    if (!aes.set_key(secret.data(), 16)) return 0;
    for (std::size_t b = 0; b < len; b += 16)
        aes.decrypt_block(in + mac_size + b, out + b);
    return len;
}

// ---- channels ------------------------------------------------------------------
struct Channel {
    Secret secret{};
    std::uint8_t hash{};
    bool set{};
};
// A 16- or 32-byte channel key; the hash byte is SHA-256 of the key bytes.
inline Channel channel_from_key(const std::uint8_t* key, std::size_t n) noexcept {
    Channel c{};
    if (!key || (n != 16 && n != 32)) return c;
    std::memcpy(c.secret.data(), key, n);
    c.hash = Sha256::of(key, n)[0];
    c.set = true;
    return c;
}
// The "Public" channel every MeshCore companion has (PSK izOH6cXN6mrJ5e26oRXNcg==).
inline Channel public_channel() noexcept {
    static constexpr std::uint8_t key[16] = {0x8b, 0x33, 0x87, 0xe9, 0xc5, 0xcd, 0xea, 0x6a,
                                             0xc9, 0xe5, 0xed, 0xba, 0xa1, 0x15, 0xcd, 0x72};
    return channel_from_key(key, sizeof key);
}

// A hashtag channel (v0.1.234): the key is the first 16 bytes of SHA-256 of
// the name with its "#" (docs/companion_protocol.md: "#test" gives
// 9cd8fcf22a47333b591d96a2b848b73f). Anyone who knows the name can read it.
// Names are used exactly as given: "#Test" and "#test" are different channels.
inline Channel hashtag_channel(std::string_view name) noexcept {
    if (name.size() < 2 || name[0] != '#') return Channel{};
    const auto d = Sha256::of(reinterpret_cast<const std::uint8_t*>(name.data()), name.size());
    return channel_from_key(d.data(), 16);
}

// ---- text ------------------------------------------------------------------------
// isValidUtf8TextAndPadding: UTF-8 text without control characters (tab, CR
// and LF allowed), then zero padding; directly after the first NUL one
// "extended attempt" byte (>= 4, not 0xFF) may appear. Returns the text
// length, or -1 when invalid.
inline int text_length(const std::uint8_t* d, std::size_t n) noexcept {
    std::size_t i = 0;
    while (i < n) {
        const auto c = d[i];
        if (c == 0) break;
        std::size_t len = 0;
        if (c < 0x20 && c != '\t' && c != '\n' && c != '\r') return -1;
        if (c <= 0x7f)
            len = 1;
        else if (c >= 0xc2 && c <= 0xdf)
            len = 2;
        else if (c >= 0xe0 && c <= 0xef)
            len = 3;
        else if (c >= 0xf0 && c <= 0xf4)
            len = 4;
        else
            return -1;
        if (i + len > n) return -1;
        for (std::size_t k = 1; k < len; ++k)
            if ((d[i + k] & 0xc0) != 0x80) return -1;
        i += len;
    }
    const auto text = static_cast<int>(i);
    for (std::size_t k = i + 1; k < n; ++k) {
        if (d[k] == 0) continue;
        if (k == i + 1 && d[k] >= 4 && d[k] != 0xff) continue;
        return -1;
    }
    return text;
}

// ---- datagrams ---------------------------------------------------------------------
// dest hash | src hash | MAC + ciphertext (TXT_MSG, REQ, RESPONSE, PATH).
inline bool make_datagram(Packet& p, std::uint8_t type, std::uint8_t dest_hash,
                          std::uint8_t src_hash, const Secret& secret, const std::uint8_t* data,
                          std::size_t n) noexcept {
    p = Packet{};
    p.set(type, route_flood);
    p.payload[0] = dest_hash;
    p.payload[1] = src_hash;
    const auto c = encrypt_then_mac(secret, p.payload.data() + 2, max_payload - 2, data, n);
    if (!c) return false;
    p.payload_len = 2 + c;
    return true;
}

// Direct text body (composeMsgPacket): timestamp LE32, attempt & 3 with
// type 0, the text; attempts above 3 add a NUL and the attempt byte.
// `expected_ack` is what the receiver will send back.
inline std::size_t text_body(std::uint8_t* out, std::uint32_t timestamp, std::uint8_t attempt,
                             std::string_view text, const ed25519::PublicKey& sender,
                             std::uint32_t& expected_ack) noexcept {
    if (text.empty() || text.size() > max_text || (attempt > 3 && text.size() > max_text - 2))
        return 0;
    meshtastic::put32(out, timestamp);  // little-endian
    out[4] = static_cast<std::uint8_t>(attempt & 3);
    std::memcpy(out + 5, text.data(), text.size());
    std::size_t n = 5 + text.size();
    Sha256 h;
    h.update(out, n);
    h.update(sender.data(), sender.size());
    const auto d = h.finish();
    expected_ack = meshtastic::get32(d.data());
    if (attempt > 3) {
        out[n++] = 0;
        out[n++] = attempt;
    }
    return n;
}
// The 4-byte acknowledgement a receiver computes for a plain text body of
// `text_len` bytes from `sender`, read as a little-endian number.
inline std::uint32_t ack_for(const std::uint8_t* body, std::size_t text_len,
                             const ed25519::PublicKey& sender) noexcept {
    Sha256 h;
    h.update(body, 5 + text_len);
    h.update(sender.data(), sender.size());
    return meshtastic::get32(h.finish().data());
}

// Channel text body (sendGroupMessage): timestamp, type 0, "name: text",
// cut to 160 bytes after the name.
inline std::size_t channel_body(std::uint8_t* out, std::uint32_t timestamp, std::string_view name,
                                std::string_view text) noexcept {
    meshtastic::put32(out, timestamp);
    out[4] = txt_plain;
    std::size_t n = 5;
    const std::size_t prefix = name.size() + 2;
    if (prefix >= max_text) return 0;
    std::memcpy(out + n, name.data(), name.size());
    n += name.size();
    out[n++] = ':';
    out[n++] = ' ';
    const std::size_t room = max_text - prefix;
    const std::size_t take = text.size() < room ? text.size() : room;
    std::memcpy(out + n, text.data(), take);
    return n + take;
}

inline bool make_group(Packet& p, const Channel& ch, const std::uint8_t* data,
                       std::size_t n) noexcept {
    p = Packet{};
    p.set(type_grp_txt, route_flood);
    p.payload[0] = ch.hash;
    const auto c = encrypt_then_mac(ch.secret, p.payload.data() + 1, max_payload - 1, data, n);
    if (!c) return false;
    p.payload_len = 1 + c;
    return true;
}

// PATH body: path_len, path, then extra type and extra bytes, or 0xFF and
// four random bytes when there is no extra.
inline std::size_t path_body(std::uint8_t* out, std::size_t cap, std::uint8_t path_len,
                             const std::uint8_t* path, std::uint8_t extra_type,
                             const std::uint8_t* extra, std::size_t extra_len,
                             const std::uint8_t random4[4]) noexcept {
    if (!valid_path_len(path_len)) return 0;
    const auto pb = path_bytes(path_len);
    const std::size_t n = 1 + pb + 1 + (extra_len ? extra_len : 4);
    if (n > cap) return 0;
    std::size_t i = 0;
    out[i++] = path_len;
    std::memcpy(out + i, path, pb);
    i += pb;
    if (extra_len) {
        out[i++] = extra_type;
        std::memcpy(out + i, extra, extra_len);
        i += extra_len;
    } else {
        out[i++] = 0xff;
        std::memcpy(out + i, random4, 4);
        i += 4;
    }
    return i;
}

inline void make_ack(Packet& p, const std::uint8_t* ack, std::size_t n) noexcept {
    p = Packet{};
    p.set(type_ack, route_flood);
    std::memcpy(p.payload.data(), ack, n);
    p.payload_len = n;
}

// Route a built packet: flood (no path yet, 1-byte hashes), or direct along
// a learned out path (forward order; each hop removes itself).
inline void route_flood_way(Packet& p) noexcept {
    p.set(p.type(), route_flood);
    p.path_len = 0;
}
inline bool route_direct_way(Packet& p, std::uint8_t path_len, const std::uint8_t* path) noexcept {
    if (!valid_path_len(path_len)) return false;
    p.set(p.type(), route_direct);
    p.path_len = path_len;
    std::memcpy(p.path.data(), path, path_bytes(path_len));
    return true;
}

// ---- passing packets on (v0.1.248) ------------------------------------------------------
// Which hash of a node comes next on a direct packet, and the sizes: from
// Mesh::onRecvPacket, routeRecvPacket and removeSelfFromPath.
inline std::size_t path_hash_size(const Packet& p) noexcept {
    return (p.path_len >> 6) + 1u;
}
inline bool next_on_path(const Packet& p, const ed25519::PublicKey& self) noexcept {
    return p.path_count() && std::memcmp(p.path.data(), self.data(), path_hash_size(p)) == 0;
}
// This hop is done: its hash leaves the front of the path.
inline void leave_path(Packet& p) noexcept {
    const auto size = path_hash_size(p), rest = path_bytes(p.path_len) - size;
    for (std::size_t i = 0; i < rest; ++i)
        p.path[i] = p.path[i + size];
    --p.path_len;
}
// A flood collects who passed it on. False when the path is full.
inline bool join_path(Packet& p, const ed25519::PublicKey& self) noexcept {
    const auto size = path_hash_size(p), used = path_bytes(p.path_len);
    if (used + size > max_path || p.path_count() == 63) return false;
    std::memcpy(p.path.data() + used, self.data(), size);
    ++p.path_len;
    return true;
}
// A trace asks each hop on a given path to add the signal it heard: tag u32 |
// code u32 | flags (low 2 bits: hash size as a power of two) | the hashes.
// The path bytes carry the signals so far, four per dB.
inline bool next_on_trace(const Packet& p, const ed25519::PublicKey& self) noexcept {
    if (p.payload_len < 9 || p.path_len >= max_path) return false;
    const std::size_t size = std::size_t{1} << (p.payload[8] & 3), at = 9 + p.path_len * size;
    return at + size <= p.payload_len && std::memcmp(p.payload.data() + at, self.data(), size) == 0;
}

// ---- adverts ----------------------------------------------------------------------------
struct Advert {
    ed25519::PublicKey key{};
    std::uint32_t timestamp{};
    std::uint8_t type{};
    bool has_location{};
    std::int32_t lat_e6{}, lon_e6{};
    contacts::Text<31> name{};  // printable ASCII; other characters become '?'
};

// app_data: flags (type in the low 4 bits, then location, two feature words
// and the name as the remainder), at most 32 bytes. Names may not contain
// [ ] \ : , ? * (AdvertDataParser::isValidName, used by the companion UI).
// The advert's app data (flags, then the name without the characters
// companions refuse), at most 32 bytes; returns its size.
inline std::size_t advert_app_data(std::uint8_t* app, std::uint8_t type,
                                   std::string_view name) noexcept {
    std::size_t a = 0;
    app[a++] = type;
    std::size_t take = 0;
    for (const char c : name) {
        if (take == max_advert_data - 1) break;
        if (c == '[' || c == ']' || c == '\\' || c == ':' || c == ',' || c == '?' || c == '*')
            continue;
        app[a + take++] = static_cast<std::uint8_t>(c);
    }
    if (take) {
        app[0] |= advert_name;
        a += take;
    }
    return a;
}
// What the signature covers: public key | timestamp | app data (68 at most).
inline std::size_t advert_signed_part(std::uint8_t* msg, const ed25519::PublicKey& pub,
                                      std::uint32_t timestamp, const std::uint8_t* app,
                                      std::size_t a) noexcept {
    std::memcpy(msg, pub.data(), 32);
    meshtastic::put32(msg + 32, timestamp);
    std::memcpy(msg + 36, app, a);
    return 36 + a;
}
// The advert packet from the signed part and its signature.
inline void assemble_advert(Packet& p, const std::uint8_t* msg, std::size_t n,
                            const ed25519::Signature& sig) noexcept {
    p = Packet{};
    p.set(type_advert, route_flood);
    std::memcpy(p.payload.data(), msg, 36);
    std::memcpy(p.payload.data() + 36, sig.data(), 64);
    std::memcpy(p.payload.data() + 100, msg + 36, n - 36);
    p.payload_len = 100 + (n - 36);
}
inline bool make_advert(Packet& p, const ed25519::PublicKey& pub, const ed25519::PrivateKey& prv,
                        std::uint32_t timestamp, std::uint8_t type,
                        std::string_view name) noexcept {
    std::uint8_t app[max_advert_data];
    const auto a = advert_app_data(app, type, name);
    std::uint8_t msg[32 + 4 + max_advert_data];
    const auto n = advert_signed_part(msg, pub, timestamp, app, a);
    assemble_advert(p, msg, n, ed25519::sign(prv, pub, msg, n));
    return true;
}

// True when the advert is signed by the key it carries.
inline bool genuine_advert(const Packet& p) noexcept {
    if (p.type() != type_advert || p.payload_len < 101) return false;
    ed25519::PublicKey key{};
    std::memcpy(key.data(), p.payload.data(), 32);
    std::uint8_t msg[32 + 4 + max_advert_data];
    const std::size_t an = std::min(p.payload_len - 100, max_advert_data);
    std::memcpy(msg, p.payload.data(), 36);
    std::memcpy(msg + 36, p.payload.data() + 100, an);
    return ed25519::verify(key, msg, 36 + an, p.payload.data() + 36);
}
// Checks the signature; false for a bad signature, missing app data or a
// missing name (the companion ignores adverts without one).
inline bool read_advert(const Packet& p, Advert& out) noexcept {
    if (!genuine_advert(p)) return false;
    out = Advert{};
    std::memcpy(out.key.data(), p.payload.data(), 32);
    out.timestamp = meshtastic::get32(p.payload.data() + 32);
    const std::uint8_t* app = p.payload.data() + 100;
    const std::size_t an = std::min(p.payload_len - 100, max_advert_data);
    const std::uint8_t flags = app[0];
    out.type = flags & 15;
    std::size_t i = 1;
    if (flags & advert_location) {
        if (i + 8 > an) return false;
        out.has_location = true;
        out.lat_e6 = static_cast<std::int32_t>(meshtastic::get32(app + i));
        out.lon_e6 = static_cast<std::int32_t>(meshtastic::get32(app + i + 4));
        i += 8;
    }
    if (flags & advert_feature1) i += 2;
    if (flags & advert_feature2) i += 2;
    if (i > an || !(flags & advert_name) || i == an) return false;
    std::size_t nlen = an - i;
    for (std::size_t k = 0; k < nlen; ++k)
        if (app[i + k] == 0) {
            nlen = k;
            break;
        }
    if (!nlen) return false;
    meshtastic::assign_lossy(out.name, app + i, nlen);
    return true;
}

}  // namespace meshable::mesh::meshcore
