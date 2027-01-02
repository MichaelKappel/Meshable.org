#pragma once
// Wi-Fi on the ESP32-S3 for passing maps on (v0.1.258): a network of our own
// for a device, a phone or a computer nearby, or somebody's network that leads
// to the website. See meshable/map/net.hpp and lanes.hpp.
//
// Starting Wi-Fi takes longer than the 100 ms the main loop may be away, and
// signing in on a website takes seconds, so a task of its own does both. It
// lives only while Wi-Fi is on. Nothing is kept by the driver: names and keys
// are handed in each time.
//
// Three tasks meet here:
//   the main loop   host(), join(), look(), off(), state() ...
//   the Wi-Fi task  everything that takes long
//   the card's task Near and Site: sockets, never longer than Lanes::wait
// `lock_` keeps the last two apart, so that nothing is closed under a reader.
#include "meshable/map/net.hpp"
#include <atomic>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_crt_bundle.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_tls.h"
#include "esp_wifi.h"
#include "lwip/sockets.h"

namespace meshable::native_wifi {

class IdfWifi final : public map::Net {
public:
    IdfWifi() noexcept : near_(*this), site_(*this) {}
    IdfWifi(const IdfWifi&) = delete;
    IdfWifi& operator=(const IdfWifi&) = delete;

    bool host(const char* name, const char* key) noexcept override {
        return command(Op::host, name, key, false);
    }
    bool join(const char* name, const char* key, bool far) noexcept override {
        return command(Op::join, name, key, far);
    }
    bool look() noexcept override { return command(Op::look, "", "", false); }
    void off() noexcept override {
        if (asked_ && (last_ != Op::off || state() != State::off))
            (void)command(Op::off, "", "", false);
    }
    State state() const noexcept override {
        return asked_ == finished_.load() ? state_.load() : State::busy;
    }
    Fault fault() const noexcept override { return fault_.load(); }
    unsigned guests() const noexcept override { return guests_.load(); }
    int signal() const noexcept override { return heard_.load(); }
    std::size_t found(Found* out, std::size_t room) const noexcept override {
        if (state() == State::busy) return 0;
        const auto n = found_size_ < room ? found_size_ : room;
        for (std::size_t i = 0; i < n; ++i)
            out[i] = found_[i];
        return n;
    }
    map::Lanes& nearby() noexcept override { return near_; }
    map::Lanes& site(const char* host) noexcept override {
        site_.host = host;
        return site_;
    }

private:
    enum class Op : std::uint8_t { off, host, join, look };
    struct Command {
        Op op{};
        bool far{};
        std::uint32_t number{};
        char name[name_max + 1]{}, key[key_max + 1]{};
    };
    static constexpr const char* tag = "meshable_wifi";
    static constexpr EventBits_t got_address = 1, left = 2, let_in = 4;
#ifdef MESHABLE_WIFI_SECOND  // how many ms one has, for a test
    static constexpr unsigned second = MESHABLE_WIFI_SECOND;
#else
    static constexpr unsigned second = 1000;
#endif
    static constexpr unsigned join_ms = 15 * second, address_ms = 25 * second, joins = 4,
                              stack_bytes = 8192;
    static constexpr int weak_dbm = -75;
#ifdef MESHABLE_MAPS_PORT  // where a test may listen
    static constexpr unsigned port = MESHABLE_MAPS_PORT;
#else
    static constexpr unsigned port = 80;
#endif
    static constexpr std::int8_t near_power = 44;  // quarters of a dBm: across a room, not a street

    struct Lock {
        explicit Lock(SemaphoreHandle_t m) noexcept : m_(m) {
            if (m_) xSemaphoreTake(m_, portMAX_DELAY);
        }
        ~Lock() {
            if (m_) xSemaphoreGive(m_);
        }
        Lock(const Lock&) = delete;
        Lock& operator=(const Lock&) = delete;
        SemaphoreHandle_t m_;
    };

