#pragma once
#include "FreeRTOS.h"
#include <mutex>
// API-shape double only: no RTOS scheduling, timed waits, priority or ISR model.
namespace sdk_task_stub {
struct Task {
    std::mutex lock;
    bool pending{};
    std::uint32_t value{};
};
inline thread_local Task* current{};
}  // namespace sdk_task_stub
using TaskHandle_t = sdk_task_stub::Task*;
enum eNotifyAction { eSetValueWithoutOverwrite };
inline TaskHandle_t xTaskGetCurrentTaskHandle() {
    return sdk_task_stub::current;
}
inline BaseType_t xTaskNotify(TaskHandle_t task, std::uint32_t value, eNotifyAction) {
    if (!task) return pdFAIL;
    std::lock_guard<std::mutex> lock(task->lock);
    if (task->pending) return pdFAIL;
    task->pending = true;
    task->value = value;
    return pdPASS;
}
inline BaseType_t xTaskNotifyWait(std::uint32_t clear_entry, std::uint32_t clear_exit,
                                  std::uint32_t* value, TickType_t) {
    auto* task = sdk_task_stub::current;
    if (!task) return pdFALSE;
    std::lock_guard<std::mutex> lock(task->lock);
    if (!task->pending) {
        task->value &= ~clear_entry;
        return pdFALSE;
    }
    if (value) *value = task->value;
    task->value &= ~clear_exit;
    task->pending = false;
    return pdTRUE;
}

inline void vTaskDelay(TickType_t) {}
namespace sdk_task_stub {
inline bool accept_worker{};
}
inline BaseType_t xTaskCreate(void (*)(void*), const char*, unsigned, void*, unsigned,
                              TaskHandle_t*) {
    return sdk_task_stub::accept_worker ? pdPASS : pdFAIL;
}
inline void vTaskDelete(TaskHandle_t) {}
inline BaseType_t xTaskCreatePinnedToCore(void (*)(void*), const char*, unsigned, void*, unsigned,
                                          TaskHandle_t*, BaseType_t) {
    return sdk_task_stub::accept_worker ? pdPASS : pdFAIL;
}
#ifndef portNUM_PROCESSORS
#define portNUM_PROCESSORS 2
#endif
