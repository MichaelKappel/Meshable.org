#include "mc_group_fixture.hpp"
#include "mc_group_vector.hpp"
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <string>
#include "check.hpp"
using namespace dualmesh;
namespace group = meshable::simulator::mc_group;
int main() {
    wire::Frame known{}, encoded{};
    CHECK(wire::decode_hex(Network::meshcore, mc_group_vector, known) == wire::Status::ok);
    CHECK(group::encode(0x12345678, "Fixture: hello", encoded) == group::Status::accepted &&
          encoded.bytes == known.bytes && encoded.length == known.length);
    group::Result result{};
    CHECK(group::decode(known, result) == group::Status::accepted &&
          result.timestamp == 0x12345678 && result.message.sender.view() == group::channel_label &&
          result.message.text.view() == "Fixture: hello");
    const auto original = result;
    for (std::size_t i = 2; i < known.length; ++i)
        for (unsigned b = 0; b < 8; ++b) {
            auto bad = known;
            bad.bytes[i] ^= 1U << b;
            CHECK(group::decode(bad, result) != group::Status::accepted &&
                  result.timestamp == original.timestamp &&
                  result.message.text.view() == original.message.text.view());
        }
    for (std::size_t n = 0; n <= 161; ++n) {
        const auto text = std::string("F: ") + std::string(n, 'x');
        auto out = known;
        auto status = group::encode(1, text, out);
        if (n > 0 && text.size() <= max_text) {
            CHECK(status == group::Status::accepted &&
                  group::decode(out, result) == group::Status::accepted &&
                  result.message.text.view() == text);
        } else
            CHECK(status != group::Status::accepted && out.bytes == known.bytes &&
                  out.length == known.length);
    }
    for (auto bad : {std::string("no separator"), std::string(": bad"), std::string("a: "),
                     std::string("a: \n"), std::string("a: \0z", 6)}) {
        CHECK(group::encode(1, bad, encoded) == group::Status::unsupported_text);
    }
    CHECK(group::encode(0, "F: x", encoded) == group::Status::unsupported_text);
    group::Receiver receiver;
    CHECK(receiver.accept(known, result) == group::Status::accepted);
    auto forwarded = known;
    constexpr std::size_t fixed_length = (sizeof(mc_group_vector) - 1) / 2;
    CHECK(forwarded.length == fixed_length);
    std::move_backward(forwarded.bytes.begin() + 2, forwarded.bytes.begin() + fixed_length,
                       forwarded.bytes.begin() + fixed_length + 1);
    forwarded.bytes[1] = 1;
    forwarded.bytes[2] = 42;
    ++forwarded.length;
    CHECK(group::decode(forwarded, result) == group::Status::accepted &&
          receiver.accept(forwarded, result) == group::Status::replay);
    for (unsigned i = 1; i < group::replay_capacity; ++i) {
        CHECK(group::encode(i, "F: x", encoded) == group::Status::accepted &&
              receiver.accept(encoded, result) == group::Status::accepted);
    }
    CHECK(receiver.count() == group::replay_capacity &&
          group::encode(1000, "F: y", encoded) == group::Status::accepted &&
          receiver.accept(encoded, result) == group::Status::exhausted &&
          receiver.accept(known, result) == group::Status::replay);
    for (std::size_t n = 0; n < known.length; ++n) {
        auto bad = known;
        bad.length = n;
        CHECK(group::decode(bad, result) != group::Status::accepted);
    }
    auto bad = known;
    bad.network = Network::meshtastic;
    CHECK(group::decode(bad, result) == group::Status::bad_frame);
    bad = known;
    bad.bytes[0] = 0x11;
    CHECK(group::decode(bad, result) == group::Status::bad_frame);
    std::cout
        << "Public MeshCore group cross-API vector, " << (known.length - 2) * 8
        << " bit mutations, length bounds, path-independent replay and ledger exhaustion passed\n";
    return meshable_test::summary("mc_group_fixture");
}
