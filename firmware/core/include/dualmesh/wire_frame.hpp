#pragma once
#include "messaging.hpp"
namespace dualmesh::wire {
// Structural envelope only. Opaque bytes have not been authenticated or decoded.
constexpr std::size_t max_frame = 255, mc_max_path = 64, mc_max_payload = 184, mt_header = 16;
enum class Status { ok, bad_network, bad_length, unsupported, bad_path, bad_hex };
struct Frame {
    Network network{};
    std::array<std::uint8_t, max_frame> bytes{};
    std::size_t length{};
};
struct Envelope {
    Network network{};
    std::size_t payload_offset{}, payload_length{}, path_offset{}, path_length{};
    std::uint8_t route{}, type{}, hops{}, hash_width{};
    std::uint32_t destination{}, sender{}, packet_id{};
    std::uint8_t hop_limit{}, hop_start{}, channel{}, next_hop{}, relay{};
    bool want_ack{}, via_mqtt{};
};
// Caller selects protocol; no autodetection. Output unchanged on rejection.
Status inspect(const Frame&, Envelope&) noexcept;
// Copies exactly the input octets into bounded owned storage after inspection.
Status decode(Network, const std::uint8_t*, std::size_t, Frame&) noexcept;
// Hex fixture entry point; no whitespace, odd digits or partial publication.
Status decode_hex(Network, std::string_view, Frame&) noexcept;
// Exact validated envelope serialization only, not a message encoder or TX permit.
Status serialize(const Frame&, std::array<std::uint8_t, max_frame>&, std::size_t&) noexcept;
const char* status_name(Status) noexcept;
// Explicit offline plaintext Data subset. Never pass ciphertext or infer trust from decoding.
constexpr std::size_t mt_data_capacity = max_frame - mt_header, mt_text_capacity = 233;
struct TextData {
    std::array<std::uint8_t, mt_text_capacity> bytes{};
    std::size_t length{};
    std::uint32_t reply_id{};
    bool has_bitfield{};
    std::uint8_t bitfield{};
};
struct PlainData {
    std::array<std::uint8_t, mt_data_capacity> bytes{};
    std::size_t length{};
};
enum class DataStatus { ok, bad_length, malformed, unsupported, bad_text };
// Limits apply to this plaintext subset only, not encrypted RF or composer budgets.
std::size_t text_budget(std::uint32_t reply_id, bool has_bitfield, std::uint8_t bitfield) noexcept;
DataStatus decode_text_data(const std::uint8_t*, std::size_t, TextData&) noexcept;
DataStatus encode_text_data(const TextData&, PlainData&) noexcept;
DataStatus decode_text_hex(std::string_view, TextData&) noexcept;
const char* data_status_name(DataStatus) noexcept;
// Explicit untrusted Routing.error_reason subset, not a delivery receipt.
struct RoutingData {
    std::uint32_t request_id{};
    std::uint8_t reason{};
};
DataStatus decode_routing_data(const std::uint8_t*, std::size_t, RoutingData&) noexcept;
DataStatus encode_routing_data(const RoutingData&, PlainData&) noexcept;
DataStatus decode_routing_hex(std::string_view, RoutingData&) noexcept;
}  // namespace dualmesh::wire
