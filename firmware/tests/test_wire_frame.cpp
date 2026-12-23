#include "dualmesh/wire_frame.hpp"
#include <cstdlib>
#include <iostream>
#include <string>
#include "check.hpp"
using namespace dualmesh;
using namespace dualmesh::wire;
static void exercise(Network n, const std::uint8_t* p, std::size_t len) {
    Frame f{};
    f.length = 7;
    f.bytes.fill(0xA5);
    f.network = Network::meshcore;
    const Frame before = f;
    const auto s = decode(n, p, len, f);
    if (s != Status::ok) {
        CHECK(f.length == before.length && f.bytes == before.bytes && f.network == before.network);
        return;
    }
    Envelope e{};
    CHECK(inspect(f, e) == Status::ok);
    CHECK(e.network == n);
    CHECK(e.payload_offset <= len && e.payload_length == len - e.payload_offset &&
          e.payload_length > 0);
    std::array<std::uint8_t, max_frame> encoded{};
    encoded.fill(0xFF);
    std::size_t size = 999;
    CHECK(serialize(f, encoded, size) == Status::ok && size == len);
    for (std::size_t i = 0; i < len; ++i)
        CHECK(encoded[i] == p[i]);
    for (std::size_t i = len; i < max_frame; ++i)
        CHECK(encoded[i] == 0 && f.bytes[i] == 0);
}
#ifdef MESHABLE_WIRE_FUZZ
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* p, std::size_t n) {
    exercise(Network::meshcore, p, n);
    exercise(Network::meshtastic, p, n);
    Frame f{};
    decode_hex(Network::meshcore, std::string_view(reinterpret_cast<const char*>(p), n), f);
    TextData t{};
    t.bytes.fill(0xAA);
    t.length = 33;
    const auto before = t;
    if (decode_text_data(p, n, t) == DataStatus::ok) {
        PlainData encoded{};
        CHECK(encode_text_data(t, encoded) == DataStatus::ok);
        TextData again{};
        CHECK(decode_text_data(encoded.bytes.data(), encoded.length, again) == DataStatus::ok);
        CHECK(again.bytes == t.bytes && again.length == t.length && again.reply_id == t.reply_id &&
              again.has_bitfield == t.has_bitfield && again.bitfield == t.bitfield);
    } else
        CHECK(t.bytes == before.bytes && t.length == before.length &&
              t.reply_id == before.reply_id && t.has_bitfield == before.has_bitfield &&
              t.bitfield == before.bitfield);
    decode_text_hex(std::string_view(reinterpret_cast<const char*>(p), n), t);
    RoutingData r{99, 99};
    if (decode_routing_data(p, n, r) == DataStatus::ok) {
        PlainData encoded{};
        CHECK(encode_routing_data(r, encoded) == DataStatus::ok);
        RoutingData again{};
        CHECK(decode_routing_data(encoded.bytes.data(), encoded.length, again) == DataStatus::ok &&
              again.request_id == r.request_id && again.reason == r.reason);
    } else
        CHECK(r.request_id == 99 && r.reason == 99);
    decode_routing_hex(std::string_view(reinterpret_cast<const char*>(p), n), r);
    return 0;
}
#else
int main() {
    Frame f{};
    Envelope e{};
    CHECK(decode_hex(Network::meshcore, "0945aabbccddeeff0011223344", f) == Status::ok);
    CHECK(inspect(f, e) == Status::ok && e.route == 1 && e.type == 2 && e.hops == 5 &&
          e.hash_width == 2 && e.path_length == 10 && e.payload_length == 1);
    CHECK(decode_hex(Network::meshtastic, "78563412efcdab9004030201bb123456aa", f) == Status::ok);
    CHECK(inspect(f, e) == Status::ok && e.destination == 0x12345678 && e.sender == 0x90abcdef &&
          e.packet_id == 0x01020304 && e.hop_limit == 3 && e.hop_start == 5 && e.want_ack &&
          e.via_mqtt && e.channel == 0x12 && e.next_hop == 0x34 && e.relay == 0x56);
    // Independent enumeration: all header and path metadata bytes, with exact one-byte payload.
    std::array<std::uint8_t, 256> bytes{};
    std::size_t checked = 0;
    for (unsigned header = 0; header < 256; ++header)
        for (unsigned meta = 0; meta < 256; ++meta) {
            bytes.fill(0xA5);
            bytes[0] = static_cast<std::uint8_t>(header);
            const unsigned route = header % 4, type = (header / 4) % 16, version = header / 64;
            const unsigned offset = (route == 0 || route == 3) ? 5 : 1, width = meta / 64 + 1,
                           path = (meta % 64) * width;
            bytes[offset] = static_cast<std::uint8_t>(meta);
            const auto len = offset + 1 + path + 1;
            const bool valid =
                version == 0 && (type < 12 || type == 15) && width <= 3 && path <= 64;
            CHECK((decode(Network::meshcore, bytes.data(), len, f) == Status::ok) == valid);
            exercise(Network::meshcore, bytes.data(), len);
            ++checked;
            if (valid) {
                CHECK(inspect(f, e) == Status::ok && e.path_length == path &&
                      e.payload_length == 1);
                CHECK(decode(Network::meshcore, bytes.data(), len - 1, f) != Status::ok);
            }
        }
    for (unsigned flags = 0; flags < 256; ++flags) {
        bytes.fill(0);
        bytes[12] = static_cast<std::uint8_t>(flags);
        CHECK(decode(Network::meshtastic, bytes.data(), 17, f) == Status::ok);
        CHECK(inspect(f, e) == Status::ok);
        CHECK(e.hop_limit == flags % 8 && e.hop_start == flags / 32 &&
              e.want_ack == ((flags / 8) % 2 != 0) && e.via_mqtt == ((flags / 16) % 2 != 0));
        exercise(Network::meshtastic, bytes.data(), 17);
    }
    for (std::size_t len = 0; len <= 256; ++len) {
        bytes.fill(0);
        bytes[0] = 1;
        bytes[1] = 0;
        CHECK((decode(Network::meshcore, bytes.data(), len, f) == Status::ok) ==
              (len >= 3 && len <= 186));
        CHECK((decode(Network::meshtastic, bytes.data(), len, f) == Status::ok) ==
              (len >= 17 && len <= 255));
        exercise(Network::meshcore, bytes.data(), len);
        exercise(Network::meshtastic, bytes.data(), len);
    }
    CHECK(decode(Network::meshcore, nullptr, 1, f) == Status::bad_length);
    CHECK(decode(static_cast<Network>(255), bytes.data(), 1, f) == Status::bad_network);
    for (auto bad : {"", "0", "00x1", "01 1", "01\t1"})
        CHECK(decode_hex(Network::meshcore, bad, f) == Status::bad_hex);
    CHECK(decode_hex(Network::meshcore, std::string(512, '0'), f) == Status::bad_hex);
    f.length = SIZE_MAX;
    e.sender = 123;
    CHECK(inspect(f, e) == Status::bad_length && e.sender == 123);
    std::array<std::uint8_t, max_frame> output{};
    output.fill(99);
    std::size_t size = 88;
    CHECK(serialize(f, output, size) == Status::bad_length && size == 88 && output[0] == 99);
    CHECK(std::string_view(status_name(static_cast<Status>(99))) == "unknown status");
    std::cout << "Wire envelope oracle: " << checked
              << " MeshCore metadata combinations, 256 Meshtastic flags, all 0..256 lengths; no "
                 "authentication or TX\n";
    return meshable_test::summary("wire_frame");
}
#endif
