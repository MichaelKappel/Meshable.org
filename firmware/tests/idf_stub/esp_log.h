#pragma once
// Deliberately tiny logging sink for the exact detached native entry point.
void stub_log(const char*, const char*, const char*);
// String-argument lines still reach the test's stub_log; other lines (no
// argument, an error code, a row number) are dropped.
inline void stub_log_any(const char* tag, const char* format, const char* arg) {
    stub_log(tag, format, arg);
}
inline void stub_log_any(const char* tag, const char* format, char* arg) {
    stub_log(tag, format, arg);
}
template <class... A>
inline void stub_log_any(const char*, const char*, A...) {}
#define ESP_LOGI(tag, ...) stub_log_any(tag, __VA_ARGS__)
#define ESP_LOGW(tag, ...) stub_log_any(tag, __VA_ARGS__)
#define ESP_LOGE(tag, ...) stub_log_any(tag, __VA_ARGS__)
typedef enum {
    ESP_LOG_NONE,
    ESP_LOG_ERROR,
    ESP_LOG_WARN,
    ESP_LOG_INFO,
    ESP_LOG_DEBUG,
    ESP_LOG_VERBOSE
} esp_log_level_t;
inline void esp_log_level_set(const char*, esp_log_level_t) {}
