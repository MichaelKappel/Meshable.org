#include "dualmesh/wire_frame.hpp"
#include <iostream>
#include <string_view>
using namespace dualmesh;
int main(int argc, char** argv) {
    if (argc != 3) {
        std::cerr << "Usage: meshable_frame_inspector mt|mc|mt-data|mt-routing HEX (offline "
                     "synthetic fixtures only)\n";
        return 2;
    }
    const std::string_view protocol = argv[1];
    if (protocol == "mt-data") {
        wire::TextData data{};
        const auto status = wire::decode_text_hex(argv[2], data);
        if (status != wire::DataStatus::ok) {
            std::cerr << "Rejected: " << wire::data_status_name(status) << '\n';
            return 1;
        }
        wire::PlainData canonical{};
        if (wire::encode_text_data(data, canonical) != wire::DataStatus::ok) return 1;
        std::cout << "Explicit plaintext subset only; unauthenticated; no TX authority\n"
                  << "Text bytes " << data.length << " | Canonical Data bytes " << canonical.length
                  << " | Reply ID " << data.reply_id << " | Plaintext text budget "
                  << wire::text_budget(data.reply_id, data.has_bitfield, data.bitfield) << '\n';
        return 0;
    }
    if (protocol == "mt-routing") {
        wire::RoutingData data{};
        const auto status = wire::decode_routing_hex(argv[2], data);
        if (status != wire::DataStatus::ok) {
            std::cerr << "Rejected: " << wire::data_status_name(status) << '\n';
            return 1;
        }
        std::cout << "Explicit routing plaintext subset only; unauthenticated; not a delivery "
                     "receipt; no TX authority\n"
                  << "Request ID " << data.request_id << " | Reported reason "
                  << unsigned(data.reason) << '\n';
        return 0;
    }
    const auto n = protocol == "mt"   ? Network::meshtastic
                   : protocol == "mc" ? Network::meshcore
                                      : static_cast<Network>(255);
    wire::Frame frame{};
    const auto s = wire::decode_hex(n, argv[2], frame);
    if (s != wire::Status::ok) {
        std::cerr << "Rejected: " << wire::status_name(s) << '\n';
        return 1;
    }
    wire::Envelope e{};
    if (wire::inspect(frame, e) != wire::Status::ok) return 1;
    std::cout << (n == Network::meshcore ? "MeshCore" : "Meshtastic")
              << " structural envelope only; payload unverified; no TX authority\n";
    std::cout << "Frame bytes " << frame.length << " | opaque payload bytes " << e.payload_length
              << '\n';
    if (n == Network::meshcore)
        std::cout << "Route " << unsigned(e.route) << " | Type " << unsigned(e.type) << " | Hops "
                  << unsigned(e.hops) << " | Hash width " << unsigned(e.hash_width)
                  << " | Path bytes " << e.path_length << '\n';
    else
        std::cout << "Destination " << e.destination << " | Sender " << e.sender << " | Packet ID "
                  << e.packet_id << " | Hop limit " << unsigned(e.hop_limit) << " | Hop start "
                  << unsigned(e.hop_start) << " | Want ACK " << e.want_ack << " | Via MQTT "
                  << e.via_mqtt << '\n';
    return 0;
}
