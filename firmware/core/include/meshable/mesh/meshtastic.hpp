#pragma once
// Meshtastic over-the-air facts and codecs: per-region radio limits, modem
// presets, frequency slots, channel keys and hashes, the 16-byte packet
// header, AES-CTR channel encryption and the few protobuf messages Meshable
// needs (text, node info, routing acknowledgement).
//
// Facts only, transcribed from meshtastic/firmware 555ebe41 (2026-12-19):
// src/mesh/RadioInterface.{h,cpp}, MeshRadio.h, Channels.{h,cpp},
// CryptoEngine.cpp, DisplayFormatters.cpp; field numbers from
// meshtastic/protobufs (mesh.proto, portnums.proto). No Meshtastic code is
// copied. Channels exist in both kinds: AES-CTR, which every firmware reads,
// and AES-CCM ("AEAD", firmware 2.8.1+), which also refuses altered messages.
//
// PKI direct messages (v0.1.222): X25519 between the two nodes' keys, the
// AES-256 key is SHA-256 of the shared secret, AES-256-CCM with an 8-byte tag
// and a 13-byte nonce = packet id (LE) | extra nonce (LE) | sender (LE) | 0;
// the frame is header (channel hash 0) | ciphertext | tag | extra nonce (LE).
// Sources: meshtastic/firmware .github/copilot-instructions.md (develop),
// meshtastic-sdk docs/protocol.md section 10; checked against Python
// `cryptography` and the official `meshtastic` protobuf package.
#include "meshable/base/bytes.hpp"
#include "aes.hpp"
#include "ccm.hpp"
#include "sha2.hpp"
#include "x25519.hpp"
#include "../contacts/radio_settings.hpp"
#include "../place/meeting.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>

