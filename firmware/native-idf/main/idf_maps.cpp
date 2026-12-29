// Built with -O2 (CMakeLists.txt): see idf_maps.hpp.
#include "idf_maps.hpp"

namespace meshable::native_maps {
void work(map::Viewer& what, map::Files& files) noexcept {
    what.work(files);
}
void work(map::Share& what, map::Files& files) noexcept {
    what.work(files);
}
void work(map::Copy& what, map::Files& files) noexcept {
    what.work(files);
}
void work(map::StreetLoader& what, map::Files& files) noexcept {
    what.work(files);
}
}  // namespace meshable::native_maps
