#pragma once
#include <stdlib.h>
// This chip has one kind of memory.
#define MALLOC_CAP_SPIRAM 0
#define MALLOC_CAP_8BIT 0
#define MALLOC_CAP_INTERNAL 0
static inline void* heap_caps_malloc(size_t n, unsigned caps) {
    (void)caps;
    return malloc(n);
}
static inline void heap_caps_free(void* p) {
    free(p);
}
