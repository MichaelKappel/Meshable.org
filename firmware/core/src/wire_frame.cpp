#include "dualmesh/wire_frame.hpp"
#include "meshable/base/bytes.hpp"
#include "meshable/base/text.hpp"
namespace dualmesh::wire {
namespace {
using meshable::base::little32;
// Four bytes behind what is there, the lowest first.
void add32(PlainData& p, std::uint32_t v) noexcept {
    meshable::base::put_little32(p.bytes.data() + p.length, v);
    p.length += 4;
}
// Reads a message written in hexadecimal digits and gives it to `decode`.
template <class Data>
DataStatus from_hex(std::string_view hex, Data& out,
                    DataStatus (&decode)(const std::uint8_t*, std::size_t,
                                         Data&) noexcept) noexcept {
    if (hex.empty() || hex.size() > 2 * mt_data_capacity || hex.size() % 2)
        return DataStatus::bad_length;
    PlainData p{};
    if (!meshable::base::read_hex(hex.data(), p.bytes.data(), hex.size() / 2))
        return DataStatus::malformed;
    p.length = hex.size() / 2;
    return decode(p.bytes.data(), p.length, out);
}
}  // namespace
Status inspect(const Frame& f, Envelope& out) noexcept {
    if (!valid_network(f.network)) return Status::bad_network;
    if (f.length == 0 || f.length > max_frame) return Status::bad_length;
    Envelope e{};
    e.network = f.network;
    const auto& b = f.bytes;
    if (f.network == Network::meshcore) {
        e.route = b[0] & 3;
        e.type = (b[0] >> 2) & 15;
        // Version 1 only; reserved payload types are intentionally not admitted.
        if ((b[0] >> 6) != 0 || (e.type >= 12 && e.type <= 14)) return Status::unsupported;
        const std::size_t path_meta = (e.route == 0 || e.route == 3) ? 5 : 1;
        if (f.length <= path_meta) return Status::bad_length;
        e.hash_width = static_cast<std::uint8_t>((b[path_meta] >> 6) + 1);
        e.hops = b[path_meta] & 63;
        if (e.hash_width > 3) return Status::unsupported;
        e.path_offset = path_meta + 1;
        e.path_length = std::size_t(e.hops) * e.hash_width;
        if (e.path_length > mc_max_path || e.path_length > f.length - e.path_offset)
            return Status::bad_path;
        e.payload_offset = e.path_offset + e.path_length;
        e.payload_length = f.length - e.payload_offset;
        if (e.payload_length > mc_max_payload) return Status::bad_length;
    } else {
        if (f.length < mt_header) return Status::bad_length;
        e.destination = little32(b.data());
        e.sender = little32(b.data() + 4);
        e.packet_id = little32(b.data() + 8);
        e.hop_limit = b[12] & 7;
        e.want_ack = (b[12] & 8) != 0;
        e.via_mqtt = (b[12] & 16) != 0;
        e.hop_start = b[12] >> 5;
        e.channel = b[13];
        e.next_hop = b[14];
        e.relay = b[15];
        e.payload_offset = mt_header;
        e.payload_length = f.length - mt_header;
    }
    // A nonempty opaque payload is required by this conservative diagnostic subset.
    if (!e.payload_length) return Status::bad_length;
    out = e;
    return Status::ok;
}
Status decode(Network n, const std::uint8_t* data, std::size_t length, Frame& out) noexcept {
    if (!valid_network(n)) return Status::bad_network;
    if (!data || length == 0 || length > max_frame) return Status::bad_length;
    Frame candidate{};
    candidate.network = n;
    candidate.length = length;
    for (std::size_t i = 0; i < length; ++i)
        candidate.bytes[i] = data[i];
    Envelope e{};
    const auto s = inspect(candidate, e);
    if (s == Status::ok) out = candidate;
    return s;
}
Status decode_hex(Network n, std::string_view hex, Frame& out) noexcept {
    if (!valid_network(n)) return Status::bad_network;
    if (hex.empty() || hex.size() > 2 * max_frame || hex.size() % 2) return Status::bad_hex;
    std::array<std::uint8_t, max_frame> bytes{};
    if (!meshable::base::read_hex(hex.data(), bytes.data(), hex.size() / 2)) return Status::bad_hex;
    return decode(n, bytes.data(), hex.size() / 2, out);
}
Status serialize(const Frame& f, std::array<std::uint8_t, max_frame>& out,
                 std::size_t& length) noexcept {
    Envelope e{};
    const auto s = inspect(f, e);
    if (s != Status::ok) return s;
    std::array<std::uint8_t, max_frame> candidate{};
    for (std::size_t i = 0; i < f.length; ++i)
        candidate[i] = f.bytes[i];
    out = candidate;
    length = f.length;
    return Status::ok;
}
const char* status_name(Status s) noexcept {
    switch (s) {
        case Status::ok:
            return "structural envelope only";
        case Status::bad_network:
            return "invalid network";
        case Status::bad_length:
            return "invalid length";
        case Status::unsupported:
            return "unsupported metadata";
        case Status::bad_path:
            return "invalid path";
        case Status::bad_hex:
            return "invalid hex";
    }
    return "unknown status";
}
namespace {
// Strict Unicode scalar validation; exclude NUL and ASCII/C1 controls except TAB/LF.
bool text_valid(const std::uint8_t* p, std::size_t n) noexcept {
    for (std::size_t i = 0; i < n;) {
        const auto first = p[i++];
        std::uint32_t value = first;
        unsigned more = 0;
        std::uint32_t minimum = 0;
        if (first < 0x80) {
        } else if (first >= 0xC2 && first <= 0xDF) {
            value = first & 31;
            more = 1;
            minimum = 0x80;
        } else if (first >= 0xE0 && first <= 0xEF) {
            value = first & 15;
            more = 2;
            minimum = 0x800;
        } else if (first >= 0xF0 && first <= 0xF4) {
            value = first & 7;
            more = 3;
            minimum = 0x10000;
        } else
            return false;
        if (more > n - i) return false;
        while (more--) {
            const auto next = p[i++];
            if ((next & 0xC0) != 0x80) return false;
            value = (value << 6) | (next & 63);
        }
        if (value < minimum || value > 0x10FFFF || (value >= 0xD800 && value <= 0xDFFF))
            return false;
        if ((value < 32 && value != 9 && value != 10) || (value >= 127 && value <= 159))
            return false;
    }
    return true;
}
// This subset only needs unsigned values 0..255, no nonminimal encodings.
bool small_varint(const std::uint8_t* p, std::size_t n, std::size_t& i, unsigned& v) noexcept {
    if (i >= n) return false;
    const auto a = p[i++];
    if (a < 128) {
        v = a;
        return true;
    }
    if (i >= n) return false;
    const auto b = p[i++];
    if (b != 1) return false;
    v = (a & 127) + 128;
    return true;
}
void put_small(PlainData& p, unsigned v) noexcept {
    if (v >= 128) {
        p.bytes[p.length++] = static_cast<std::uint8_t>((v & 127) | 128);
        v >>= 7;
    }
    p.bytes[p.length++] = static_cast<std::uint8_t>(v);
}
}  // namespace
std::size_t text_budget(std::uint32_t reply, bool has_bits, std::uint8_t bits) noexcept {
    const std::size_t overhead = 5 + (reply ? 5 : 0) + (has_bits ? (bits >= 128 ? 3 : 2) : 0);
    const auto limit = mt_data_capacity - overhead;
    return limit < mt_text_capacity ? limit : mt_text_capacity;
}
namespace {
// Goes through fields that may each come once. `field(tag, at)` reads one, whose
// value starts at `at`, and says which one it was as a bit. `needed`: those that
// must be there.
struct Seen {
    DataStatus status{};
    unsigned bit{};
};
template <class Field>
DataStatus read_fields(const std::uint8_t* p, std::size_t n, unsigned needed,
                       Field field) noexcept {
    if (!p || !n || n > mt_data_capacity) return DataStatus::bad_length;
    unsigned seen = 0;
    for (std::size_t at = 0; at < n;) {
        const auto tag = p[at++];
        const Seen f = field(tag, at);
        if (f.status != DataStatus::ok) return f.status;
        if (seen & f.bit) return DataStatus::malformed;
        seen |= f.bit;
    }
    return (seen & needed) == needed ? DataStatus::ok : DataStatus::malformed;
}
// The number of the port, which decides what the payload is.
DataStatus read_port(const std::uint8_t* p, std::size_t n, std::size_t& at,
                     unsigned port) noexcept {
    unsigned v = 0;
    if (!small_varint(p, n, at, v)) return DataStatus::malformed;
    return v == port ? DataStatus::ok : DataStatus::unsupported;
}
// A packet number, which is never zero.
DataStatus read_number(const std::uint8_t* p, std::size_t n, std::size_t& at,
                       std::uint32_t& out) noexcept {
    if (n - at < 4) return DataStatus::malformed;
    out = little32(p + at);
    at += 4;
    return out ? DataStatus::ok : DataStatus::unsupported;
}
}  // namespace
DataStatus decode_text_data(const std::uint8_t* p, std::size_t n, TextData& out) noexcept {
    TextData candidate{};
    const auto field = [&](std::uint8_t tag, std::size_t& at) noexcept -> Seen {
        unsigned v = 0;
        switch (tag) {
            case 8:
                return {read_port(p, n, at, 1), 1};
            case 18:
                if (!small_varint(p, n, at, v) || v > n - at) return {DataStatus::malformed};
                if (v == 0 || v > mt_text_capacity) return {DataStatus::bad_length};
                if (!text_valid(p + at, v)) return {DataStatus::bad_text};
                candidate.length = v;
                for (unsigned j = 0; j < v; ++j)
                    candidate.bytes[j] = p[at++];
                return {DataStatus::ok, 2};
            case 61:
                return {read_number(p, n, at, candidate.reply_id), 4};
            case 72:
                if (!small_varint(p, n, at, v)) return {DataStatus::malformed};
                candidate.has_bitfield = true;
                candidate.bitfield = static_cast<std::uint8_t>(v);
                return {DataStatus::ok, 8};
            default:
                return {DataStatus::unsupported};
        }
    };
    const auto status = read_fields(p, n, 1 | 2, field);
    if (status != DataStatus::ok) return status;
    if (candidate.length >
        text_budget(candidate.reply_id, candidate.has_bitfield, candidate.bitfield))
        return DataStatus::bad_length;
    out = candidate;
    return DataStatus::ok;
}
DataStatus encode_text_data(const TextData& t, PlainData& out) noexcept {
    if (!t.length || t.length > text_budget(t.reply_id, t.has_bitfield, t.bitfield))
        return DataStatus::bad_length;
    if (!t.has_bitfield && t.bitfield) return DataStatus::malformed;
    if (!text_valid(t.bytes.data(), t.length)) return DataStatus::bad_text;
    PlainData p{};
    p.bytes[p.length++] = 8;
    p.bytes[p.length++] = 1;
    p.bytes[p.length++] = 18;
    put_small(p, static_cast<unsigned>(t.length));
    for (std::size_t i = 0; i < t.length; ++i)
        p.bytes[p.length++] = t.bytes[i];
    if (t.reply_id) {
        p.bytes[p.length++] = 61;
        add32(p, t.reply_id);
    }
    if (t.has_bitfield) {
        p.bytes[p.length++] = 72;
        put_small(p, t.bitfield);
    }
    out = p;
    return DataStatus::ok;
}
DataStatus decode_text_hex(std::string_view hex, TextData& out) noexcept {
    return from_hex(hex, out, decode_text_data);
}
const char* data_status_name(DataStatus s) noexcept {
    switch (s) {
        case DataStatus::ok:
            return "plaintext subset only";
        case DataStatus::bad_length:
            return "invalid plaintext length";
        case DataStatus::malformed:
            return "malformed plaintext fields";
        case DataStatus::unsupported:
            return "unsupported plaintext fields";
        case DataStatus::bad_text:
            return "invalid text";
    }
    return "unknown plaintext status";
}
namespace {
bool known_reason(unsigned v) noexcept {
    return v <= 9 || (v >= 32 && v <= 39);
}
}  // namespace
DataStatus decode_routing_data(const std::uint8_t* p, std::size_t n, RoutingData& out) noexcept {
    RoutingData candidate{};
    const auto field = [&](std::uint8_t tag, std::size_t& at) noexcept -> Seen {
        unsigned v = 0;
        switch (tag) {
            case 8:
                return {read_port(p, n, at, 5), 1};
            case 18:
                if (!small_varint(p, n, at, v) || v > n - at) return {DataStatus::malformed};
                // Exactly one explicit error_reason, including explicit NONE (zero).
                if (v != 2 || p[at] != 24) return {DataStatus::unsupported};
                candidate.reason = p[at + 1];
                at += 2;
                if (!known_reason(candidate.reason)) return {DataStatus::unsupported};
                return {DataStatus::ok, 2};
            case 53:
                return {read_number(p, n, at, candidate.request_id), 4};
            default:
                return {DataStatus::unsupported};
        }
    };
    const auto status = read_fields(p, n, 1 | 2 | 4, field);
    if (status == DataStatus::ok) out = candidate;
    return status;
}
DataStatus encode_routing_data(const RoutingData& t, PlainData& out) noexcept {
    if (!t.request_id || !known_reason(t.reason)) return DataStatus::unsupported;
    PlainData p{};
    p.bytes[0] = 8;
    p.bytes[1] = 5;
    p.bytes[2] = 18;
    p.bytes[3] = 2;
    p.bytes[4] = 24;
    p.bytes[5] = t.reason;
    p.bytes[6] = 53;
    p.length = 7;
    add32(p, t.request_id);
    out = p;
    return DataStatus::ok;
}
DataStatus decode_routing_hex(std::string_view hex, RoutingData& out) noexcept {
    return from_hex(hex, out, decode_routing_data);
}
}  // namespace dualmesh::wire
