#pragma once
// Join links and NFC tags: one https://meshable.org/join#... link carries a
// network (Meshtastic region, preset, slot, channel name and, only if its
// creator chose so, the channel key) and optionally a contact (who made it
// and how to reach them). Phones open the link in a browser; the Pager reads
// the same link from an NFC tag and joins directly.
//
// Everything after '#' stays in the browser: web servers never receive it.
//
// Payload: 'M' 'J' version flags | TLVs. Unknown TLVs are skipped; a repeated
// or wrongly sized known TLV rejects the payload.
//   1 Meshtastic settings (4): region, preset, slot u16
//   2 channel name (0-11 printable)
//   3 channel key (1 = public default-key index, 16 or 32 = private key)
//   4 contact: id[16], model, Meshtastic node u32, name length, name
//   5 MeshCore settings (10)
//   6 private key withheld (0 bytes): the network has a key not on this tag
//   7 tamper protection (0 bytes): an AES-CCM channel, with TLV 3 only
// Version 2 (v0.1.247) is version 1 plus TLV 7 and only written with it. An
// older device refuses such a link; it would skip an unknown TLV and join a
// network on which it then hears nothing.
#include "card.hpp"
#include "../mesh/meshtastic.hpp"
#include <string_view>

namespace meshable::contacts {

using Channel = mesh::meshtastic::Channel;

struct Join {
    enum class Key : std::uint8_t { public_key, included, withheld };
    MeshtasticSettings meshtastic{};
    MeshCoreSettings meshcore{};
    Channel channel{};
    Key key{Key::public_key};
    bool has_contact{};
    DeviceId id{};
    Model model{};
    std::uint32_t node{};
    Name name{};
    bool has_network() const noexcept { return meshtastic.set(); }
};

inline constexpr std::size_t join_payload_max = 128;
inline constexpr const char* join_url_prefix = "https://meshable.org/join#";

inline std::size_t encode(const Join& j, std::uint8_t* out, std::size_t capacity) noexcept {
    if (!j.has_network() && !j.has_contact) return 0;
    if (!meshtastic::valid(j.meshtastic) || !meshcore::valid(j.meshcore) || !j.channel.valid())
        return 0;
    if (j.key == Join::Key::included && j.channel.public_key()) return 0;
    const bool sealed = j.has_network() && j.channel.aead;
    if (sealed && j.key != Join::Key::included) return 0;
    if (j.has_contact && (is_zero(j.id) || j.name.empty())) return 0;
    Writer w(out, capacity);
    w.u8('M');
    w.u8('J');
    w.u8(sealed ? 2 : 1);
    w.u8(j.has_contact ? 1 : 0);
    if (j.has_network()) {
        w.u8(1);
        w.u8(4);
        w.u8(j.meshtastic.region);
        w.u8(j.meshtastic.preset);
        w.u16(j.meshtastic.slot);
        if (!j.channel.name.empty()) {
            w.u8(2);
            w.u8(static_cast<std::uint8_t>(j.channel.name.size()));
            w.bytes(j.channel.name.chars.data(), j.channel.name.size());
        }
        if (j.key == Join::Key::withheld) {
            w.u8(6);
            w.u8(0);
        } else if (j.key == Join::Key::included) {
            w.u8(3);
            w.u8(j.channel.key_size);
            w.bytes(j.channel.key.data(), j.channel.key_size);
            if (sealed) {
                w.u8(7);
                w.u8(0);
            }
        } else {
            w.u8(3);
            w.u8(1);
            w.u8(j.channel.key_size == 1 ? j.channel.key[0] : 0);
        }
    }
    if (j.meshcore.set()) {
        w.u8(5);
        w.u8(10);
        w.u32(j.meshcore.frequency_khz);
        w.u32(j.meshcore.bandwidth_hz);
        w.u8(j.meshcore.spreading_factor);
        w.u8(j.meshcore.coding_rate);
    }
    if (j.has_contact) {
        w.u8(4);
        w.u8(static_cast<std::uint8_t>(16 + 1 + 4 + 1 + j.name.size()));
        w.bytes(j.id.data(), j.id.size());
        w.u8(static_cast<std::uint8_t>(j.model));
        w.u32(j.node);
        w.u8(static_cast<std::uint8_t>(j.name.size()));
        w.bytes(j.name.chars.data(), j.name.size());
    }
    return w.ok() ? w.size() : 0;
}

inline std::optional<Join> decode_join(const std::uint8_t* data, std::size_t size) noexcept {
    if (!data || size < 4 || size > join_payload_max) return std::nullopt;
    Reader r(data, size);
    std::uint8_t m{}, j{}, version{}, flags{};
    if (!r.u8(m) || !r.u8(j) || m != 'M' || j != 'J' || !r.u8(version) ||
        (version != 1 && version != 2) || !r.u8(flags) || (flags & ~1u))
        return std::nullopt;
    Join out{};
    unsigned seen = 0;
    while (r.remaining()) {
        std::uint8_t tag{}, len{};
        if (!r.u8(tag) || !r.u8(len) || len > r.remaining()) return std::nullopt;
        if (tag >= 1 && tag <= 7) {
            if (seen & (1u << tag)) return std::nullopt;
            seen |= 1u << tag;
        }
        switch (tag) {
            case 1:
                if (len != 4 || !r.u8(out.meshtastic.region) || !r.u8(out.meshtastic.preset) ||
                    !r.u16(out.meshtastic.slot))
                    return std::nullopt;
                break;
            case 2: {
                const auto* p = r.take(len);
                if (!p || len > mesh::meshtastic::channel_name_max || !printable(p, len))
                    return std::nullopt;
                std::memcpy(out.channel.name.chars.data(), p, len);
                break;
            }
            case 3: {
                if (len != 1 && len != 16 && len != 32) return std::nullopt;
                const auto* p = r.take(len);
                if (!p) return std::nullopt;
                out.channel.key = {};
                out.channel.key_size = len;
                std::memcpy(out.channel.key.data(), p, len);
                out.key = len == 1 ? Join::Key::public_key : Join::Key::included;
                break;
            }
            case 4: {
                std::uint8_t model{}, n{};
                if (len < 16 + 1 + 4 + 1 + 1 || !r.bytes(out.id.data(), out.id.size()) ||
                    !r.u8(model) || !r.u32(out.node) || !r.u8(n) || n == 0 || n > name_max ||
                    16u + 1 + 4 + 1 + n != len)
                    return std::nullopt;
                const auto* p = r.take(n);
                if (!p || !printable(p, n) || is_zero(out.id)) return std::nullopt;
                std::memcpy(out.name.chars.data(), p, n);
                out.model = model == 1 || model == 2 ? static_cast<Model>(model) : Model::unknown;
                out.has_contact = true;
                break;
            }
            case 5:
                if (len != 10 || !r.u32(out.meshcore.frequency_khz) ||
                    !r.u32(out.meshcore.bandwidth_hz) || !r.u8(out.meshcore.spreading_factor) ||
                    !r.u8(out.meshcore.coding_rate))
                    return std::nullopt;
                break;
            case 6:
            case 7:
                if (len != 0) return std::nullopt;
                break;
            default:
                if (!r.take(len) && len) return std::nullopt;
                break;
        }
    }
    if ((seen & (1u << 6)) && (seen & (1u << 3))) return std::nullopt;
    if (seen & (1u << 6)) out.key = Join::Key::withheld;
    if (((seen & (1u << 7)) != 0) != (version == 2)) return std::nullopt;
    if (version == 2 && out.key != Join::Key::included) return std::nullopt;
    out.channel.aead = version == 2;
    if (((flags & 1) != 0) != out.has_contact) return std::nullopt;
    if (!out.has_network() && !out.has_contact) return std::nullopt;
    if ((seen & ((1u << 2) | (1u << 3) | (1u << 6))) && !out.has_network()) return std::nullopt;
    if (!meshtastic::valid(out.meshtastic) || !meshcore::valid(out.meshcore)) return std::nullopt;
    return out;
}

// ---- base64url (RFC 4648 section 5, no padding) ------------------------------
inline std::size_t base64url(const std::uint8_t* in, std::size_t n, char* out,
                             std::size_t cap) noexcept {
    static constexpr char alphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    const std::size_t need = (n * 4 + 2) / 3;
    if (cap < need + 1) return 0;
    std::size_t k = 0;
    for (std::size_t i = 0; i < n; i += 3) {
        const std::uint32_t v = std::uint32_t{in[i]} << 16 |
                                (i + 1 < n ? std::uint32_t{in[i + 1]} << 8 : 0) |
                                (i + 2 < n ? in[i + 2] : 0u);
        out[k++] = alphabet[(v >> 18) & 63];
        out[k++] = alphabet[(v >> 12) & 63];
        if (i + 1 < n) out[k++] = alphabet[(v >> 6) & 63];
        if (i + 2 < n) out[k++] = alphabet[v & 63];
    }
    out[k] = 0;
    return k;
}
inline std::size_t unbase64url(std::string_view in, std::uint8_t* out, std::size_t cap) noexcept {
    auto value = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '-' || c == '+') return 62;
        if (c == '_' || c == '/') return 63;
        return -1;
    };
    while (!in.empty() && in.back() == '=')
        in.remove_suffix(1);
    if (in.size() % 4 == 1) return 0;
    std::size_t k = 0;
    std::uint32_t acc = 0;
    unsigned bits = 0;
    for (const char c : in) {
        const int v = value(c);
        if (v < 0) return 0;
        acc = (acc << 6) | static_cast<std::uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (k == cap) return 0;
            out[k++] = static_cast<std::uint8_t>(acc >> bits);
        }
    }
    return k;
}

