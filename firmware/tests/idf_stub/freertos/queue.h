#pragma once
#include "FreeRTOS.h"
// API-shape double only (v0.1.235): no queue is ever created on the host, so
// the crypto worker falls back to running jobs at once.
using QueueHandle_t = void*;
using UBaseType_t = unsigned;
inline QueueHandle_t xQueueCreate(UBaseType_t, UBaseType_t) {
    return nullptr;
}
inline BaseType_t xQueueSend(QueueHandle_t, const void*, TickType_t) {
    return pdFAIL;
}
inline BaseType_t xQueueReceive(QueueHandle_t, void*, TickType_t) {
    return pdFAIL;
}
