#pragma once
// What a device tells of itself, made from its record: the card others get, and
// how its radios are set. One place for every Meshable device (v0.1.264), with a
// screen or without.
#include "../mesh/meshcore_node.hpp"
#include "../mesh/node.hpp"
#include "records.hpp"
#include "link.hpp"

namespace meshable::contacts::self {

// The Meshtastic number of an identity: the first of its words that may be one.
inline std::uint32_t node_from(const DeviceId& id) noexcept {
    for (std::size_t at = 0; at + 4 <= id.size(); at += 4) {
        const auto n = base::little32(id.data() + at);
        if (mesh::valid_node(n)) return n;
    }
    return 0;
}
inline Card card(const Saved& s, Model model, Version firmware,
                 const mesh::ed25519::PublicKey& meshcore_key) noexcept {
    Card c{};
    c.id = s.id;
    c.model = model;
    c.firmware = firmware;
    c.name = s.name;
    c.settings = s.settings;
    c.node = node_from(s.id);
    c.meshcore_key = meshcore_key;
    return c;
}
// `key` and `pub`: null while they are not made yet; then nothing is private.
inline mesh::NodeConfig node_config(const Saved& s, Model model, const mesh::x25519::Key* key,
                                    const mesh::x25519::Key* pub) noexcept {
    mesh::NodeConfig cfg{};
    const auto* region = meshtastic::region(s.settings.meshtastic.region);
    cfg.licensed = region && region->licensed;
    cfg.pki = key && pub;
    if (key) cfg.private_key = *key;
    if (pub) cfg.public_key = *pub;
    cfg.settings = s.settings.meshtastic;
    cfg.channel = s.channel;
    cfg.node = node_from(s.id);
    mesh::meshtastic::node_id(cfg.node, cfg.user.id);
    cfg.user.long_name.assign(s.name.chars.data());
    // Short name: the last four hex digits of the node, as Meshtastic does.
    cfg.user.short_name.assign(std::string_view(cfg.user.id + 5, 4));
    cfg.user.hw_model = model == Model::pager        ? mesh::meshtastic::hw_t_lora_pager
                        : model == Model::tdeck_plus ? mesh::meshtastic::hw_t_deck
                                                     : mesh::meshtastic::hw_private;
    cfg.relay = s.relay;
    cfg.user.role = s.relay ? mesh::meshtastic::role_client : mesh::meshtastic::role_client_mute;
    return cfg;
}
inline mesh::CoreConfig core_config(const Saved& s, const mesh::ed25519::PublicKey& pub,
                                    const mesh::ed25519::PrivateKey& prv) noexcept {
    mesh::CoreConfig cfg{};
    cfg.settings = s.settings.meshcore;
    cfg.public_key = pub;
    cfg.private_key = prv;
    cfg.name.assign(s.name.view());
    cfg.relay = s.relay;
    return cfg;
}
inline bool same(const mesh::NodeConfig& a, const mesh::NodeConfig& b) noexcept {
    return a.settings == b.settings && a.channel == b.channel && a.node == b.node &&
           a.user.long_name == b.user.long_name && a.pki == b.pki && a.private_key == b.private_key;
}
inline bool same(const mesh::CoreConfig& a, const mesh::CoreConfig& b) noexcept {
    return a.settings == b.settings && a.public_key == b.public_key && a.name == b.name;
}

// The MeshCore keys of an identity, made from its one secret (v0.1.232). Slow.
inline bool core_identity(const mesh::x25519::Key& secret, mesh::ed25519::PublicKey& pub,
                          mesh::ed25519::PrivateKey& prv) noexcept {
    static constexpr char label[] = "meshable meshcore identity v1";
    bool ok = false;
    for (std::uint8_t counter = 0; counter < 32 && !ok; ++counter) {
        mesh::Sha256 h;
        h.update(reinterpret_cast<const std::uint8_t*>(label), sizeof label - 1);
        h.update(secret.data(), secret.size());
        h.update(&counter, 1);
        mesh::ed25519::keypair(h.finish(), pub, prv);
        ok = pub[0] != 0 && pub[0] != 0xff;
    }
    return ok;
}

// ---- learned Meshtastic keys across restarts (v0.1.223) ---------------------
// Record "meshpeers" (records.hpp): version 1 | count | count x (node LE32 | key 32).
inline void restore_peers(Store& store, mesh::Node& node) noexcept {
    constexpr auto size = records::mesh_peer_size;
    std::uint8_t buf[records::mesh_peers_max];
    std::size_t n = sizeof buf;
    if (!store.load_blob(records::mesh_peers, buf, n) || n < 2 || buf[0] != 1 ||
        n != 2u + buf[1] * size || buf[1] > mesh::Node::peers_capacity)
        return;
    for (std::size_t i = 0; i < buf[1]; ++i) {
        const std::uint8_t* e = buf + 2 + i * size;
        mesh::x25519::Key k{};
        std::memcpy(k.data(), e + 4, k.size());
        node.restore_key(base::little32(e), k);
    }
}
// Fills `buf`; how much of it.
inline std::size_t peers_record(const mesh::Node& node,
                                std::uint8_t (&buf)[records::mesh_peers_max]) noexcept {
    std::array<mesh::Node::PinnedKey, mesh::Node::peers_capacity> keys{};
    const auto count = node.pinned_keys(keys);
    constexpr auto size = records::mesh_peer_size;
    buf[0] = 1;
    buf[1] = static_cast<std::uint8_t>(count);
    for (std::size_t i = 0; i < count; ++i) {
        base::put_little32(buf + 2 + i * size, keys[i].node);
        std::memcpy(buf + 6 + i * size, keys[i].key.data(), 32);
    }
    return 2 + count * size;
}

}  // namespace meshable::contacts::self