// ---- links ------------------------------------------------------------------
inline std::size_t join_url(const Join& j, char* out, std::size_t cap) noexcept {
    std::uint8_t payload[join_payload_max];
    const auto n = encode(j, payload, sizeof payload);
    const auto prefix = std::strlen(join_url_prefix);
    if (!n || cap <= prefix) return 0;
    std::memcpy(out, join_url_prefix, prefix);
    const auto b = base64url(payload, n, out + prefix, cap - prefix);
    return b ? prefix + b : 0;
}

// Accepts the link with or without scheme or "www.", and "/join/#".
inline std::optional<Join> parse_join_url(std::string_view url) noexcept {
    for (const std::string_view scheme : {"https://", "http://"})
        if (url.substr(0, scheme.size()) == scheme) {
            url.remove_prefix(scheme.size());
            break;
        }
    if (url.substr(0, 4) == "www.") url.remove_prefix(4);
    bool matched = false;
    for (const std::string_view host : {"meshable.org/join#", "meshable.org/join/#"})
        if (url.substr(0, host.size()) == host) {
            url.remove_prefix(host.size());
            matched = true;
            break;
        }
    if (!matched || url.empty()) return std::nullopt;
    std::uint8_t payload[join_payload_max];
    const auto n = unbase64url(url, payload, sizeof payload);
    return n ? decode_join(payload, n) : std::nullopt;
}

