#pragma once
// API-shape double: Wi-Fi never starts here (tests/wifi_stub has one that does).
#include "esp_event.h"
#include <sys/types.h>
inline esp_tls_t* esp_tls_init() {
    return nullptr;
}
inline int esp_tls_conn_destroy(esp_tls_t*) {
    return 0;
}
inline int esp_tls_conn_new_sync(const char*, int, int, const esp_tls_cfg_t*, esp_tls_t*) {
    return -1;
}
inline esp_err_t esp_tls_get_conn_sockfd(esp_tls_t*, int*) {
    return ESP_FAIL;
}
inline ssize_t esp_tls_conn_read(esp_tls_t*, void*, std::size_t) {
    return -1;
}
inline ssize_t esp_tls_conn_write(esp_tls_t*, const void*, std::size_t) {
    return -1;
}
inline ssize_t esp_tls_get_bytes_avail(esp_tls_t*) {
    return 0;
}
