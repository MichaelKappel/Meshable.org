#pragma once
#include "FreeRTOS.h"
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <vector>
// API-shape double (v0.1.235). By default no queue is ever created on the
// host, so the crypto worker falls back to running jobs at once. With
// `sdk_queue_stub::real` set (v0.1.242, the worker test) queues are real:
// bounded, copied items, sends never wait, a receive with portMAX_DELAY
// blocks until an item arrives. Queues are never deleted (as on the device)
// but stay reachable, so leak checks pass.
using UBaseType_t = unsigned;
namespace sdk_queue_stub {
inline bool real{};
inline bool refuse{};  // with real: xQueueCreate fails (no memory)
struct Queue {
    std::mutex lock;
    std::condition_variable ready;
    std::deque<std::vector<unsigned char>> items;
    std::size_t depth{}, size{};
};
// Every queue stays reachable (and alive while a detached task waits on it).
inline std::vector<Queue*>* const made = new std::vector<Queue*>;
}  // namespace sdk_queue_stub
using QueueHandle_t = sdk_queue_stub::Queue*;
inline QueueHandle_t xQueueCreate(UBaseType_t depth, UBaseType_t size) {
    if (!sdk_queue_stub::real || sdk_queue_stub::refuse) return nullptr;
    auto* q = new sdk_queue_stub::Queue;
    q->depth = depth;
    q->size = size;
    sdk_queue_stub::made->push_back(q);
    return q;
}
inline BaseType_t xQueueSend(QueueHandle_t q, const void* item, TickType_t) {
    if (!q) return pdFAIL;
    std::lock_guard<std::mutex> hold(q->lock);
    if (q->items.size() >= q->depth) return pdFAIL;
    const auto* p = static_cast<const unsigned char*>(item);
    q->items.emplace_back(p, p + q->size);
    q->ready.notify_one();
    return pdTRUE;
}
inline BaseType_t xQueueReceive(QueueHandle_t q, void* out, TickType_t wait) {
    if (!q) return pdFAIL;
    std::unique_lock<std::mutex> hold(q->lock);
    if (q->items.empty() && wait != portMAX_DELAY) return pdFAIL;
    q->ready.wait(hold, [q] { return !q->items.empty(); });
    std::memcpy(out, q->items.front().data(), q->size);
    q->items.pop_front();
    return pdTRUE;
}
inline BaseType_t xQueueOverwrite(QueueHandle_t q, const void* item) {
    if (!q) return pdFAIL;
    {
        std::lock_guard<std::mutex> hold(q->lock);
        q->items.clear();
    }
    return xQueueSend(q, item, 0);
}
inline UBaseType_t uxQueueMessagesWaiting(QueueHandle_t q) {
    if (!q) return 0;
    std::lock_guard<std::mutex> hold(q->lock);
    return static_cast<UBaseType_t>(q->items.size());
}
// Static queues (v0.1.243, Bluetooth): the same model, always real.
struct StaticQueue_t {};
inline QueueHandle_t xQueueCreateStatic(UBaseType_t depth, UBaseType_t size, std::uint8_t*,
                                        StaticQueue_t*) {
    auto* q = new sdk_queue_stub::Queue;
    q->depth = depth;
    q->size = size;
    sdk_queue_stub::made->push_back(q);
    return q;
}
inline BaseType_t xQueueReset(QueueHandle_t q) {
    std::lock_guard<std::mutex> hold(q->lock);
    q->items.clear();
    return pdPASS;
}
inline UBaseType_t uxQueueSpacesAvailable(QueueHandle_t q) {
    std::lock_guard<std::mutex> hold(q->lock);
    return static_cast<UBaseType_t>(q->depth - q->items.size());
}
