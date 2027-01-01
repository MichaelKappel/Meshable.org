#pragma once
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif
// One line of the log, kept until a computer reads it (main/log.cpp).
void device_log(char level, const char* tag, const char* format, ...)
    __attribute__((format(printf, 3, 4)));
#ifdef __cplusplus
}
#endif
#define ESP_LOGE(tag, ...) device_log('E', tag, __VA_ARGS__)
#define ESP_LOGW(tag, ...) device_log('W', tag, __VA_ARGS__)
#define ESP_LOGI(tag, ...) device_log('I', tag, __VA_ARGS__)
#define ESP_LOGD(tag, ...) \
    do {                   \
    } while (0)
