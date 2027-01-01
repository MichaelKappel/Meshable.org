#pragma once
#include "esp_log.h"
#include <cstddef>
namespace meshable::device_log_lines {
// Takes the oldest characters that nobody has read.
std::size_t read(char* to, std::size_t n);
}  // namespace meshable::device_log_lines
