#pragma once
// What the card's task does with maps (v0.1.259), in a source file of its own:
// drawing streets and unpacking their data is the only long arithmetic of this
// firmware, so that one file is built for speed, everything else for size.
#include "meshable/map/copy.hpp"
#include "meshable/map/files.hpp"
#include "meshable/map/share.hpp"
#include "meshable/map/street_loader.hpp"
#include "meshable/map/viewer.hpp"

namespace meshable::native_maps {
#ifdef ESP_PLATFORM
void work(map::Viewer& what, map::Files& files) noexcept;
void work(map::Share& what, map::Files& files) noexcept;
void work(map::Copy& what, map::Files& files) noexcept;
void work(map::StreetLoader& what, map::Files& files) noexcept;
#else  // host tests
template <class What>
void work(What& what, map::Files& files) noexcept {
    what.work(files);
}
#endif
}  // namespace meshable::native_maps
