#pragma once
// Large objects that live as long as the program, in the outer memory
// (v0.1.258). The inner memory is what the radios, their tasks and everything
// moved by DMA need; what only the main loop reads and writes does not.
//
// Not for: buffers handed to a DMA channel, objects an interrupt touches, and
// anything that compares and exchanges in one step (std::atomic does so for
// ++ and compare_exchange): the ESP32-S3 cannot do that out there.
#include <new>
#include <utility>
#include "esp_heap_caps.h"
#include "esp_log.h"

namespace meshable::native_memory {

template <class T, class... Args>
T& outer(Args&&... args) noexcept {
    void* at = heap_caps_aligned_alloc(alignof(T) < 16 ? 16 : alignof(T), sizeof(T),
                                       MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!at) {
        ESP_LOGW("meshable", "Outer memory: %s", "not there; using the inner one");
        at = heap_caps_aligned_alloc(16, sizeof(T), MALLOC_CAP_8BIT);
    }
    if (!at) {
        ESP_LOGE("meshable", "Memory: %s", "too little to start");
        abort();
    }
    return *new (at) T(std::forward<Args>(args)...);
}

}  // namespace meshable::native_memory
