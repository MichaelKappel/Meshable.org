#pragma once
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
// From the chip's own noise, with its correction of bias switched on.
void esp_fill_random(void* out, size_t n);
#ifdef __cplusplus
}
#endif