namespace meshable::mesh::meshtastic {

using contacts::MeshtasticSettings;
namespace mt = contacts::meshtastic;

inline constexpr std::uint32_t broadcast = 0xffffffffu;
inline constexpr std::size_t header_size = 16, max_frame = 255,
                             max_payload = max_frame - header_size;
inline constexpr std::uint8_t sync_word = 0x2b;
inline constexpr std::uint8_t default_hop_limit = 3;
// Port numbers.
inline constexpr std::uint32_t port_text = 1, port_position = 3, port_nodeinfo = 4,
                               port_routing = 5, port_waypoint = 8;
// Device roles and hardware models announced in node info.
inline constexpr std::uint32_t role_client = 0;  // repeats packets (relay on)
inline constexpr std::uint32_t role_client_mute = 1;
inline constexpr std::uint32_t hw_t_deck = 50, hw_t_lora_pager = 103, hw_private = 255;

// ---- regions ----------------------------------------------------------------
struct RegionRadio {
    std::uint8_t code;
    std::uint16_t duty_permille;  // allowed transmit time per hour, 1000 = 100 %
    std::int8_t power_dbm;        // regulatory ceiling before hardware limits
    std::uint32_t spacing_hz, padding_hz;
    std::uint16_t override_slot;  // 1-based slot used when none is chosen; 0 = hash
    bool wide;                    // 2.4 GHz LoRa
};

inline constexpr std::array<RegionRadio, 34> region_radio{{
    {1, 1000, 30, 0, 0, 0, false},          // US
    {2, 100, 10, 0, 0, 0, false},           // EU_433
    {3, 100, 27, 0, 0, 0, false},           // EU_868
    {29, 25, 27, 400000, 37500, 0, false},  // EU_866 (lite profile)
    {32, 100, 27, 0, 10400, 1, false},      // EU_N_868 (narrow profile)
    {4, 1000, 19, 0, 0, 0, false},          // CN
    {5, 1000, 13, 0, 0, 0, false},          // JP
    {6, 1000, 30, 0, 0, 0, false},          // ANZ
    {22, 1000, 14, 0, 0, 0, false},         // ANZ_433
    {9, 1000, 20, 0, 0, 0, false},          // RU
    {7, 1000, 23, 0, 0, 0, false},          // KR
    {8, 1000, 27, 0, 0, 0, false},          // TW
    {10, 1000, 30, 0, 0, 0, false},         // IN
    {11, 1000, 36, 0, 0, 0, false},         // NZ_865
    {12, 100, 27, 0, 0, 0, false},          // TH
    {14, 100, 10, 0, 0, 0, false},          // UA_433
    {16, 1000, 20, 0, 0, 0, false},         // MY_433
    {17, 1000, 27, 0, 0, 0, false},         // MY_919
    {18, 1000, 20, 0, 0, 0, false},         // SG_923
    {19, 1000, 10, 0, 0, 0, false},         // PH_433
    {20, 1000, 14, 0, 0, 0, false},         // PH_868
    {21, 1000, 24, 0, 0, 0, false},         // PH_915
    {23, 1000, 10, 0, 0, 0, false},         // KZ_433
    {24, 1000, 30, 0, 0, 0, false},         // KZ_863
    {25, 1000, 30, 0, 0, 0, false},         // NP_865
    {26, 1000, 30, 0, 0, 0, false},         // BR_902
    {13, 1000, 10, 0, 0, 0, true},          // LORA_24
    {27, 1000, 30, 0, 2200, 26, false},     // ITU1_2M
    {28, 1000, 30, 0, 2200, 51, false},     // ITU2_2M
    {33, 1000, 30, 0, 2200, 33, false},     // ITU3_2M
    {37, 1000, 30, 0, 18750, 37, false},    // ITU2_125CM
    {34, 1000, 30, 0, 18750, 37, false},    // ITU1_70CM
    {35, 1000, 30, 0, 18750, 137, false},   // ITU2_70CM
    {36, 1000, 30, 0, 18750, 37, false},    // ITU3_70CM
}};

inline const RegionRadio* radio_facts(std::uint8_t code) noexcept {
    for (const auto& r : region_radio)
        if (r.code == code) return &r;
    return nullptr;
}

// ---- modem presets ----------------------------------------------------------
struct Modem {
    std::uint32_t bandwidth_hz;
    std::uint8_t spreading_factor, coding_rate;  // coding rate 5..8 means 4/5..4/8
};

inline Modem modem(std::uint8_t preset, bool wide) noexcept {
    switch (preset) {
        case mt::short_turbo:
            return {wide ? 1625000u : 500000u, 7, 5};
        case mt::short_fast:
            return {wide ? 812500u : 250000u, 7, 5};
        case mt::short_slow:
            return {wide ? 812500u : 250000u, 8, 5};
        case mt::medium_fast:
            return {wide ? 812500u : 250000u, 9, 5};
        case mt::medium_slow:
            return {wide ? 812500u : 250000u, 10, 5};
        case mt::medium_turbo:
            return {wide ? 1625000u : 500000u, 9, 5};
        case mt::long_turbo:
            return {wide ? 1625000u : 500000u, 11, 8};
        case mt::long_moderate:
            return {wide ? 406250u : 125000u, 11, 8};
        case mt::long_slow:
            return {wide ? 406250u : 125000u, 12, 8};
        case mt::lite_fast:
            return {125000, 9, 5};
        case mt::lite_slow:
            return {125000, 10, 5};
        case mt::narrow_fast:
            return {62500, 7, 6};
        case mt::narrow_slow:
            return {62500, 8, 6};
        case mt::tiny_fast:
            return {15600, 7, 5};
        case mt::tiny_slow:
            return {15600, 8, 6};
        default:
            return {wide ? 812500u : 250000u, 11, 5};  // LONG_FAST
    }
}

// Name Meshtastic uses for the default (blank) channel of a preset.
inline const char* preset_channel_name(std::uint8_t preset) noexcept {
    switch (preset) {
        case mt::short_turbo:
            return "ShortTurbo";
        case mt::short_slow:
            return "ShortSlow";
        case mt::short_fast:
            return "ShortFast";
        case mt::medium_slow:
            return "MediumSlow";
        case mt::medium_fast:
            return "MediumFast";
        case mt::medium_turbo:
            return "MediumTurbo";
        case mt::long_slow:
            return "LongSlow";
        case mt::long_fast:
            return "LongFast";
        case mt::long_turbo:
            return "LongTurbo";
        case mt::long_moderate:
            return "LongMod";
        case mt::lite_fast:
            return "LiteFast";
        case mt::lite_slow:
            return "LiteSlow";
        case mt::narrow_fast:
            return "NarrowFast";
        case mt::narrow_slow:
            return "NarrowSlow";
        case mt::tiny_fast:
            return "TinyFast";
        case mt::tiny_slow:
            return "TinySlow";
        default:
            return "Invalid";
    }
}

// djb2, as used for the default frequency slot.
inline std::uint32_t djb2(const char* s) noexcept {
    std::uint32_t h = 5381;
    for (; s && *s; ++s)
        h = h * 33u + static_cast<unsigned char>(*s);
    return h;
}

// ---- channels ---------------------------------------------------------------
inline constexpr std::size_t channel_name_max = 11;
inline constexpr std::array<std::uint8_t, 16> default_key{
    0xd4, 0xf1, 0xbb, 0x3a, 0x20, 0x29, 0x07, 0x59, 0xf0, 0xbc, 0xff, 0xab, 0xcf, 0x4e, 0x69, 0x01};

// A channel as configured: name (blank = the preset's name) and the stored
// key: 0 bytes = no encryption, 1 byte = index into the default-key family
// (1 = the well-known public key), 16 or 32 bytes = AES-128/256.
struct Channel {
    contacts::Text<channel_name_max> name{};
    std::uint8_t key_size{1};
    std::array<std::uint8_t, 32> key{1};
    // Tamper protection: an AES-CCM ("AEAD") channel, firmware 2.8.1+. What
    // was altered, or written without the key, is refused; nodes with the
    // setting off cannot read it. Chosen on the device since v0.1.247, only
    // together with a private key.
    bool aead{};
    bool operator==(const Channel& o) const noexcept {
        return name == o.name && key_size == o.key_size && aead == o.aead &&
               std::memcmp(key.data(), o.key.data(), key_size) == 0;
    }
    bool operator!=(const Channel& o) const noexcept { return !(*this == o); }
    bool valid() const noexcept {
        return key_size == 0 || key_size == 1 || key_size == 16 || key_size == 32;
    }
    // The well-known default key: anyone with the same preset can read it.
    bool public_key() const noexcept { return key_size == 0 || key_size == 1; }
};

struct Key {
    std::uint8_t size{};  // 0 = no encryption
    std::array<std::uint8_t, 32> bytes{};
};

inline Key expand(const Channel& c) noexcept {
    Key k{};
    if (c.key_size == 1) {
        if (c.key[0] == 0) return k;
        k.size = 16;
        std::memcpy(k.bytes.data(), default_key.data(), 16);
        k.bytes[15] = static_cast<std::uint8_t>(k.bytes[15] + c.key[0] - 1);
        return k;
    }
    if (c.key_size == 0) return k;
    std::memcpy(k.bytes.data(), c.key.data(), c.key_size);
    k.size = c.key_size <= 16 ? 16 : 32;  // short keys are zero padded
    return k;
}

inline const char* effective_name(const Channel& c, std::uint8_t preset) noexcept {
    return c.name.empty() ? preset_channel_name(preset) : c.name.chars.data();
}

inline std::uint8_t xor_hash(const std::uint8_t* p, std::size_t n) noexcept {
    std::uint8_t h = 0;
    for (std::size_t i = 0; i < n; ++i)
        h ^= p[i];
    return h;
}
inline std::uint8_t channel_hash(const Channel& c, std::uint8_t preset) noexcept {
    const char* name = effective_name(c, preset);
    const auto k = expand(c);
    const auto h = static_cast<std::uint8_t>(
        xor_hash(reinterpret_cast<const std::uint8_t*>(name), std::strlen(name)) ^
        xor_hash(k.bytes.data(), k.size));
    // AEAD channels get their own hash (stock Channels.cpp: hash ^ 0xAE), so
    // nodes with the setting off never try to read them.
    return c.aead && k.size ? static_cast<std::uint8_t>(h ^ 0xae) : h;
}

// ---- radio parameters -------------------------------------------------------
struct LoRaParams {
    std::uint32_t frequency_hz{}, bandwidth_hz{};
    std::uint8_t spreading_factor{}, coding_rate{};
    std::uint16_t preamble{16};
    std::uint8_t sync_word{meshtastic::sync_word};
    std::int8_t power_dbm{};
    bool wide{}, low_data_rate{};
    std::uint16_t duty_permille{1000};
    std::uint16_t slot{};  // 1-based slot actually used
    bool operator==(const LoRaParams& o) const noexcept {
        return frequency_hz == o.frequency_hz && bandwidth_hz == o.bandwidth_hz &&
               spreading_factor == o.spreading_factor && coding_rate == o.coding_rate &&
               preamble == o.preamble && sync_word == o.sync_word && power_dbm == o.power_dbm;
    }
};

inline std::uint32_t slot_count(const mt::Region& r, const RegionRadio& f,
                                std::uint32_t bw_hz) noexcept {
    const std::uint64_t width = std::uint64_t{f.spacing_hz} + 2u * f.padding_hz + bw_hz;
    const std::uint64_t span = (std::uint64_t{r.upper_khz} - r.lower_khz) * 1000u + f.spacing_hz;
    return width ? static_cast<std::uint32_t>((span + width / 2) / width) : 0;  // round()
}

// Frequency and modem for these settings on this channel. Empty when the
// settings are not set or not valid.
inline std::optional<LoRaParams> params(const MeshtasticSettings& s, const Channel& c) noexcept {
    if (!s.set() || !mt::valid(s) || !c.valid()) return std::nullopt;
    const auto* r = mt::region(s.region);
    const auto* f = radio_facts(s.region);
    if (!r || !f) return std::nullopt;
    const auto m = modem(s.preset, f->wide);
    const auto slots = slot_count(*r, *f, m.bandwidth_hz);
    if (!slots) return std::nullopt;
    std::uint32_t slot = 0;
    if (s.slot >= 1 && s.slot <= slots)
        slot = s.slot;
    else if (f->override_slot >= 1 && f->override_slot <= slots)
        slot = f->override_slot;
    else
        slot = djb2(effective_name(c, s.preset)) % slots + 1;
    const std::uint64_t width = std::uint64_t{f->spacing_hz} + 2u * f->padding_hz + m.bandwidth_hz;
    LoRaParams p{};
    p.frequency_hz =
        static_cast<std::uint32_t>(std::uint64_t{r->lower_khz} * 1000u + m.bandwidth_hz / 2 +
                                   f->padding_hz + (slot - 1) * width);
    p.bandwidth_hz = m.bandwidth_hz;
    p.spreading_factor = m.spreading_factor;
    p.coding_rate = m.coding_rate;
    p.preamble = f->wide ? 12 : 16;
    p.power_dbm = f->power_dbm;
    p.wide = f->wide;
    // Low data rate optimisation when one symbol lasts 16 ms or longer.
    p.low_data_rate = (1000000ull << m.spreading_factor) / m.bandwidth_hz >= 16000;
    p.duty_permille = f->duty_permille;
    p.slot = static_cast<std::uint16_t>(slot);
    return p;
}

// Time on air of one explicit-header LoRa frame with CRC, in microseconds.
inline std::uint64_t airtime_us(const LoRaParams& p, std::size_t bytes) noexcept {
    if (!p.bandwidth_hz || !p.spreading_factor) return 0;
    const std::int64_t sf = p.spreading_factor, de = p.low_data_rate ? 1 : 0;
    const std::int64_t num = 8 * static_cast<std::int64_t>(bytes) - 4 * sf + 28 + 16;
    const std::int64_t den = 4 * (sf - 2 * de);
    std::int64_t symbols = 8;
    if (num > 0 && den > 0) symbols += ((num + den - 1) / den) * p.coding_rate;
    const std::uint64_t symbol_ns = (1000000000ull << sf) / p.bandwidth_hz;
    const std::uint64_t preamble_ns = symbol_ns * (4u * p.preamble + 17u) / 4u;  // n + 4.25
    return (preamble_ns + symbol_ns * static_cast<std::uint64_t>(symbols)) / 1000u;
}

// ---- header -----------------------------------------------------------------
struct Header {
    std::uint32_t to{}, from{}, id{};
    std::uint8_t flags{}, channel{}, next_hop{}, relay{};
    std::uint8_t hop_limit() const noexcept { return flags & 0x07; }
    bool want_ack() const noexcept { return flags & 0x08; }
    bool via_mqtt() const noexcept { return flags & 0x10; }
    // Heard from the sender itself: no hop used up. False when not known
    // (firmware before 2.3 does not say where the count started).
    bool direct() const noexcept { return hop_start() && hop_start() == hop_limit(); }
    std::uint8_t hop_start() const noexcept { return flags >> 5; }
    // How many devices passed it on before us; -1 when not known.
    int hops_used() const noexcept {
        return hop_start() && hop_start() >= hop_limit() ? hop_start() - hop_limit() : -1;
    }
};
inline std::uint8_t flags(std::uint8_t hop_limit, bool want_ack) noexcept {
    return static_cast<std::uint8_t>((hop_limit & 7) | (want_ack ? 0x08 : 0) |
                                     ((hop_limit & 7) << 5));
}
inline void put_header(const Header& h, std::uint8_t* out) noexcept {
    base::put_little32(out, h.to);
    base::put_little32(out + 4, h.from);
    base::put_little32(out + 8, h.id);
    out[12] = h.flags;
    out[13] = h.channel;
    out[14] = h.next_hop;
    out[15] = h.relay;
}
inline Header get_header(const std::uint8_t* in) noexcept {
    return Header{base::little32(in),
                  base::little32(in + 4),
                  base::little32(in + 8),
                  in[12],
                  in[13],
                  in[14],
                  in[15]};
}

// Nonce: packet id (LE) | 4 zero bytes | sender node (LE) | 4 zero bytes,
// then AES-CTR with the expanded channel key. Same call decrypts.
inline bool crypt(const Key& key, std::uint32_t from, std::uint32_t id, std::uint8_t* data,
                  std::size_t size) noexcept {
    if (!key.size) return true;
    Aes aes;
    if (!aes.set_key(key.bytes.data(), key.size)) return false;
    std::uint8_t nonce[16]{};
    base::put_little32(nonce, id);
    base::put_little32(nonce + 8, from);
    return aes.ctr(nonce, data, size);
}

// ---- protobuf ---------------------------------------------------------------
class ProtoWriter {
public:
    ProtoWriter(std::uint8_t* out, std::size_t capacity) noexcept : out_(out), cap_(capacity) {}
    void varint(std::uint64_t v) noexcept {
        do {
            byte(static_cast<std::uint8_t>((v & 0x7f) | (v > 0x7f ? 0x80 : 0)));
            v >>= 7;
        } while (v);
    }
    void tag(unsigned field, unsigned wire) noexcept { varint((field << 3) | wire); }
    void field_varint(unsigned field, std::uint64_t v) noexcept {
        tag(field, 0);
        varint(v);
    }
    void field_bytes(unsigned field, const void* data, std::size_t n) noexcept {
        tag(field, 2);
        varint(n);
        const auto* p = static_cast<const std::uint8_t*>(data);
        for (std::size_t i = 0; i < n; ++i)
            byte(p[i]);
    }
    void field_fixed32(unsigned field, std::uint32_t v) noexcept {
        tag(field, 5);
        std::uint8_t b[4];
        base::put_little32(b, v);
        for (const auto x : b)
            byte(x);
    }
    bool ok() const noexcept { return ok_; }
    std::size_t size() const noexcept { return n_; }

private:
    void byte(std::uint8_t b) noexcept {
        if (n_ < cap_)
            out_[n_++] = b;
        else
            ok_ = false;
    }
    std::uint8_t* out_;
    std::size_t cap_, n_{};
    bool ok_{true};
};

class ProtoReader {
public:
    ProtoReader(const std::uint8_t* data, std::size_t size) noexcept
        : begin_(data), p_(data), end_(data + size) {}
    // Bytes consumed so far.
    std::size_t position() const noexcept { return static_cast<std::size_t>(p_ - begin_); }
    // Next field; false at the end or on malformed input (check bad()).
    bool next(unsigned& field, unsigned& wire) noexcept {
        if (p_ == end_) return false;
        std::uint64_t key = 0;
        if (!varint(key) || (key >> 3) == 0 || (key >> 3) > 0xffff) return fail();
        field = static_cast<unsigned>(key >> 3);
        wire = static_cast<unsigned>(key & 7);
        return true;
    }
    bool varint(std::uint64_t& v) noexcept {
        v = 0;
        for (unsigned shift = 0; shift < 64; shift += 7) {
            if (p_ == end_) return fail();
            const std::uint8_t b = *p_++;
            v |= std::uint64_t{b & 0x7fu} << shift;
            if (!(b & 0x80)) return true;
        }
        return fail();
    }
    bool bytes(const std::uint8_t*& data, std::size_t& n) noexcept {
        std::uint64_t len = 0;
        if (!varint(len) || len > static_cast<std::uint64_t>(end_ - p_)) return fail();
        data = p_;
        n = static_cast<std::size_t>(len);
        p_ += n;
        return true;
    }
    bool fixed32(std::uint32_t& v) noexcept {
        if (end_ - p_ < 4) return fail();
        v = base::little32(p_);
        p_ += 4;
        return true;
    }
    bool skip(unsigned wire) noexcept {
        std::uint64_t v = 0;
        const std::uint8_t* d = nullptr;
        std::size_t n = 0;
        switch (wire) {
            case 0:
                return varint(v);
            case 1:
                if (end_ - p_ < 8) return fail();
                p_ += 8;
                return true;
            case 2:
                return bytes(d, n);
            case 5:
                if (end_ - p_ < 4) return fail();
                p_ += 4;
                return true;
            default:
                return fail();
        }
    }
    bool bad() const noexcept { return bad_; }

private:
    bool fail() noexcept {
        bad_ = true;
        p_ = end_;
        return false;
    }
    const std::uint8_t* begin_;
    const std::uint8_t* p_;
    const std::uint8_t* end_;
    bool bad_{};
};

// meshtastic.Data, the decrypted payload of a channel packet.
struct Data {
    std::uint32_t portnum{};
    const std::uint8_t* payload{};
    std::size_t payload_size{};
    std::uint32_t request_id{}, reply_id{}, emoji{};
    bool want_response{};
    std::uint32_t bitfield{};  // field 9: bit 0 ok to MQTT, bit 1 want response
};

// Bytes encode_data writes for `d` (no buffer needed).
inline std::size_t data_size(const Data& d) noexcept {
    auto varint = [](std::uint64_t v) noexcept {
        std::size_t n = 1;
        while (v >= 0x80) {
            v >>= 7;
            ++n;
        }
        return n;
    };
    std::size_t n = 1 + varint(d.portnum);
    if (d.payload_size || d.portnum == port_routing)
        n += 1 + varint(d.payload_size) + d.payload_size;
    if (d.want_response) n += 2;
    if (d.request_id) n += 5;
    if (d.bitfield) n += 1 + varint(d.bitfield);
    return n;
}
inline std::size_t encode_data(const Data& d, std::uint8_t* out, std::size_t cap) noexcept {
    ProtoWriter w(out, cap);
    w.field_varint(1, d.portnum);
    if (d.payload_size || d.portnum == port_routing) w.field_bytes(2, d.payload, d.payload_size);
    if (d.want_response) w.field_varint(3, 1);
    if (d.request_id) w.field_fixed32(6, d.request_id);
    if (d.bitfield) w.field_varint(9, d.bitfield);  // only in what we pass on
    return w.ok() ? w.size() : 0;
}

inline std::optional<Data> decode_data(const std::uint8_t* in, std::size_t n) noexcept {
    ProtoReader r(in, n);
    Data d{};
    unsigned field = 0, wire = 0;
    bool has_port = false;
    while (r.next(field, wire)) {
        std::uint64_t v = 0;
        if (field == 1 && wire == 0) {
            if (!r.varint(v)) break;
            d.portnum = static_cast<std::uint32_t>(v);
            has_port = true;
        } else if (field == 2 && wire == 2) {
            if (!r.bytes(d.payload, d.payload_size)) break;
        } else if (field == 3 && wire == 0) {
            if (!r.varint(v)) break;
            d.want_response = v != 0;
        } else if (field == 6 && wire == 5) {
            if (!r.fixed32(d.request_id)) break;
        } else if (field == 7 && wire == 5) {
            if (!r.fixed32(d.reply_id)) break;
        } else if (field == 8 && wire == 5) {
            if (!r.fixed32(d.emoji)) break;
        } else if (field == 9 && wire == 0) {
            if (!r.varint(v)) break;
            d.bitfield = static_cast<std::uint32_t>(v);
            if (d.bitfield & 2) d.want_response = true;  // newer firmware sends it here
        } else if (!r.skip(wire)) {
            break;
        }
    }
    if (r.bad() || !has_port) return std::nullopt;
    return d;
}

// meshtastic.User (node info).
inline constexpr std::size_t long_name_max = 39, short_name_max = 4;
struct User {
    char id[10]{};  // "!xxxxxxxx"
    contacts::Text<long_name_max> long_name{};
    contacts::Text<short_name_max> short_name{};
    std::uint32_t hw_model{}, role{};
    bool has_public_key{};  // field 8: X25519 public key, exactly 32 bytes
    std::array<std::uint8_t, 32> public_key{};
};

inline void node_id(std::uint32_t node, char out[10]) noexcept {
    static constexpr char hex[] = "0123456789abcdef";
    out[0] = '!';
    for (unsigned i = 0; i < 8; ++i)
        out[1 + i] = hex[(node >> (28 - 4 * i)) & 0xf];
    out[9] = 0;
}

inline std::size_t encode_user(const User& u, std::uint8_t* out, std::size_t cap) noexcept {
    ProtoWriter w(out, cap);
    w.field_bytes(1, u.id, std::strlen(u.id));
    w.field_bytes(2, u.long_name.chars.data(), u.long_name.size());
    w.field_bytes(3, u.short_name.chars.data(), u.short_name.size());
    if (u.hw_model) w.field_varint(5, u.hw_model);
    if (u.role) w.field_varint(7, u.role);
    if (u.has_public_key) w.field_bytes(8, u.public_key.data(), u.public_key.size());
    return w.ok() ? w.size() : 0;
}

// Printable ASCII only; other characters (such as emoji in names) become '?'.
template <std::size_t N>
inline void assign_lossy(contacts::Text<N>& t, const std::uint8_t* p, std::size_t n) noexcept {
    t = contacts::Text<N>{};
    std::size_t k = 0;
    for (std::size_t i = 0; i < n && k < N; ++i) {
        const auto c = p[i];
        if (c >= 0x80) {
            while (i + 1 < n && (p[i + 1] & 0xc0) == 0x80)
                ++i;  // one '?' per UTF-8 character
            t.chars[k++] = '?';
        } else {
            t.chars[k++] = c >= 32 && c < 127 ? static_cast<char>(c) : '?';
        }
    }
}

inline std::optional<User> decode_user(const std::uint8_t* in, std::size_t n) noexcept {
    ProtoReader r(in, n);
    User u{};
    unsigned field = 0, wire = 0;
    while (r.next(field, wire)) {
        const std::uint8_t* d = nullptr;
        std::size_t len = 0;
        std::uint64_t v = 0;
        if (wire == 2 && (field == 1 || field == 2 || field == 3)) {
            if (!r.bytes(d, len)) break;
            if (field == 1 && len < sizeof u.id) {
                std::memcpy(u.id, d, len);
                u.id[len] = 0;
            } else if (field == 2) {
                assign_lossy(u.long_name, d, len);
            } else if (field == 3) {
                assign_lossy(u.short_name, d, len);
            }
        } else if (wire == 0 && (field == 5 || field == 7)) {
            if (!r.varint(v)) break;
            (field == 5 ? u.hw_model : u.role) = static_cast<std::uint32_t>(v);
        } else if (wire == 2 && field == 8) {
            if (!r.bytes(d, len)) break;
            if (len == u.public_key.size()) {  // any other length is not a key: ignored
                std::memcpy(u.public_key.data(), d, len);
                u.has_public_key = true;
            }
        } else if (!r.skip(wire)) {
            break;
        }
    }
    if (r.bad()) return std::nullopt;
    return u;
}

// meshtastic.Position: where somebody is (v0.1.255). `bits` is how exact they
// chose to be (places::coarse), 32 for as exact as their receiver, 0 when an
// older version did not say.
struct Position {
    places::Point at{};  // not valid(): only the time, or a question
    std::int32_t height_m{};
    bool has_height{};
    std::uint32_t time{};
    std::uint8_t source{}, bits{};  // 1: entered by hand, 2: GPS, 3: GPS of a phone
};
inline bool decode_position(const std::uint8_t* in, std::size_t n, Position& out) noexcept {
    ProtoReader r(in, n);
    Position p{};
    std::uint32_t lat = 0, lon = 0;
    std::uint64_t v = 0;
    unsigned field = 0, wire = 0, both = 0;
    while (r.next(field, wire)) {
        if (wire == 5 && (field == 1 || field == 2 || field == 4)) {
            if (!r.fixed32(field == 1 ? lat : field == 2 ? lon : p.time)) return false;
            both |= field;
        } else if (wire == 0 && (field == 3 || field == 5 || field == 23)) {
            if (!r.varint(v)) return false;
            if (field == 3) {
                p.height_m = static_cast<std::int32_t>(static_cast<std::uint32_t>(v));
                p.has_height = true;
            } else if (field == 5) {
                p.source = v < 4 ? static_cast<std::uint8_t>(v) : std::uint8_t{};
            } else {
                p.bits = static_cast<std::uint8_t>(v > 32 ? 32 : v);
            }
        } else if (!r.skip(wire)) {
            return false;
        }
    }
    if (r.bad()) return false;
    p.at = {static_cast<std::int32_t>(lat), static_cast<std::int32_t>(lon)};
    if (!p.at.valid() || (both & 3) != 3) p.at = {};
    out = p;
    return true;
}
// The height would tell more than a coarse place is meant to, so it only goes
// out with an exact one.
inline constexpr std::size_t position_max = 48;
inline std::size_t encode_position(const Position& p, std::uint8_t* out, std::size_t cap) noexcept {
    ProtoWriter w(out, cap);
    const auto at = places::coarse(p.at, p.bits);
    w.field_fixed32(1, static_cast<std::uint32_t>(at.lat));
    w.field_fixed32(2, static_cast<std::uint32_t>(at.lon));
    if (p.has_height && p.bits >= 32)  // a negative int32 takes ten bytes, as in protobuf
        w.field_varint(3, static_cast<std::uint64_t>(std::int64_t{p.height_m}));
    if (p.time) w.field_fixed32(4, p.time);
    w.field_varint(5, p.source);
    w.field_varint(23, p.bits);
    return w.ok() ? w.size() : 0;
}

// meshtastic.Waypoint (v0.1.256): number, place, end in Unix seconds (0: none,
// 1: deleted), who alone may change it, name, description, icon. The apps know
// one by its number, so the same name from the same device is the same point.
inline constexpr std::size_t waypoint_max = 64;
inline std::uint32_t waypoint_number(std::uint32_t node, const char* name) noexcept {
    std::uint32_t h = 2166136261u ^ node;  // FNV-1a
    for (; *name; ++name)
        h = (h ^ static_cast<unsigned char>(*name)) * 16777619u;
    return h ? h : 1;
}
inline std::size_t encode_waypoint(const places::Meeting& m, std::uint32_t node,
                                   std::uint32_t until, std::uint8_t* out,
                                   std::size_t cap) noexcept {
    ProtoWriter w(out, cap);
    const bool gone = !m.at.valid();
    w.field_varint(1, waypoint_number(node, m.name));
    if (!gone) {
        w.field_fixed32(2, static_cast<std::uint32_t>(m.at.lat));
        w.field_fixed32(3, static_cast<std::uint32_t>(m.at.lon));
    }
    if (gone || until) w.field_varint(4, gone ? 1 : until);
    w.field_varint(5, node);
    const char* name = *m.name ? m.name : "Meeting point";
    w.field_bytes(6, name, std::strlen(name));
    w.field_fixed32(8, 0x1f4cd);  // a round pushpin
    return w.ok() ? w.size() : 0;
}
// False: no place in it and not a deletion either.
inline bool decode_waypoint(const std::uint8_t* in, std::size_t n, places::Meeting& out) noexcept {
    ProtoReader r(in, n);
    places::Meeting m{};
    std::uint32_t lat = 0, lon = 0;
    std::uint64_t v = 0, until = 0;
    unsigned field = 0, wire = 0, both = 0;
    while (r.next(field, wire)) {
        if (wire == 5 && (field == 2 || field == 3)) {
            if (!r.fixed32(field == 2 ? lat : lon)) return false;
            both |= field == 2 ? 1u : 2u;
        } else if (wire == 0 && field == 4) {
            if (!r.varint(until)) return false;
        } else if (wire == 2 && field == 6) {
            const std::uint8_t* d = nullptr;
            std::size_t len = 0;
            if (!r.bytes(d, len)) return false;
            contacts::Text<30> name{};
            assign_lossy(name, d, len);
            m.call(name.view() == places::meeting_words ? std::string_view{} : name.view());
        } else if (wire == 0) {
            if (!r.varint(v)) return false;
        } else if (!r.skip(wire)) {
            return false;
        }
    }
    if (r.bad()) return false;
    m.at = {static_cast<std::int32_t>(lat), static_cast<std::int32_t>(lon)};
    if (until == 1)
        m.at = {};
    else if (!m.at.valid() || both != 3)
        return false;
    out = m;
    return true;
}

// meshtastic.Routing: only error_reason (field 3). 0 = delivered.
inline constexpr std::uint32_t routing_pki_failed = 34, routing_pki_unknown_pubkey = 35;
inline std::size_t encode_routing_error(std::uint32_t reason, std::uint8_t* out,
                                        std::size_t cap) noexcept {
    ProtoWriter w(out, cap);
    w.field_varint(3, reason);
    return w.ok() ? w.size() : 0;
}
inline std::size_t encode_routing_ack(std::uint8_t* out, std::size_t cap) noexcept {
    return encode_routing_error(0, out, cap);
}
// ---- ACK proofs (firmware 2.8.1+, v0.1.224) ---------------------------------------
// Routing.ack_proof (field 4): the first 8 bytes of
// HMAC-SHA256(pair key, "ack" | LE32(ack.from) | LE32(ack.to) | LE32(request_id) | routing),
// where `routing` is the encoded Routing message without field 4. Advisory:
// stock reports it and never requires it (mesh.proto AckProofStatus;
// CryptoEngine.cpp ackProofCompute, firmware develop 0144c00a).
using AckProof = std::array<std::uint8_t, 8>;
inline AckProof ack_proof(const std::array<std::uint8_t, 32>& pair_key, std::uint32_t ack_from,
                          std::uint32_t ack_to, std::uint32_t request_id,
                          const std::uint8_t* routing, std::size_t routing_size) noexcept {
    std::uint8_t ids[15] = {'a', 'c', 'k'};
    base::put_little32(ids + 3, ack_from);
    base::put_little32(ids + 7, ack_to);
    base::put_little32(ids + 11, request_id);
    const auto mac =
        hmac_sha256(pair_key.data(), pair_key.size(), {{ids, sizeof ids}, {routing, routing_size}});
    AckProof p{};
    std::memcpy(p.data(), mac.data(), p.size());
    return p;
}
// Routing{error_reason, ack_proof}: field 3 then field 4, as protobuf orders them.
inline std::size_t encode_routing_with_proof(std::uint32_t reason, const AckProof& proof,
                                             std::uint8_t* out, std::size_t cap) noexcept {
    ProtoWriter w(out, cap);
    w.field_varint(3, reason);
    w.field_bytes(4, proof.data(), proof.size());
    return w.ok() ? w.size() : 0;
}
// The proof carried by a Routing message, and that message without it. Two
// proofs could be read two ways and count as none (stock ackProofExtract).
inline std::optional<AckProof> split_ack_proof(const std::uint8_t* in, std::size_t n,
                                               std::uint8_t* rest,
                                               std::size_t& rest_size) noexcept {
    ProtoReader r(in, n);
    unsigned field = 0, wire = 0;
    std::optional<AckProof> proof;
    std::size_t kept = 0;
    std::size_t start = 0;
    while (r.next(field, wire)) {
        const std::uint8_t* d = nullptr;
        std::size_t len = 0;
        if (field == 4 && wire == 2) {
            if (!r.bytes(d, len)) break;
            if (proof) return std::nullopt;
            if (len == 8) {
                AckProof p{};
                std::memcpy(p.data(), d, 8);
                proof = p;
            }
        } else {
            if (!r.skip(wire)) break;
            const auto end = r.position();
            if (kept + (end - start) > rest_size) return std::nullopt;
            std::memcpy(rest + kept, in + start, end - start);
            kept += end - start;
        }
        start = r.position();
    }
    if (r.bad()) return std::nullopt;
    rest_size = kept;
    return proof;
}
inline std::optional<std::uint32_t> decode_routing_error(const std::uint8_t* in,
                                                         std::size_t n) noexcept {
    ProtoReader r(in, n);
    unsigned field = 0, wire = 0;
    std::uint32_t reason = 0;
    bool seen = false;
    while (r.next(field, wire)) {
        std::uint64_t v = 0;
        if (field == 3 && wire == 0) {
            if (!r.varint(v)) break;
            reason = static_cast<std::uint32_t>(v);
            seen = true;
        } else if (!r.skip(wire)) {
            break;
        }
    }
    if (r.bad()) return std::nullopt;
    return seen ? reason : 0u;  // route request/reply variants count as no error
}

// ---- AEAD channel encryption (firmware 2.8.1+, v0.1.224) ------------------------
// AES-CCM with the expanded channel key, 13-byte nonce LE32(id) | 0 | LE32(from) | 0,
// associated data LE32(from) | LE32(to) (relay fields stay free to change),
// and a 12-byte tag after the ciphertext. Source: meshtastic/firmware develop
// 0144c00a CryptoEngine.cpp 580-619 and 680-700, CryptoEngine.h 152-155.
inline constexpr std::size_t aead_tag = 12;
inline void aead_inputs(const Header& h, std::uint8_t nonce[ccm::nonce_size],
                        std::uint8_t aad[8]) noexcept {
    std::memset(nonce, 0, ccm::nonce_size);
    base::put_little32(nonce, h.id);
    base::put_little32(nonce + 8, h.from);
    base::put_little32(aad, h.from);
    base::put_little32(aad + 4, h.to);
}
inline bool aead_seal(const Key& key, const Header& h, std::uint8_t* data, std::size_t n) noexcept {
    Aes aes;
    std::uint8_t nonce[ccm::nonce_size], aad[8];
    aead_inputs(h, nonce, aad);
    return aes.set_key(key.bytes.data(), key.size) &&
           ccm::encrypt(aes, nonce, aad, 8, data, n, data, data + n, aead_tag);
}
inline bool aead_open(const Key& key, const Header& h, const std::uint8_t* in, std::size_t n,
                      std::uint8_t* out) noexcept {
    Aes aes;
    std::uint8_t nonce[ccm::nonce_size], aad[8];
    aead_inputs(h, nonce, aad);
    return aes.set_key(key.bytes.data(), key.size) &&
           ccm::decrypt(aes, nonce, aad, 8, in, n, in + n, aead_tag, out);
}

// ---- whole frames -----------------------------------------------------------
// Builds a complete radio frame: header, then the encrypted Data message.
inline std::size_t build(const Header& h, const Data& d, const Channel& c, std::uint8_t preset,
                         std::uint8_t* out, std::size_t cap) noexcept {
    if (cap < header_size) return 0;
    const auto key = expand(c);
    const std::size_t tag = c.aead && key.size ? aead_tag : 0;
    if (cap < header_size + tag) return 0;
    const auto room = cap - header_size - tag;
    const auto limit = room < max_payload - tag ? room : max_payload - tag;
    const auto n = encode_data(d, out + header_size, limit);
    if (!n) return 0;
    Header hh = h;
    hh.channel = channel_hash(c, preset);
    put_header(hh, out);
    if (tag) return aead_seal(key, hh, out + header_size, n) ? header_size + n + tag : 0;
    if (!crypt(key, hh.from, hh.id, out + header_size, n)) return 0;
    return header_size + n;
}

struct Parsed {
    Header header{};
    std::array<std::uint8_t, max_payload> plain{};
    std::size_t plain_size{};
    Data data{};  // payload pointers refer into `plain`
    bool pki{};   // decrypted with the sender's key, not the channel key
};

// ---- PKI direct messages ------------------------------------------------------
inline constexpr std::size_t pki_tag = 8, pki_overhead = pki_tag + 4,
                             pki_max_data = max_payload - pki_overhead;
using PkiKey = std::array<std::uint8_t, 32>;  // AES-256 key for one pair of nodes

// SHA-256 of the X25519 secret between our private key and their public
// key. Empty for a key that gives an all-zero secret (small order).
inline std::optional<PkiKey> pki_key(const x25519::Key& ours_private,
                                     const x25519::Key& theirs_public) noexcept {
    const auto secret = x25519::scalarmult(ours_private, theirs_public);
    if (x25519::is_zero(secret)) return std::nullopt;
    return Sha256::of(secret.data(), secret.size());
}
inline void pki_nonce(std::uint32_t id, std::uint32_t extra, std::uint32_t from,
                      std::uint8_t out[ccm::nonce_size]) noexcept {
    base::put_little32(out, id);
    base::put_little32(out + 4, extra);
    base::put_little32(out + 8, from);
    out[12] = 0;
}
// A direct message encrypted for one node: channel hash 0, Data encrypted
// with AES-256-CCM, then the tag and the extra nonce.
inline std::size_t build_pki(const Header& h, const Data& d, const PkiKey& key,
                             std::uint32_t extra_nonce, std::uint8_t* out,
                             std::size_t cap) noexcept {
    if (cap < header_size + pki_overhead) return 0;
    const auto room = cap - header_size - pki_overhead;
    const auto limit = room < pki_max_data ? room : pki_max_data;
    const auto n = encode_data(d, out + header_size, limit);
    if (!n) return 0;
    Header hh = h;
    hh.channel = 0;
    put_header(hh, out);
    Aes aes;
    std::uint8_t nonce[ccm::nonce_size];
    pki_nonce(hh.id, extra_nonce, hh.from, nonce);
    std::uint8_t* body = out + header_size;
    if (!aes.set_key(key.data(), key.size()) ||
        !ccm::encrypt(aes, nonce, nullptr, 0, body, n, body, body + n, pki_tag))
        return 0;
    base::put_little32(body + n + pki_tag, extra_nonce);
    return header_size + n + pki_overhead;
}
// True for a frame that may be a PKI direct message (channel hash 0 and
// room for the tag and extra nonce); the key decides.
inline bool maybe_pki(const std::uint8_t* frame, std::size_t size) noexcept {
    return frame && size > header_size + pki_overhead && size <= max_frame && frame[13] == 0;
}
inline bool parse_pki(const std::uint8_t* frame, std::size_t size, const PkiKey& key,
                      Parsed& out) noexcept {
    if (!maybe_pki(frame, size)) return false;
    out.header = get_header(frame);
    const auto n = size - header_size - pki_overhead;
    const std::uint8_t* body = frame + header_size;
    Aes aes;
    std::uint8_t nonce[ccm::nonce_size];
    pki_nonce(out.header.id, base::little32(body + n + pki_tag), out.header.from, nonce);
    if (!aes.set_key(key.data(), key.size()) ||
        !ccm::decrypt(aes, nonce, nullptr, 0, body, n, body + n, pki_tag, out.plain.data()))
        return false;
    out.plain_size = n;
    const auto d = decode_data(out.plain.data(), out.plain_size);
    if (!d) return false;
    out.data = *d;
    out.pki = true;
    return true;
}

// Decrypts and decodes a frame for this channel. Empty when the channel hash
// differs, the frame is malformed or the payload does not decode.
inline bool parse(const std::uint8_t* frame, std::size_t size, const Channel& c,
                  std::uint8_t preset, Parsed& out) noexcept {
    if (!frame || size <= header_size || size > max_frame) return false;
    out.header = get_header(frame);
    if (out.header.channel != channel_hash(c, preset)) return false;
    out.pki = false;
    const auto key = expand(c);
    if (c.aead && key.size) {
        if (size <= header_size + aead_tag) return false;
        out.plain_size = size - header_size - aead_tag;
        if (!aead_open(key, out.header, frame + header_size, out.plain_size, out.plain.data()))
            return false;
    } else {
        out.plain_size = size - header_size;
        std::memcpy(out.plain.data(), frame + header_size, out.plain_size);
        if (!crypt(key, out.header.from, out.header.id, out.plain.data(), out.plain_size))
            return false;
    }
    const auto d = decode_data(out.plain.data(), out.plain_size);
    if (!d) return false;
    out.data = *d;
    return true;
}

}  // namespace meshable::mesh::meshtastic