    // ---- the main loop ----------------------------------------------------------
    bool command(Op op, const char* name, const char* key, bool far) noexcept {
        if (!lock_) {
            lock_ = xSemaphoreCreateMutex();
            gate_ = xSemaphoreCreateMutex();
            queue_ = xQueueCreate(1, sizeof(Command));
            bits_ = xEventGroupCreate();
        }
        if (!lock_ || !gate_ || !queue_ || !bits_) return refuse();
        Command c{};
        c.op = op;
        c.far = far;
        c.number = ++asked_;
        std::strncpy(c.name, name, sizeof c.name - 1);
        std::strncpy(c.key, key, sizeof c.key - 1);
        last_ = op;
        Lock gate(gate_);
        xQueueOverwrite(queue_, &c);
        if (alive_) return true;
        alive_ = xTaskCreate(&IdfWifi::task, "mesh_wifi", stack_bytes, this, 2, nullptr) == pdPASS;
        return alive_ || refuse();
    }
    bool refuse() noexcept {
        state_ = State::failed;
        fault_ = Fault::no_memory;
        finished_ = asked_;
        ESP_LOGW(tag, "no memory to begin");
        return false;
    }

    // ---- the Wi-Fi task ------------------------------------------------------------
    static void task(void* self) {
        static_cast<IdfWifi*>(self)->run();
        vTaskDelete(nullptr);
    }
    void run() noexcept {
        for (;;) {
            Command c{};
            if (xQueueReceive(queue_, &c, pdMS_TO_TICKS(50)) == pdTRUE) {
                const auto s = work(c);
                state_ = s;
                finished_ = c.number;
                if (s == State::off) ESP_LOGI(tag, "off");
                continue;
            }
            if (state_ == State::joined && dropped_.exchange(false) && !reconnect()) {
                state_ = State::failed;
                fault_ = Fault::lost;
            }
            if (state_ == State::joined && site_.wanted()) site_.connect();
            if (state_ == State::joined && xTaskGetTickCount() - heard_at_ > pdMS_TO_TICKS(3000)) {
                heard_at_ = xTaskGetTickCount();
                (void)how_loud();
            }
            if (up_) continue;
            Lock gate(gate_);
            if (uxQueueMessagesWaiting(queue_)) continue;
            alive_ = false;
            return;
        }
    }
    State work(const Command& c) noexcept {
        fault_ = Fault::none;
        down();
        if (c.op == Op::off) return State::off;
        if (!up(c)) {
            down();
            return State::failed;
        }
        if (c.op == Op::host) return near_.listen() ? State::hosting : lose(Fault::no_memory);
        if (c.op == Op::look) {
            scan();
            down();
            return State::off;
        }
        if (reach()) return State::joined;
        down();
        return State::failed;
    }
    State lose(Fault why) noexcept {
        fault_ = why;
        down();
        return State::failed;
    }
    bool fine(esp_err_t e, const char* what) noexcept {
        if (e == ESP_OK) return true;
        ESP_LOGW(tag, "%s: %s", what, esp_err_to_name(e));
        fault_ = Fault::no_memory;
        return false;
    }
    bool begin_once() noexcept {
        if (begun_) return true;
        if (!fine(esp_netif_init(), "network")) return false;
        const auto loop = esp_event_loop_create_default();
        if (loop != ESP_ERR_INVALID_STATE && !fine(loop, "events")) return false;
        begun_ = true;
        return true;
    }
    bool up(const Command& c) noexcept {
        if (!begin_once()) return false;
        const bool own = c.op == Op::host;
        netif_ = own ? esp_netif_create_default_wifi_ap() : esp_netif_create_default_wifi_sta();
        if (!netif_) return fine(ESP_ERR_NO_MEM, "interface");
        wifi_init_config_t setup = WIFI_INIT_CONFIG_DEFAULT();
        setup.nvs_enable = 0;
        if (!fine(esp_wifi_init(&setup), "start")) return false;
        up_ = true;
        (void)esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &IdfWifi::on_wifi,
                                                  this, &wifi_events_);
        (void)esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &IdfWifi::on_ip,
                                                  this, &ip_events_);
        guests_ = 0;
        dropped_ = false;
        reason_ = 0;
        xEventGroupClearBits(bits_, got_address | left);
        wifi_config_t w{};
        if (!fine(esp_wifi_set_storage(WIFI_STORAGE_RAM), "memory") ||
            !fine(esp_wifi_set_mode(own ? WIFI_MODE_AP : WIFI_MODE_STA), "mode"))
            return false;
        if (!c.far) {  // a different device each time to anyone who listens
            std::uint8_t mac[6];
            esp_fill_random(mac, sizeof mac);
            mac[0] = static_cast<std::uint8_t>((mac[0] & 0xfc) | 0x02);
            (void)esp_wifi_set_mac(own ? WIFI_IF_AP : WIFI_IF_STA, mac);
        }
        if (own) {
            constexpr std::uint8_t channels[] = {1, 6, 11};
            std::memcpy(w.ap.ssid, c.name, std::strlen(c.name));
            w.ap.ssid_len = static_cast<std::uint8_t>(std::strlen(c.name));
            std::memcpy(w.ap.password, c.key, std::strlen(c.key));
            w.ap.channel = channels[esp_random() % 3];
            w.ap.authmode = WIFI_AUTH_WPA2_PSK;
            w.ap.pairwise_cipher = WIFI_CIPHER_TYPE_CCMP;
            w.ap.max_connection = 4;
            w.ap.beacon_interval = 100;
        } else {
            std::memcpy(w.sta.ssid, c.name, std::strlen(c.name));
            std::memcpy(w.sta.password, c.key, std::strlen(c.key));
            w.sta.threshold.authmode = *c.key ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
            w.sta.pmf_cfg.capable = true;
            w.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
            w.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
            w.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
            // A weak signal loses a word now and then: asked again at once, without
            // looking for the network anew.
            w.sta.failure_retry_cnt = 3;
        }
        if (!fine(esp_wifi_set_config(own ? WIFI_IF_AP : WIFI_IF_STA, &w), "settings") ||
            !fine(esp_wifi_start(), "radio"))
            return false;
        if (!c.far) (void)esp_wifi_set_max_tx_power(near_power);
        // Half the width is heard farther, and is more than the card can write.
        if (!own) (void)esp_wifi_set_bandwidth(WIFI_IF_STA, WIFI_BW_HT20);
        (void)esp_wifi_set_ps(WIFI_PS_NONE);  // on for minutes only, so quickly done
        ESP_LOGI(tag, "%s", own ? "own network" : c.op == Op::look ? "looking" : "joining");
        return true;
    }
    void down() noexcept {
        near_.shut();
        site_.shut();
        if (up_) {
            if (wifi_events_)
                (void)esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                            wifi_events_);
            if (ip_events_)
                (void)esp_event_handler_instance_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                                            ip_events_);
            wifi_events_ = ip_events_ = nullptr;
            (void)esp_wifi_stop();
            (void)esp_wifi_deinit();
            up_ = false;
        }
        if (netif_) esp_netif_destroy_default_wifi(netif_);
        netif_ = nullptr;
        guests_ = 0;
        heard_ = 0;
    }
    // Until there is an address, or it is clear that there will be none. Being
    // let in and getting an address take their time each: over a weak signal the
    // router's answers are lost, and asked for again after 2, 4 and 8 s.
    bool reach() noexcept {
        unsigned unanswered = 0;
        strength_ = 0;
        for (unsigned i = 0; i < joins; ++i) {
            xEventGroupClearBits(bits_, got_address | let_in | left);
            if (!fine(esp_wifi_connect(), "join")) return false;
            unsigned most = join_ms;
            bool in = false;
            for (unsigned ms = 0; ms < most; ms += 100) {
                const auto b = xEventGroupWaitBits(bits_, got_address | let_in | left, pdTRUE,
                                                   pdFALSE, pdMS_TO_TICKS(100));
                if (b & got_address) {
                    ESP_LOGI(tag, "joined after %u tries, signal %d", i + 1, how_loud());
                    dropped_ = false;
                    fault_ = Fault::none;
                    return true;
                }
                if (b & let_in) {
                    in = true;
                    ms = 0;
                    most = address_ms;
                    ESP_LOGI(tag, "let in, signal %d; waiting for an address", how_loud());
                }
                if (b & left) break;
                if (uxQueueMessagesWaiting(queue_)) return false;  // not wanted any more
                if (ms + 100 < most) continue;
                fault_ = Fault::no_address;
                ESP_LOGW(tag, "no %s, signal %d", in ? "address" : "answer", how_loud());
                if (++unanswered == 2) return tell_weak();
                (void)esp_wifi_disconnect();
                (void)xEventGroupWaitBits(bits_, left, pdTRUE, pdFALSE, pdMS_TO_TICKS(1000));
                reason_ = 0;
            }
            if (reason_.load()) {
                fault_ = why_left();
                ESP_LOGW(tag, "not let in or put out: reason %d, signal %d", reason_.load(),
                         strength_);
            }
            vTaskDelay(pdMS_TO_TICKS(300));
        }
        return tell_weak();
    }
    // What the network's signal was the last time it was heard, in dBm.
    int how_loud() noexcept {
        wifi_ap_record_t r{};
        if (esp_wifi_sta_get_ap_info(&r) == ESP_OK) strength_ = r.rssi;
        heard_ = strength_;
        return strength_;
    }
    // Too far away is what there is to be done about, whatever failed because of it.
    bool tell_weak() noexcept {
        if (strength_ && strength_ <= weak_dbm && fault_ != Fault::not_there) fault_ = Fault::weak;
        return false;
    }
    bool reconnect() noexcept {
        near_.shut();
        site_.shut();
        return reach();
    }
    Fault why_left() const noexcept {
        switch (reason_.load()) {
            case WIFI_REASON_NO_AP_FOUND:
            case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY:
            case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD:
            case WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD:
                return Fault::not_there;
            case WIFI_REASON_AUTH_FAIL:
            case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
            case WIFI_REASON_HANDSHAKE_TIMEOUT:
            case WIFI_REASON_MIC_FAILURE:
            case WIFI_REASON_802_1X_AUTH_FAILED:
                return Fault::wrong_key;
            default:
                return Fault::lost;
        }
    }
    void scan() noexcept {
        found_size_ = 0;
        wifi_scan_config_t how{};
        if (!fine(esp_wifi_scan_start(&how, true), "look")) return;
        // One at a time: a busy place has more networks than there is memory for.
        for (wifi_ap_record_t r{}; esp_wifi_scan_get_ap_record(&r) == ESP_OK;) {
            Found f{};
            std::memcpy(f.name.data(), r.ssid, name_max);
            f.strength = r.rssi;
            f.locked = r.authmode != WIFI_AUTH_OPEN;
            if (!*f.name.data()) continue;
            bool known = false;
            for (std::size_t i = 0; i < found_size_; ++i)
                known = known || std::strcmp(found_[i].name.data(), f.name.data()) == 0;
            if (known) continue;  // they come with the strongest first
            if (found_size_ < found_.size()) found_[found_size_++] = f;
        }
        (void)esp_wifi_clear_ap_list();
    }

    // ---- the system's event task ---------------------------------------------------
    static void on_wifi(void* self, esp_event_base_t, std::int32_t id, void* data) {
        auto& w = *static_cast<IdfWifi*>(self);
        if (id == WIFI_EVENT_AP_STACONNECTED) {
            ++w.guests_;
        } else if (id == WIFI_EVENT_AP_STADISCONNECTED) {
            if (w.guests_) --w.guests_;
        } else if (id == WIFI_EVENT_STA_CONNECTED) {
            xEventGroupSetBits(w.bits_, let_in);
        } else if (id == WIFI_EVENT_STA_DISCONNECTED) {
            w.reason_ = static_cast<const wifi_event_sta_disconnected_t*>(data)->reason;
            w.dropped_ = true;
            xEventGroupSetBits(w.bits_, left);
        }
    }
    static void on_ip(void* self, esp_event_base_t, std::int32_t, void* data) {
        auto& w = *static_cast<IdfWifi*>(self);
        w.near_.other = static_cast<const ip_event_got_ip_t*>(data)->ip_info.gw.addr;
        xEventGroupSetBits(w.bits_, got_address);
    }

    // ---- a device, a phone or a computer nearby -------------------------------------
    static bool later() noexcept {
        return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINPROGRESS || errno == EINTR;
    }
    static void quiet(int fd) noexcept {
        (void)fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
        const int on = 1;
        (void)setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof on);
    }
    class Near final : public map::Lanes {
    public:
        explicit Near(IdfWifi& w) noexcept : w_(w) {
            for (int& f : fd_)
                f = none;
            for (auto& l : leaving_)
                l = {};
        }
        std::atomic<std::uint32_t> other{};  // where the one who has the network is

        // The Wi-Fi task: lets others in.
        bool listen() noexcept {
            Lock lock(w_.lock_);
            door_ = ::socket(AF_INET, SOCK_STREAM, 0);
            if (door_ < 0) return false;
            quiet(door_);
            const int on = 1;
            (void)setsockopt(door_, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
            sockaddr_in here{};
            here.sin_family = AF_INET;
            here.sin_port = htons(port);
            here.sin_addr.s_addr = htonl(INADDR_ANY);
            return ::bind(door_, reinterpret_cast<sockaddr*>(&here), sizeof here) == 0 &&
                   ::listen(door_, most) == 0;
        }
        void shut() noexcept {
            Lock lock(w_.lock_);
            for (unsigned i = 0; i < most; ++i) {
                if (fd_[i] >= 0) (void)::close(fd_[i]);
                // A visitor's lane stays theirs until close(), also without a line.
                if (fd_[i] != none) fd_[i] = gone;
                reached_[i] = full_[i] = false;
            }
            for (auto& l : leaving_)
                if (l.fd >= 0) {
                    (void)::close(l.fd);
                    l = {};
                }
            if (door_ >= 0) (void)::close(door_);
            door_ = none;
        }

        // The card's task.
        void attend() noexcept override {
            Lock lock(w_.lock_);
            for (auto& l : leaving_)
                if (l.fd >= 0) see_off(l);
            if (door_ < 0) return;
            for (unsigned i = 0; i < most; ++i) {
                if (fd_[i] != none) continue;
                const int fd = ::accept(door_, nullptr, nullptr);
                if (fd < 0) return;
                quiet(fd);
                fd_[i] = fd;
                reached_[i] = true;
                full_[i] = false;
            }
        }
        bool open(unsigned i) noexcept override {
            Lock lock(w_.lock_);
            if (fd_[i] == none) return false;
            if (reached_[i] || fd_[i] == gone) return true;
            fd_set out;
            FD_ZERO(&out);
            FD_SET(fd_[i], &out);
            timeval now{};
            if (::select(fd_[i] + 1, nullptr, &out, nullptr, &now) <= 0) return false;
            int e = 0;
            socklen_t n = sizeof e;
            (void)getsockopt(fd_[i], SOL_SOCKET, SO_ERROR, &e, &n);
            reached_[i] = true;  // or not: then the first word tells
            return true;
        }
        int read(unsigned i, void* out, std::size_t n) noexcept override {
            Lock lock(w_.lock_);
            if (fd_[i] < 0) return -1;
            const auto got = ::recv(fd_[i], out, n, 0);
            if (got > 0) return static_cast<int>(got);
            return got < 0 && later() ? 0 : -1;
        }
        int write(unsigned i, const void* data, std::size_t n) noexcept override {
            Lock lock(w_.lock_);
            if (fd_[i] < 0) return -1;
            const auto went = ::send(fd_[i], data, n, MSG_NOSIGNAL);
            full_[i] = went < static_cast<ssize_t>(n);
            if (went >= 0) return static_cast<int>(went);
            return later() ? 0 : -1;
        }
        // Says that nothing more comes, and waits for the other side to have
        // read it: a socket closed at once can throw away what it still has.
        void close(unsigned i) noexcept override {
            Lock lock(w_.lock_);
            const int fd = fd_[i];
            fd_[i] = none;
            reached_[i] = full_[i] = false;
            if (fd < 0) return;
            if (::shutdown(fd, SHUT_WR) == 0)
                for (auto& l : leaving_)
                    if (l.fd < 0) {
                        l = {fd, xTaskGetTickCount()};
                        return;
                    }
            (void)::close(fd);
        }
        void wait(unsigned ms) noexcept override {
            Lock lock(w_.lock_);
            fd_set in, out;
            FD_ZERO(&in);
            FD_ZERO(&out);
            int top = none;
            const auto add = [&top](int fd, fd_set& to) noexcept {
                FD_SET(fd, &to);
                if (fd > top) top = fd;
            };
            if (door_ >= 0) add(door_, in);
            for (unsigned i = 0; i < most; ++i)
                if (fd_[i] >= 0) {
                    if (reached_[i]) add(fd_[i], in);
                    if (full_[i] || !reached_[i]) add(fd_[i], out);
                }
            timeval how_long{};
            how_long.tv_usec = static_cast<suseconds_t>(ms * 1000);
            if (top < 0 || ::select(top + 1, &in, &out, nullptr, &how_long) < 0)
                vTaskDelay(pdMS_TO_TICKS(ms));
        }
        bool dial() noexcept override {
            if (w_.state_.load() != State::joined || !other.load()) return false;
            Lock lock(w_.lock_);
            if (fd_[0] >= 0) (void)::close(fd_[0]);
            fd_[0] = ::socket(AF_INET, SOCK_STREAM, 0);
            if (fd_[0] < 0) {
                fd_[0] = none;
                return false;
            }
            quiet(fd_[0]);
            sockaddr_in there{};
            there.sin_family = AF_INET;
            there.sin_port = htons(port);
            there.sin_addr.s_addr = other.load();
            reached_[0] = full_[0] = false;
            if (::connect(fd_[0], reinterpret_cast<sockaddr*>(&there), sizeof there) == 0 ||
                later())
                return true;
            (void)::close(fd_[0]);
            fd_[0] = none;
            return false;
        }

    private:
        static constexpr int none = -1, gone = -2;
        static constexpr TickType_t leaving_for = pdMS_TO_TICKS(3000);
        struct Leaving {
            int fd{none};
            TickType_t since{};
        };
        void see_off(Leaving& l) noexcept {
            char rest[256];
            for (int i = 0; i < 8; ++i) {
                const auto n = ::recv(l.fd, rest, sizeof rest, 0);
                if (n > 0) continue;
                if (n < 0 && later() && xTaskGetTickCount() - l.since < leaving_for) return;
                (void)::close(l.fd);
                l = {};
                return;
            }
        }
        IdfWifi& w_;
        int fd_[most]{};
        bool reached_[most]{}, full_[most]{};
        std::array<Leaving, 3> leaving_{};
        int door_{none};
    };

    // ---- the website ------------------------------------------------------------------
    class Site final : public map::Lanes {
    public:
        explicit Site(IdfWifi& w) noexcept : w_(w) {}
        std::atomic<const char*> host{""};

        // The Wi-Fi task.
        bool wanted() const noexcept { return stage_ == Stage::wanted; }
        void connect() noexcept {
            const char* const host_name = host;
            esp_tls_cfg_t cfg{};
            cfg.crt_bundle_attach = esp_crt_bundle_attach;
            cfg.timeout_ms = 10000;
            esp_tls_t* t = esp_tls_init();
            const int ok =
                t ? esp_tls_conn_new_sync(host_name, static_cast<int>(std::strlen(host_name)), 443,
                                          &cfg, t)
                  : -1;
            int fd = -1;
            if (ok == 1 && esp_tls_get_conn_sockfd(t, &fd) == ESP_OK) quiet(fd);
            Lock lock(w_.lock_);
            const bool still = stage_ == Stage::wanted;
            if (ok != 1 || !still) {
                if (t) esp_tls_conn_destroy(t);
                if (still) stage_ = Stage::gone;
                ESP_LOGW(tag, "%s: no connection", host_name);
                return;
            }
            tls_ = t;
            fd_ = fd;
            stage_ = Stage::open;
        }
        void shut() noexcept {
            Lock lock(w_.lock_);
            drop();
            if (stage_ != Stage::closed) stage_ = Stage::gone;
        }

        // The card's task.
        void attend() noexcept override {}
        bool open(unsigned lane) noexcept override {
            return lane == 0 && (stage_ == Stage::open || stage_ == Stage::gone);
        }
        int read(unsigned, void* out, std::size_t n) noexcept override {
            Lock lock(w_.lock_);
            if (!tls_) return -1;
            return told(esp_tls_conn_read(tls_, out, n));
        }
        int write(unsigned, const void* data, std::size_t n) noexcept override {
            Lock lock(w_.lock_);
            if (!tls_) return -1;
            return told(esp_tls_conn_write(tls_, data, n));
        }
        void close(unsigned) noexcept override {
            Lock lock(w_.lock_);
            drop();
            stage_ = Stage::closed;
        }
        void wait(unsigned ms) noexcept override {
            Lock lock(w_.lock_);
            if (!tls_ || esp_tls_get_bytes_avail(tls_) > 0) return pause(tls_ ? 0 : ms);
            fd_set in;
            FD_ZERO(&in);
            FD_SET(fd_, &in);
            timeval how_long{};
            how_long.tv_usec = static_cast<suseconds_t>(ms * 1000);
            if (::select(fd_ + 1, &in, nullptr, nullptr, &how_long) < 0) pause(ms);
        }
        bool dial() noexcept override {
            if (w_.state_.load() != State::joined) return false;
            Lock lock(w_.lock_);
            drop();
            stage_ = Stage::wanted;
            return true;
        }

    private:
        enum class Stage : std::uint8_t { closed, wanted, open, gone };
        static void pause(unsigned ms) noexcept {
            if (ms) vTaskDelay(pdMS_TO_TICKS(ms));
        }
        static int told(ssize_t n) noexcept {
            if (n > 0) return static_cast<int>(n);
            return n == ESP_TLS_ERR_SSL_WANT_READ || n == ESP_TLS_ERR_SSL_WANT_WRITE ? 0 : -1;
        }
        void drop() noexcept {
            if (tls_) esp_tls_conn_destroy(tls_);
            tls_ = nullptr;
            fd_ = -1;
        }
        IdfWifi& w_;
        std::atomic<Stage> stage_{Stage::closed};
        esp_tls_t* tls_{};
        int fd_{-1};
    };

    Near near_;
    Site site_;
    // The main loop's.
    std::uint32_t asked_{};
    Op last_{Op::off};
    // Shared.
    SemaphoreHandle_t lock_{}, gate_{};
    QueueHandle_t queue_{};
    EventGroupHandle_t bits_{};
    bool alive_{};  // under gate_
    std::atomic<State> state_{State::off};
    std::atomic<Fault> fault_{Fault::none};
    std::atomic<std::uint32_t> finished_{};
    std::atomic<unsigned> guests_{};
    std::atomic<int> reason_{}, heard_{};
    std::atomic<bool> dropped_{};
    std::array<Found, found_max> found_{};  // the Wi-Fi task's until it has finished
    std::size_t found_size_{};
    // The Wi-Fi task's.
    bool begun_{}, up_{};
    int strength_{};
    TickType_t heard_at_{};
    esp_netif_t* netif_{};
    esp_event_handler_instance_t wifi_events_{}, ip_events_{};
};

}  // namespace meshable::native_wifi
