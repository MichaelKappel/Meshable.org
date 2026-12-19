#pragma once
// Firmware version shown to users and carried in contact cards. Must match
// the CMake project version; the contacts host test checks both.
#include "contacts/card.hpp"

namespace meshable {
inline constexpr char version_text[] = "0.1.213";
inline constexpr contacts::Version firmware_version{0, 1, 213};
}  // namespace meshable
