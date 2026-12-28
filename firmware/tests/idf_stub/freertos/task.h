#pragma once
#include "FreeRTOS.h"
#include <mutex>
#include <thread>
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
inline TickType_t xTaskGetTickCount() {
    return 0;
}
inline unsigned uxTaskGetStackHighWaterMark(TaskHandle_t) {
    return 4096;
}
namespace sdk_task_stub {
inline bool accept_worker{};
// v0.1.242, the worker test: accepted tasks really run, each on its own
// detached host thread (tasks never return on the device either).
inline bool spawn{};
inline BaseType_t last_core{-1};
}  // namespace sdk_task_stub
inline BaseType_t xTaskCreate(void (*fn)(void*), const char*, unsigned, void* arg, unsigned,
                              TaskHandle_t*) {
    if (!sdk_task_stub::accept_worker) return pdFAIL;
    if (sdk_task_stub::spawn) std::thread(fn, arg).detach();
    return pdPASS;
}
inline void vTaskDelete(TaskHandle_t) {}
inline BaseType_t xTaskCreatePinnedToCore(void (*fn)(void*), const char*, unsigned, void* arg,
                                          unsigned, TaskHandle_t*, BaseType_t core) {
    if (!sdk_task_stub::accept_worker) return pdFAIL;
    sdk_task_stub::last_core = core;
    if (sdk_task_stub::spawn) std::thread(fn, arg).detach();
    return pdPASS;
}
#ifndef portNUM_PROCESSORS
#define portNUM_PROCESSORS 2
#endif
