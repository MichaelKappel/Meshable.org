#pragma once
// The records that make up one identity, by their store names (v0.1.238).
//
// One place for each record's name and largest size, shared by the app that
// writes the records, the NVS store and the identity store that carries them
// on an SD card. Before this, the identity store repeated the sizes by hand;
// a record that grew could then have been refused by a card without notice.
#include "card.hpp"
#include "../mesh/meshcore_node.hpp"
#include "../mesh/node.hpp"
#include <cstddef>

namespace meshable::contacts::records {

// The contacts record (Saved, record v2 in book.hpp): ID, name, contacts,
// settings for both networks. Its largest size is saved_max.
inline constexpr const char* contacts = "contacts";

// The key secret: the Meshtastic private key, from which the MeshCore
// identity is derived.
inline constexpr const char* secret = "meshkey";
inline constexpr std::size_t secret_size = 32;

// Meshtastic keys learned from other nodes: version 1 | count | count x
// (node LE32 | key 32).
inline constexpr const char* mesh_peers = "meshpeers";
inline constexpr std::size_t mesh_peer_size = 4 + 32;
inline constexpr std::size_t mesh_peers_max = 2 + mesh::Node::peers_capacity * mesh_peer_size;

// MeshCore people, paths and the clock, in CoreNode's own format.
inline constexpr const char* core_peers = "corepeers";
inline constexpr std::size_t core_peers_max = mesh::CoreNode::saved_max;

// Hashtag channels: "MCH" 1, then per slot a length byte and the name (with
// "#"). Slot 0 is Public and is not saved.
inline constexpr const char* channels = "corechans";
inline constexpr std::size_t hashtag_slots = mesh::CoreNode::channels_capacity - 1;
inline constexpr std::size_t channels_max = 4 + hashtag_slots * (1 + name_max);

}  // namespace meshable::contacts::records
