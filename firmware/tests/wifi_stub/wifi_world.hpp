#pragma once
// ESP-IDF's Wi-Fi, events, TLS and FreeRTOS as far as idf_wifi.hpp uses them,
// for host tests (v0.1.258): real threads and real sockets on this computer's
// loopback address, and an invented air in which networks are found by name.
//
// Several devices live in one program: a thread belongs to the device of the
// one that started it (`wifi_world::device`).
#include <array>
#include <arpa/inet.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <string>
#include <sys/select.h>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>
#include <vector>

// ---- FreeRTOS -------------------------------------------------------------------------
using BaseType_t = int;
using UBaseType_t = unsigned;
using TickType_t = std::uint32_t;
using EventBits_t = std::uint32_t;
inline constexpr BaseType_t pdTRUE = 1, pdFALSE = 0, pdPASS = 1;
inline constexpr TickType_t portMAX_DELAY = 0xffffffff;
#define pdMS_TO_TICKS(ms) (static_cast<TickType_t>(ms))

namespace wifi_world {
inline thread_local int device = 0;
inline std::array<std::atomic<int>, 8> tasks_of{};  // by device: tasks and events
inline std::atomic<int> tasks{0}, no_task{0}, open_streams{0};
inline std::atomic<unsigned> least_stack{0};
struct Queue {
    std::mutex m;
    std::condition_variable cv;
    std::size_t depth{}, size{};
    std::deque<std::vector<std::uint8_t>> items;
};
struct Group {
    std::mutex m;
    std::condition_variable cv;
    EventBits_t bits{};
};
// Handles live as long as the program, as they do on the device.
template <class T>
T* kept() {
    static std::mutex m;
    static std::deque<T> all;
    std::lock_guard<std::mutex> lock(m);
    return &all.emplace_back();
}
template <class Lock, class Done>
bool wait(std::condition_variable& cv, Lock& lock, TickType_t ticks, Done done) {
    if (ticks == portMAX_DELAY) {
        cv.wait(lock, done);
        return true;
    }
    return cv.wait_for(lock, std::chrono::milliseconds(ticks), done);
}
}  // namespace wifi_world
using QueueHandle_t = wifi_world::Queue*;
using EventGroupHandle_t = wifi_world::Group*;
using SemaphoreHandle_t = std::mutex*;