// ---- NFC: NDEF URI record inside an NFC Forum Type 2 tag (NTAG21x) ----------
inline constexpr std::uint8_t ndef_https = 0x04;  // URI identifier code for "https://"

// One short URI record (MB, ME, SR, TNF well-known, type "U").
inline std::size_t ndef_uri(std::string_view url, std::uint8_t* out, std::size_t cap) noexcept {
    std::uint8_t code = 0;
    if (url.substr(0, 8) == "https://") {
        code = ndef_https;
        url.remove_prefix(8);
    }
    const std::size_t payload = 1 + url.size();
    if (payload > 255 || cap < 4 + payload) return 0;
    out[0] = 0xd1;
    out[1] = 1;
    out[2] = static_cast<std::uint8_t>(payload);
    out[3] = 'U';
    out[4] = code;
    std::memcpy(out + 5, url.data(), url.size());
    return 4 + payload;
}

// The URL of the first URI record of an NDEF message, written into `out`.
inline std::size_t ndef_first_uri(const std::uint8_t* msg, std::size_t n, char* out,
                                  std::size_t cap) noexcept {
    std::size_t at = 0;
    while (at + 3 <= n) {
        const std::uint8_t h = msg[at];
        const bool sr = h & 0x10, il = h & 0x08;
        const std::uint8_t tnf = h & 0x07;
        std::size_t p = at + 1;
        const std::size_t type_len = msg[p++];
        std::size_t payload_len = 0;
        if (sr) {
            if (p >= n) return 0;
            payload_len = msg[p++];
        } else {
            if (p + 4 > n) return 0;
            payload_len = std::size_t{msg[p]} << 24 | std::size_t{msg[p + 1]} << 16 |
                          std::size_t{msg[p + 2]} << 8 | msg[p + 3];
            p += 4;
        }
        std::size_t id_len = 0;
        if (il) {
            if (p >= n) return 0;
            id_len = msg[p++];
        }
        if (p + type_len + id_len > n || payload_len > n - p - type_len - id_len) return 0;
        const std::uint8_t* type = msg + p;
        const std::uint8_t* payload = type + type_len + id_len;
        if (tnf == 1 && type_len == 1 && type[0] == 'U' && payload_len >= 1) {
            static constexpr const char* prefixes[] = {"", "http://www.", "https://www.", "http://",
                                                       "https://"};
            const char* prefix = payload[0] < 5 ? prefixes[payload[0]] : "";
            const auto pl = std::strlen(prefix), rest = payload_len - 1;
            if (pl + rest + 1 > cap) return 0;
            std::memcpy(out, prefix, pl);
            std::memcpy(out + pl, payload + 1, rest);
            out[pl + rest] = 0;
            for (std::size_t i = 0; i < pl + rest; ++i)
                if (static_cast<unsigned char>(out[i]) < 32 ||
                    static_cast<unsigned char>(out[i]) > 126)
                    return 0;
            return pl + rest;
        }
        if (h & 0x40) return 0;  // message end without a URI record
        at = p + type_len + id_len + payload_len;
    }
    return 0;
}

