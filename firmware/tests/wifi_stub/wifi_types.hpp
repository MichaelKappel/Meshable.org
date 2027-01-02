#pragma once
// Names and shapes of ESP-IDF's Wi-Fi, events and TLS as far as idf_wifi.hpp
// uses them, for wifi_world.hpp (which behaves) and tests/idf_stub (which does
// not). The includer has esp_err_t.
#include <cstdint>

using esp_event_base_t = const char*;
using esp_event_handler_t = void (*)(void*, esp_event_base_t, std::int32_t, void*);
using esp_event_handler_instance_t = void*;
inline const char* const WIFI_EVENT = "wifi";
inline const char* const IP_EVENT = "ip";
inline constexpr std::int32_t ESP_EVENT_ANY_ID = -1;
enum {
    WIFI_EVENT_STA_CONNECTED = 4,
    WIFI_EVENT_STA_DISCONNECTED = 5,
    WIFI_EVENT_AP_STACONNECTED = 14,
    WIFI_EVENT_AP_STADISCONNECTED = 15,
    IP_EVENT_STA_GOT_IP = 0
};
struct wifi_event_sta_disconnected_t {
    std::uint8_t reason;
};
struct ip_event_got_ip_t {
    struct {
        struct {
            std::uint32_t addr;
        } gw;
    } ip_info;
};
enum wifi_err_reason_t {
    WIFI_REASON_AUTH_FAIL = 202,
    WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT = 15,
    WIFI_REASON_HANDSHAKE_TIMEOUT = 204,
    WIFI_REASON_MIC_FAILURE = 14,
    WIFI_REASON_802_1X_AUTH_FAILED = 23,
    WIFI_REASON_NO_AP_FOUND = 201,
    WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY = 210,
    WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD = 211,
    WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD = 212,
    WIFI_REASON_BEACON_TIMEOUT = 200
};

// ---- Wi-Fi -------------------------------------------------------------------------------
enum wifi_mode_t { WIFI_MODE_STA = 1, WIFI_MODE_AP = 2 };
enum wifi_interface_t { WIFI_IF_STA, WIFI_IF_AP };
enum wifi_storage_t { WIFI_STORAGE_FLASH, WIFI_STORAGE_RAM };
enum wifi_ps_type_t { WIFI_PS_NONE };
enum wifi_auth_mode_t { WIFI_AUTH_OPEN = 0, WIFI_AUTH_WPA2_PSK = 3 };
enum wifi_cipher_type_t { WIFI_CIPHER_TYPE_CCMP = 4 };
enum { WPA3_SAE_PWE_BOTH = 3, WIFI_ALL_CHANNEL_SCAN = 1, WIFI_CONNECT_AP_BY_SIGNAL = 0 };
struct wifi_init_config_t {
    int nvs_enable;
};
#define WIFI_INIT_CONFIG_DEFAULT() \
    wifi_init_config_t {           \
        1                          \
    }
union wifi_config_t {
    struct {
        std::uint8_t ssid[32], password[64];
        std::uint8_t ssid_len, channel;
        wifi_auth_mode_t authmode;
        wifi_cipher_type_t pairwise_cipher;
        std::uint8_t max_connection;
        std::uint16_t beacon_interval;
    } ap;
    struct {
        std::uint8_t ssid[32], password[64];
        struct {
            wifi_auth_mode_t authmode;
        } threshold;
        struct {
            bool capable;
        } pmf_cfg;
        int sae_pwe_h2e, scan_method, sort_method;
        std::uint8_t failure_retry_cnt;
    } sta;
};
struct wifi_scan_config_t {
    int any;
};
struct wifi_ap_record_t {
    std::uint8_t ssid[33];
    std::int8_t rssi;
    wifi_auth_mode_t authmode;
};
struct esp_netif_t {
    int device;
};

// ---- TLS -----------------------------------------------------------------------------
inline constexpr int ESP_TLS_ERR_SSL_WANT_READ = -0x6900, ESP_TLS_ERR_SSL_WANT_WRITE = -0x6880;
using esp_crt_bundle_t = esp_err_t (*)(void*);
inline esp_err_t esp_crt_bundle_attach(void*) {
    return ESP_OK;
}
struct esp_tls_cfg_t {
    esp_crt_bundle_t crt_bundle_attach;
    int timeout_ms;
};
struct esp_tls_t {
    int fd{-1};
};