inline QueueHandle_t xQueueCreate(unsigned depth, unsigned size) {
    auto* q = wifi_world::kept<wifi_world::Queue>();
    q->depth = depth;
    q->size = size;
    return q;
}
inline BaseType_t xQueueOverwrite(QueueHandle_t q, const void* item) {
    std::lock_guard<std::mutex> lock(q->m);
    q->items.clear();
    const auto* b = static_cast<const std::uint8_t*>(item);
    q->items.emplace_back(b, b + q->size);
    q->cv.notify_all();
    return pdTRUE;
}
inline BaseType_t xQueueReceive(QueueHandle_t q, void* out, TickType_t ticks) {
    std::unique_lock<std::mutex> lock(q->m);
    if (!wifi_world::wait(q->cv, lock, ticks, [q] { return !q->items.empty(); })) return pdFALSE;
    std::memcpy(out, q->items.front().data(), q->size);
    q->items.pop_front();
    return pdTRUE;
}
inline UBaseType_t uxQueueMessagesWaiting(QueueHandle_t q) {
    std::lock_guard<std::mutex> lock(q->m);
    return static_cast<UBaseType_t>(q->items.size());
}
inline SemaphoreHandle_t xSemaphoreCreateMutex() {
    return wifi_world::kept<std::mutex>();
}
inline BaseType_t xSemaphoreTake(SemaphoreHandle_t m, TickType_t) {
    m->lock();
    return pdTRUE;
}
inline BaseType_t xSemaphoreGive(SemaphoreHandle_t m) {
    m->unlock();
    return pdTRUE;
}
inline EventGroupHandle_t xEventGroupCreate() {
    return wifi_world::kept<wifi_world::Group>();
}
inline EventBits_t xEventGroupSetBits(EventGroupHandle_t g, EventBits_t bits) {
    std::lock_guard<std::mutex> lock(g->m);
    g->bits |= bits;
    g->cv.notify_all();
    return g->bits;
}
inline EventBits_t xEventGroupClearBits(EventGroupHandle_t g, EventBits_t bits) {
    std::lock_guard<std::mutex> lock(g->m);
    const auto was = g->bits;
    g->bits &= ~bits;
    return was;
}
inline EventBits_t xEventGroupWaitBits(EventGroupHandle_t g, EventBits_t bits, BaseType_t clear,
                                       BaseType_t, TickType_t ticks) {
    std::unique_lock<std::mutex> lock(g->m);
    (void)wifi_world::wait(g->cv, lock, ticks, [g, bits] { return (g->bits & bits) != 0; });
    const auto was = g->bits;
    if (clear) g->bits &= ~bits;
    return was;
}
inline void vTaskDelay(TickType_t ticks) {
    std::this_thread::sleep_for(std::chrono::milliseconds(ticks));
}
inline TickType_t xTaskGetTickCount() {
    return static_cast<TickType_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                       std::chrono::steady_clock::now().time_since_epoch())
                                       .count());
}
inline BaseType_t xTaskCreate(void (*run)(void*), const char*, std::uint32_t stack, void* arg,
                              unsigned, void*) {
    if (wifi_world::no_task) return pdFALSE;
    wifi_world::least_stack = stack;
    ++wifi_world::tasks;
    ++wifi_world::tasks_of[static_cast<std::size_t>(wifi_world::device)];
    std::thread([run, arg, d = wifi_world::device] {
        wifi_world::device = d;
        run(arg);
        --wifi_world::tasks_of[static_cast<std::size_t>(d)];
        --wifi_world::tasks;
    }).detach();
    return pdPASS;
}
inline void vTaskDelete(void*) {}

// ---- errors and the log ------------------------------------------------------------------
using esp_err_t = int;
inline constexpr esp_err_t ESP_OK = 0, ESP_FAIL = -1, ESP_ERR_NO_MEM = 0x101,
                           ESP_ERR_INVALID_STATE = 0x103;
inline const char* esp_err_to_name(esp_err_t) {
    return "error";
}
template <class... Args>
void wifi_world_log(const char*, const char*, Args...) {}
#define ESP_LOGI(...) wifi_world_log(__VA_ARGS__)
#define ESP_LOGW(...) wifi_world_log(__VA_ARGS__)
inline void esp_fill_random(void* out, std::size_t n) {
    static std::atomic<unsigned> seed{1};
    auto* b = static_cast<std::uint8_t*>(out);
    for (std::size_t i = 0; i < n; ++i)
        b[i] = static_cast<std::uint8_t>((seed = seed * 1103515245u + 12345u) >> 16);
}
inline std::uint32_t esp_random() {
    std::uint32_t v;
    esp_fill_random(&v, sizeof v);
    return v;
}

// ---- events ------------------------------------------------------------------------------
#include "wifi_types.hpp"

namespace wifi_world {
struct Handler {
    esp_event_base_t base;
    std::int32_t id;
    esp_event_handler_t run;
    void* arg;
};
struct Radio {
    bool init{}, started{}, own{}, joined{}, nvs{};
    std::string name, key;
    std::vector<Handler*> handlers;
    std::vector<esp_netif_t*> netifs;
    std::size_t scan_at{};
    int power{-1}, channel{}, strength{-50};
    unsigned joins{};
    std::array<std::uint8_t, 6> mac{};
};
inline std::recursive_mutex air;  // everything below
inline std::map<int, Radio> radios;
// Networks nobody here has opened.
struct Router {
    std::string name, key;
    int strength{-50};
    bool gives_address{true};
    unsigned answers_after{};  // ms, as over a weak signal
    int puts_out{};            // so many times, before the first address
};
inline std::vector<Router> routers;
inline std::string fail;  // this call fails, by name
inline std::atomic<int> faults{0};
inline std::atomic<std::uint16_t> site_port{0};
inline bool refuses(const char* name) {
    std::lock_guard<std::recursive_mutex> lock(air);
    if (fail != name) return false;
    ++faults;
    return true;
}
// As the system's event task does: one after the other, in its own thread.
inline void post(int to, esp_event_base_t base, std::int32_t id, std::vector<std::uint8_t> data,
                 unsigned after = 1) {
    ++tasks;
    ++tasks_of[static_cast<std::size_t>(to)];
    std::thread([=]() mutable {
        std::this_thread::sleep_for(std::chrono::milliseconds(after));
        {
            std::lock_guard<std::recursive_mutex> lock(air);
            device = to;
            for (auto* h : std::vector<Handler*>(radios[to].handlers))
                if (h->base == base && (h->id == id || h->id == ESP_EVENT_ANY_ID))
                    h->run(h->arg, base, id, data.data());
        }
        --tasks_of[static_cast<std::size_t>(to)];
        --tasks;
    }).detach();
}
inline void drop(int to, std::uint8_t reason) {
    std::lock_guard<std::recursive_mutex> lock(air);
    radios[to].joined = false;
    post(to, WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, {reason});
}
}  // namespace wifi_world