// Type 2 tag data area (from page 4): NDEF TLV then terminator, padded to
// whole 4-byte pages. Returns bytes to write (a multiple of 4).
inline std::size_t type2_image(const std::uint8_t* ndef, std::size_t n, std::uint8_t* out,
                               std::size_t cap) noexcept {
    if (n > 0xfffe) return 0;  // checked first, so the sums below cannot wrap
    const std::size_t header = n < 0xff ? 2 : 4;
    std::size_t total = header + n + 1;
    total = (total + 3) & ~std::size_t{3};
    if (total > cap) return 0;
    std::memset(out, 0, total);
    out[0] = 0x03;
    if (header == 2) {
        out[1] = static_cast<std::uint8_t>(n);
    } else {
        out[1] = 0xff;
        out[2] = static_cast<std::uint8_t>(n >> 8);
        out[3] = static_cast<std::uint8_t>(n);
    }
    std::memcpy(out + header, ndef, n);
    out[header + n] = 0xfe;
    return total;
}

// Finds the NDEF message in a Type 2 data area (bytes from page 4).
inline bool type2_ndef(const std::uint8_t* area, std::size_t n, const std::uint8_t*& msg,
                       std::size_t& len) noexcept {
    std::size_t at = 0;
    while (at < n) {
        const std::uint8_t t = area[at++];
        if (t == 0x00) continue;
        if (t == 0xfe) return false;
        if (at >= n) return false;
        std::size_t l = area[at++];
        if (l == 0xff) {
            if (at + 2 > n) return false;
            l = std::size_t{area[at]} << 8 | area[at + 1];
            at += 2;
        }
        if (l > n - at) return false;
        if (t == 0x03) {
            msg = area + at;
            len = l;
            return true;
        }
        at += l;  // lock / memory control / proprietary TLVs
    }
    return false;
}

// Usable data-area bytes announced by a Type 2 capability container (page 3).
inline std::size_t type2_capacity(const std::uint8_t cc[4]) noexcept {
    return cc[0] == 0xe1 ? std::size_t{cc[2]} * 8 : 0;
}

}  // namespace meshable::contacts
