#pragma once
#include "FreeRTOS.h"
#include <mutex>
using SemaphoreHandle_t = std::mutex*;
inline SemaphoreHandle_t xSemaphoreCreateMutex() {
    static std::mutex all[8];
    static unsigned made = 0;
    return made < 8 ? &all[made++] : nullptr;
}
inline BaseType_t xSemaphoreTake(SemaphoreHandle_t m, TickType_t) {
    m->lock();
    return pdTRUE;
}
inline BaseType_t xSemaphoreGive(SemaphoreHandle_t m) {
    m->unlock();
    return pdTRUE;
}