inline esp_err_t esp_netif_init() {
    return wifi_world::refuses("netif") ? ESP_FAIL : ESP_OK;
}
inline esp_err_t esp_event_loop_create_default() {
    static std::atomic<bool> there{false};
    return there.exchange(true) ? ESP_ERR_INVALID_STATE : ESP_OK;
}
inline esp_netif_t* wifi_world_netif() {
    if (wifi_world::refuses("interface")) return nullptr;
    std::lock_guard<std::recursive_mutex> lock(wifi_world::air);
    auto* n = new esp_netif_t{wifi_world::device};
    wifi_world::radios[wifi_world::device].netifs.push_back(n);
    return n;
}
inline esp_netif_t* esp_netif_create_default_wifi_ap() {
    return wifi_world_netif();
}
inline esp_netif_t* esp_netif_create_default_wifi_sta() {
    return wifi_world_netif();
}
inline void esp_netif_destroy_default_wifi(void* n) {
    std::lock_guard<std::recursive_mutex> lock(wifi_world::air);
    auto& all = wifi_world::radios[wifi_world::device].netifs;
    for (auto i = all.begin(); i != all.end(); ++i)
        if (*i == n) {
            all.erase(i);
            break;
        }
    delete static_cast<esp_netif_t*>(n);
}
inline esp_err_t esp_event_handler_instance_register(esp_event_base_t base, std::int32_t id,
                                                     esp_event_handler_t run, void* arg,
                                                     esp_event_handler_instance_t* out) {
    std::lock_guard<std::recursive_mutex> lock(wifi_world::air);
    auto* h = new wifi_world::Handler{base, id, run, arg};
    wifi_world::radios[wifi_world::device].handlers.push_back(h);
    *out = h;
    return ESP_OK;
}
inline esp_err_t esp_event_handler_instance_unregister(esp_event_base_t, std::int32_t,
                                                       esp_event_handler_instance_t h) {
    std::lock_guard<std::recursive_mutex> lock(wifi_world::air);
    auto& all = wifi_world::radios[wifi_world::device].handlers;
    for (auto i = all.begin(); i != all.end(); ++i)
        if (*i == h) {
            delete *i;
            all.erase(i);
            return ESP_OK;
        }
    return ESP_FAIL;
}
inline esp_err_t esp_wifi_init(const wifi_init_config_t* c) {
    if (wifi_world::refuses("init")) return ESP_ERR_NO_MEM;
    std::lock_guard<std::recursive_mutex> lock(wifi_world::air);
    auto& r = wifi_world::radios[wifi_world::device];
    r.init = true;
    r.power = -1;
    r.nvs = c->nvs_enable;
    return ESP_OK;
}
inline esp_err_t esp_wifi_deinit() {
    std::lock_guard<std::recursive_mutex> lock(wifi_world::air);
    wifi_world::radios[wifi_world::device].init = false;
    return ESP_OK;
}
inline esp_err_t esp_wifi_set_storage(wifi_storage_t s) {
    return s == WIFI_STORAGE_RAM ? ESP_OK : ESP_FAIL;
}
inline esp_err_t esp_wifi_set_mode(wifi_mode_t m) {
    std::lock_guard<std::recursive_mutex> lock(wifi_world::air);
    wifi_world::radios[wifi_world::device].own = m == WIFI_MODE_AP;
    return ESP_OK;
}
inline esp_err_t esp_wifi_set_mac(wifi_interface_t, const std::uint8_t* mac) {
    std::lock_guard<std::recursive_mutex> lock(wifi_world::air);
    std::memcpy(wifi_world::radios[wifi_world::device].mac.data(), mac, 6);
    return mac[0] & 1 ? ESP_FAIL : ESP_OK;
}
inline esp_err_t esp_wifi_set_config(wifi_interface_t i, wifi_config_t* c) {
    std::lock_guard<std::recursive_mutex> lock(wifi_world::air);
    auto& r = wifi_world::radios[wifi_world::device];
    const auto text = [](const std::uint8_t* t, std::size_t most) {
        return std::string(reinterpret_cast<const char*>(t),
                           strnlen(reinterpret_cast<const char*>(t), most));
    };
    r.name = i == WIFI_IF_AP ? text(c->ap.ssid, c->ap.ssid_len) : text(c->sta.ssid, 32);
    r.key = i == WIFI_IF_AP ? text(c->ap.password, 64) : text(c->sta.password, 64);
    r.channel = i == WIFI_IF_AP ? c->ap.channel : 0;
    return ESP_OK;
}
inline esp_err_t esp_wifi_start() {
    if (wifi_world::refuses("start")) return ESP_FAIL;
    std::lock_guard<std::recursive_mutex> lock(wifi_world::air);
    wifi_world::radios[wifi_world::device].started = true;
    return ESP_OK;
}
inline esp_err_t esp_wifi_stop() {
    std::lock_guard<std::recursive_mutex> lock(wifi_world::air);
    auto& me = wifi_world::radios[wifi_world::device];
    // Whoever is in this network is told, and whoever's network it was.
    for (auto& [d, r] : wifi_world::radios) {
        if (d == wifi_world::device || r.name != me.name || !r.started) continue;
        if (me.own && r.joined) wifi_world::drop(d, WIFI_REASON_BEACON_TIMEOUT);
        if (me.joined && r.own) wifi_world::post(d, WIFI_EVENT, WIFI_EVENT_AP_STADISCONNECTED, {});
    }
    me.started = me.joined = false;
    return ESP_OK;
}
enum wifi_bandwidth_t { WIFI_BW_HT20 = 1, WIFI_BW_HT40 };
inline esp_err_t esp_wifi_set_bandwidth(wifi_interface_t, wifi_bandwidth_t) {
    return ESP_OK;
}
inline esp_err_t esp_wifi_set_max_tx_power(std::int8_t p) {
    std::lock_guard<std::recursive_mutex> lock(wifi_world::air);
    wifi_world::radios[wifi_world::device].power = p;
    return ESP_OK;
}
inline esp_err_t esp_wifi_set_ps(wifi_ps_type_t) {
    return ESP_OK;
}
inline esp_err_t esp_wifi_connect() {
    using namespace wifi_world;
    if (refuses("connect")) return ESP_FAIL;
    std::lock_guard<std::recursive_mutex> lock(air);
    auto& me = radios[device];
    bool there = false, in = false, address = true, out = false;
    unsigned after = 0;
    for (auto& [d, r] : radios)
        if (d != device && r.own && r.started && r.name == me.name) {
            there = true;
            in = r.key == me.key;
            if (in) post(d, WIFI_EVENT, WIFI_EVENT_AP_STACONNECTED, {});
        }
    for (auto& r : routers)
        if (r.name == me.name) {
            there = true;
            in = r.key == me.key;
            address = r.gives_address;
            after = r.answers_after;
            out = in && r.puts_out > 0;
            r.puts_out -= out;
            me.strength = r.strength;
        }
    if (!in) {
        drop(device, there ? WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT : WIFI_REASON_NO_AP_FOUND);
        return ESP_OK;
    }
    me.joined = true;
    ++me.joins;
    post(device, WIFI_EVENT, WIFI_EVENT_STA_CONNECTED, {});
    if (out) {
        me.joined = false;
        post(device, WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, {WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT},
             20);
        return ESP_OK;
    }
    if (!address) return ESP_OK;
    ip_event_got_ip_t e{};
    e.ip_info.gw.addr = htonl(INADDR_LOOPBACK);
    std::vector<std::uint8_t> data(sizeof e);
    std::memcpy(data.data(), &e, sizeof e);
    post(device, IP_EVENT, IP_EVENT_STA_GOT_IP, data, 1 + after);
    return ESP_OK;
}
inline esp_err_t esp_wifi_disconnect() {
    wifi_world::drop(wifi_world::device, 8);
    return ESP_OK;
}
inline esp_err_t esp_wifi_sta_get_ap_info(wifi_ap_record_t* out) {
    std::lock_guard<std::recursive_mutex> lock(wifi_world::air);
    const auto& me = wifi_world::radios[wifi_world::device];
    if (!me.joined) return ESP_FAIL;
    out->rssi = static_cast<std::int8_t>(me.strength);
    return ESP_OK;
}
inline esp_err_t esp_wifi_scan_start(const wifi_scan_config_t*, bool) {
    if (wifi_world::refuses("scan")) return ESP_FAIL;
    std::lock_guard<std::recursive_mutex> lock(wifi_world::air);
    wifi_world::radios[wifi_world::device].scan_at = 0;
    return ESP_OK;
}
inline esp_err_t esp_wifi_scan_get_ap_record(wifi_ap_record_t* out) {
    using namespace wifi_world;
    std::lock_guard<std::recursive_mutex> lock(air);
    std::vector<Router> all = routers;
    for (auto& [d, r] : radios)
        if (d != device && r.own && r.started) all.push_back({r.name, r.key, -70, true});
    auto& at = radios[device].scan_at;
    if (at >= all.size()) return ESP_FAIL;
    *out = {};
    std::strncpy(reinterpret_cast<char*>(out->ssid), all[at].name.c_str(), 32);
    out->rssi = static_cast<std::int8_t>(all[at].strength);
    out->authmode = all[at].key.empty() ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK;
    ++at;
    return ESP_OK;
}
inline esp_err_t esp_wifi_clear_ap_list() {
    return ESP_OK;
}

