#pragma once
// Firmware version shown to users and carried in contact cards. A literal
// copy of the CMake project version: change it with tools/version.py, which
// tools/verify_handoff.py checks.
#include "contacts/card.hpp"

namespace meshable {
inline constexpr char version_text[] = "0.1.240";
inline constexpr contacts::Version firmware_version{0, 1, 240};
}  // namespace meshable
