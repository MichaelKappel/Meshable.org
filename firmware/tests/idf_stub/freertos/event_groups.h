#pragma once
// API-shape double: Wi-Fi never starts here (tests/wifi_stub has one that does).
#include "FreeRTOS.h"
using EventBits_t = std::uint32_t;
struct EventGroupDouble {};
using EventGroupHandle_t = EventGroupDouble*;
inline EventGroupHandle_t xEventGroupCreate() {
    return nullptr;
}
inline EventBits_t xEventGroupSetBits(EventGroupHandle_t, EventBits_t) {
    return 0;
}
inline EventBits_t xEventGroupClearBits(EventGroupHandle_t, EventBits_t) {
    return 0;
}
inline EventBits_t xEventGroupWaitBits(EventGroupHandle_t, EventBits_t, BaseType_t, BaseType_t,
                                       TickType_t) {
    return 0;
}
