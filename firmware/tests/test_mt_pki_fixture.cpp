#include "mt_pki_fixture.hpp"
#include "mt_pki_vectors.hpp"
#include <cstdlib>
#include <iostream>
#include "check.hpp"
using namespace dualmesh;
using namespace meshable::simulator::pki;
wire::Frame frame(const char* hex) {
    wire::Frame f{};
    CHECK(wire::decode_hex(Network::meshtastic, hex, f) == wire::Status::ok);
    return f;
}
void rejected(Receiver& rx, const wire::Frame& f, Status expected) {
    Result output{};
    CHECK(output.text.sender.assign("unchanged"));
    CHECK(output.text.text.assign("prior"));
    output.routing.request_id = 123;
    output.routing.reason = 2;
    const auto count = rx.accepted();
    CHECK(rx.accept(f, output) == expected);
    CHECK(rx.accepted() == count && output.text.sender.view() == "unchanged" &&
          output.text.text.view() == "prior" && output.routing.request_id == 123 &&
          output.routing.reason == 2);
}
int main() {
    Receiver rx;
    Result out{};
    const auto msg = frame(pki_vectors::message);
    for (std::size_t i = 16; i < msg.length; ++i)
        for (unsigned bit = 0; bit < 8; ++bit) {
            auto f = msg;
            f.bytes[i] ^= static_cast<std::uint8_t>(1u << bit);
            rejected(rx, f, Status::authentication_failed);
        }
    for (auto i : {0u, 4u, 13u}) {
        auto f = msg;
        f.bytes[i] ^= 1;
        rejected(rx, f, Status::wrong_peer);
    }
    auto f = msg;
    f.bytes[12] |= 16;
    rejected(rx, f, Status::wrong_peer);
    f = msg;
    f.bytes[8] ^= 2;
    rejected(rx, f, Status::authentication_failed);
    f = msg;
    f.bytes[8] = 0;
    rejected(rx, f, Status::wrong_peer);
    f = msg;
    f.network = Network::meshcore;
    rejected(rx, f, Status::bad_frame);
    f = msg;
    f.length = 256;
    rejected(rx, f, Status::bad_frame);
    for (std::size_t n = 0; n <= 28; ++n) {
        f = msg;
        f.length = n;
        rejected(rx, f, Status::bad_frame);
    }
    for (std::size_t n = 29; n < msg.length; ++n) {
        f = msg;
        f.length = n;
        rejected(rx, f, Status::authentication_failed);
    }
    rejected(rx, frame(pki_vectors::unicode), Status::unsupported_data);
    rejected(rx, frame(pki_vectors::too_long), Status::unsupported_data);
    rejected(rx, frame(pki_vectors::unknown), Status::unsupported_data);
    rejected(rx, frame(pki_vectors::max_envelope), Status::unsupported_data);
    // Mutable routing hints are intentionally not authenticated by this upstream format.
    f = msg;
    f.bytes[12] ^= 3;
    f.bytes[14] = 99;
    f.bytes[15] = 55;
    CHECK(rx.accept(f, out) == Status::text && out.text.sender.view() == "PKI-test:55667788" &&
          out.text.text.view() == "fixture verified" && out.routing.request_id == 0);
    rejected(rx, msg, Status::replay);
    rejected(rx, frame(pki_vectors::same_id), Status::replay);
    CHECK(rx.accept(frame(pki_vectors::routing), out) == Status::routing &&
          out.routing.request_id == 0x01020304 && out.routing.reason == 0 &&
          !out.text.text.valid_nonempty());
    rejected(rx, frame(pki_vectors::routing), Status::replay);
    CHECK(rx.accept(frame(pki_vectors::max_ui), out) == Status::text &&
          out.text.text.length == 160);
    CHECK(rx.accept(frame(pki_vectors::zero_extra), out) == Status::text &&
          out.text.text.view() == "zero extra");
    Receiver full;
    for (std::size_t i = 0; i < replay_capacity; ++i)
        CHECK(full.accept(frame(pki_vectors::capacity[i]), out) == Status::text);
    rejected(full, frame(pki_vectors::capacity[64]), Status::exhausted);
    rejected(full, frame(pki_vectors::capacity[0]), Status::replay);
    CHECK(full.accepted() == 64);
    std::cout << "Public PKI fixture verification, every ciphertext/tag/nonce bit mutation, header "
                 "policy, replay, ASCII limits and bounded ledger passed\n";
    return meshable_test::summary("mt_pki_fixture");
}