// ---- TLS: a plain stream to a server of the test ---------------------------------------------
inline esp_tls_t* esp_tls_init() {
    ++wifi_world::open_streams;
    return new esp_tls_t;
}
inline int esp_tls_conn_destroy(esp_tls_t* t) {
    if (t->fd >= 0) ::close(t->fd);
    delete t;
    --wifi_world::open_streams;
    return 0;
}
inline int esp_tls_conn_new_sync(const char* host, int n, int port, const esp_tls_cfg_t* c,
                                 esp_tls_t* t) {
    if (std::string(host, static_cast<std::size_t>(n)) != "meshable.org" || port != 443 ||
        !c->crt_bundle_attach || !wifi_world::site_port)
        return -1;
    t->fd = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(wifi_world::site_port);
    to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    return ::connect(t->fd, reinterpret_cast<sockaddr*>(&to), sizeof to) == 0 ? 1 : -1;
}
inline esp_err_t esp_tls_get_conn_sockfd(esp_tls_t* t, int* fd) {
    *fd = t->fd;
    return ESP_OK;
}
inline ssize_t esp_tls_conn_read(esp_tls_t* t, void* out, std::size_t n) {
    const auto got = ::recv(t->fd, out, n, 0);
    return got < 0 && errno == EAGAIN ? ESP_TLS_ERR_SSL_WANT_READ : got;
}
inline ssize_t esp_tls_conn_write(esp_tls_t* t, const void* d, std::size_t n) {
    const auto went = ::send(t->fd, d, n, MSG_NOSIGNAL);
    return went < 0 && errno == EAGAIN ? ESP_TLS_ERR_SSL_WANT_WRITE : went;
}
inline ssize_t esp_tls_get_bytes_avail(esp_tls_t*) {
    return 0;
}
