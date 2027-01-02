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

// Names of people heard on Meshtastic who are not contacts (v0.1.249), so they
// are not numbers again after a restart: version 1 | count | count x (node
// LE32 | length | name).
inline constexpr const char* mesh_names = "meshnames";
inline constexpr std::size_t heard_names = 16;
inline constexpr std::size_t mesh_names_max = 2 + heard_names * (4 + 1 + name_max);

// MeshCore people, paths and the clock, in CoreNode's own format.
inline constexpr const char* core_peers = "corepeers";
inline constexpr std::size_t core_peers_max = mesh::CoreNode::saved_max;

// Names of MeshCore repeaters (v0.1.250), in CoreNode's own format.
inline constexpr const char* core_places = "corereps";
inline constexpr std::size_t core_places_max = mesh::CoreNode::places_max;

// Hashtag channels: "MCH" 1, then per slot a length byte and the name (with
// "#"). Slot 0 is Public and is not saved.
inline constexpr const char* channels = "corechans";
inline constexpr std::size_t hashtag_slots = 4;
inline constexpr std::size_t channels_max = 4 + hashtag_slots * (1 + name_max);

// Private MeshCore channels and their keys (v0.1.250), core_channels.hpp.
inline constexpr const char* channel_keys = "corekeys";
inline constexpr std::size_t private_slots = 4;
inline constexpr std::size_t channel_keys_max = 4 + private_slots * (1 + name_max + 16);
static_assert(hashtag_slots + private_slots + 1 == mesh::CoreNode::channels_capacity);

// Places the owner keeps and the home zone (v0.1.256), my_places.hpp. Together
// they fit into the 256 bytes every version since v0.1.236 has left free for
// new records on a card, so an older one still reads it.
inline constexpr const char* my_places = "myplaces";
inline constexpr std::size_t my_points = 8;
inline constexpr std::size_t my_places_max = 1 + 1 + 8 + 1 + my_points * (8 + 1 + 20);
static_assert(3 + 8 + my_places_max <= 256);

// How far somebody has to go before that is news, and where trackers were looked at
// last (v0.1.268), place_news.hpp. In the 256 bytes that v0.1.256 and later leave.
inline constexpr const char* place_news = "placenews";
inline constexpr std::size_t place_news_people = 16;  // as many as there are contacts
inline constexpr std::size_t place_news_max = 2 + place_news_people * (4 + 1 + 8);
static_assert(3 + 9 + place_news_max <= 256);

}  // namespace meshable::contacts::records
