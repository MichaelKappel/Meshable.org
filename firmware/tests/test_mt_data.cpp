#include "dualmesh/wire_frame.hpp"
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <string>
#include "check.hpp"
using namespace dualmesh::wire;
static bool same(const TextData& a, const TextData& b) {
    return a.bytes == b.bytes && a.length == b.length && a.reply_id == b.reply_id &&
           a.has_bitfield == b.has_bitfield && a.bitfield == b.bitfield;
}
int main() {
    TextData t{};
    PlainData p{};
    CHECK(decode_text_hex("0801120548656c6c6f3d04030201488001", t) == DataStatus::ok);
    CHECK(t.length == 5 && t.reply_id == 0x01020304 && t.has_bitfield && t.bitfield == 128);
    CHECK(encode_text_data(t, p) == DataStatus::ok && p.length == 17);
    const std::array<std::uint8_t, 17> golden{8,  1, 18, 5, 72, 101, 108, 108, 111,
                                              61, 4, 3,  2, 1,  72,  128, 1};
    for (std::size_t i = 0; i < golden.size(); ++i)
        CHECK(p.bytes[i] == golden[i]);
    for (std::size_t i = p.length; i < p.bytes.size(); ++i)
        CHECK(p.bytes[i] == 0);
    TextData reordered{};
    CHECK(decode_text_hex("4880013d04030201120548656c6c6f0801", reordered) == DataStatus::ok &&
          same(t, reordered));
    const TextData prior = t;
    for (auto invalid : {"",
                         "0",
                         "zz",
                         "0801",
                         "120141",
                         "0802120141",
                         "08011200",
                         "08011201ff",
                         "0801120100",
                         "08011201c2",
                         "08011202c080",
                         "08011203eda080",
                         "08011204f4908080",
                         "08011202c285",
                         "08011201410801",
                         "0801120141120142",
                         "08011201411801",
                         "08011201413d00000000",
                         "08011201413d0102",
                         "0801120141488000",
                         "0801120141488002",
                         "088100120141",
                         "080112810041",
                         "0801120241",
                         "080112014148014802"}) {
        CHECK(decode_text_hex(invalid, t) != DataStatus::ok && same(t, prior));
    }
    for (auto valid : {"0801120109", "080112010a", "08011202c2a0", "08011203e0a080",
                       "08011204f0908080", "08011204f48fbfbf", "08011204f09f9880"})
        CHECK(decode_text_hex(valid, t) == DataStatus::ok);
    CHECK(decode_text_data(nullptr, 1, t) == DataStatus::bad_length);
    CHECK(decode_text_data(p.bytes.data(), SIZE_MAX, t) == DataStatus::bad_length);
    std::size_t cases = 0;
    // Every length, optional reply and all bitfield values, including present-zero.
    for (bool reply : {false, true})
        for (unsigned mode = 0; mode <= 256; ++mode) {
            TextData input{};
            input.reply_id = reply ? 0x12345678 : 0;
            input.has_bitfield = mode != 0;
            input.bitfield = mode ? static_cast<std::uint8_t>(mode - 1) : 0;
            input.bytes.fill('x');
            const unsigned overhead = 5 + (reply ? 5 : 0) + (mode ? (mode >= 129 ? 3 : 2) : 0);
            const auto budget = std::min<std::size_t>(233, 239 - overhead);
            CHECK(text_budget(input.reply_id, input.has_bitfield, input.bitfield) == budget);
            for (std::size_t n = 0; n <= 234; ++n) {
                input.length = n;
                PlainData encoded{};
                encoded.bytes.fill(0xA5);
                encoded.length = 99;
                const auto before = encoded;
                const bool ok = n > 0 && n <= budget;
                CHECK((encode_text_data(input, encoded) == DataStatus::ok) == ok);
                ++cases;
                if (!ok) {
                    CHECK(encoded.bytes == before.bytes && encoded.length == before.length);
                    continue;
                }
                CHECK(encoded.length == n + overhead - (n < 128 ? 1 : 0));
                TextData decoded{};
                CHECK(decode_text_data(encoded.bytes.data(), encoded.length, decoded) ==
                      DataStatus::ok);
                CHECK(decoded.length == n && decoded.reply_id == input.reply_id &&
                      decoded.has_bitfield == input.has_bitfield &&
                      decoded.bitfield == input.bitfield);
                for (std::size_t i = 0; i < decoded.bytes.size(); ++i)
                    CHECK(decoded.bytes[i] == (i < n ? 'x' : 0));
                PlainData second{};
                CHECK(encode_text_data(decoded, second) == DataStatus::ok &&
                      second.length == encoded.length && second.bytes == encoded.bytes);
            }
        }
    t = prior;
    t.length = SIZE_MAX;
    const auto before = p;
    CHECK(encode_text_data(t, p) == DataStatus::bad_length && p.bytes == before.bytes &&
          p.length == before.length);
    t = prior;
    t.has_bitfield = false;
    CHECK(encode_text_data(t, p) == DataStatus::malformed);
    t = prior;
    t.bytes[0] = 0;
    CHECK(encode_text_data(t, p) == DataStatus::bad_text);
    CHECK(std::string_view(data_status_name(static_cast<DataStatus>(99))) ==
          "unknown plaintext status");
    RoutingData route{};
    CHECK(decode_routing_hex("0805120218003504030201", route) == DataStatus::ok &&
          route.request_id == 0x01020304 && route.reason == 0);
    CHECK(decode_routing_hex("3504030201120218000805", route) == DataStatus::ok);
    for (auto bad :
         {"080512003504030201", "0805120218003500000000", "080512021800", "08051201183504030201",
          "08051202180a3504030201", "0805120218803504030201", "08051202180035040302010805",
          "08051204180018013504030201", "08051202180035040302014800", "0801120141"}) {
        CHECK(decode_routing_hex(bad, route) != DataStatus::ok && route.request_id == 0x01020304 &&
              route.reason == 0);
    }
    for (unsigned reason = 0; reason < 256; ++reason) {
        const bool known = reason <= 9 || (reason >= 32 && reason <= 39);
        RoutingData input{0x01020304, static_cast<std::uint8_t>(reason)};
        PlainData r{};
        r.bytes.fill(0xA5);
        r.length = 99;
        const auto previous = r;
        CHECK((encode_routing_data(input, r) == DataStatus::ok) == known);
        const std::array<std::uint8_t, 11> bytes{
            8, 5, 18, 2, 24, static_cast<std::uint8_t>(reason), 53, 4, 3, 2, 1};
        RoutingData decoded{99, 99};
        CHECK((decode_routing_data(bytes.data(), bytes.size(), decoded) == DataStatus::ok) ==
              known);
        if (known) {
            CHECK(decoded.request_id == input.request_id && decoded.reason == input.reason &&
                  r.length == bytes.size());
            for (std::size_t j = 0; j < r.bytes.size(); ++j)
                CHECK(r.bytes[j] == (j < bytes.size() ? bytes[j] : 0));
        } else {
            CHECK(decoded.request_id == 99 && decoded.reason == 99);
            CHECK(r.length == previous.length && r.bytes == previous.bytes);
        }
    }
    CHECK(decode_routing_data(nullptr, 1, route) == DataStatus::bad_length);
    CHECK(encode_routing_data({0, 0}, p) == DataStatus::unsupported);
    std::cout << "Routing reason oracle: 256 values; no delivery receipt\n";
    std::cout << "Plaintext Data subset: " << cases
              << " length/metadata cases; no authentication or TX\n";
    return meshable_test::summary("mt_data");
}
