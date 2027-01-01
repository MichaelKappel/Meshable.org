// Emulator only: parts of the firmware that host tests cannot show, on real
// ESP-IDF with FreeRTOS, NVS, the device's own stack size and its memory
// layout. One image holds every check; the first byte of the place for radio
// calibration, which nothing here uses, says which one runs. Each ends with a
// line "CHECK <name> PASS" or "CHECK <name> FAIL <why>"; for an update, over
// which the device restarts, tools/emulator.py reads the lines "START".
// The emulator has no LoRa chip, no Bluetooth and no screen: this is no device.
#include "esp_app_desc.h"
#include "esp_flash.h"
#include "esp_partition.h"
#include "esp_random.h"
#include "esp_rom_crc.h"
#include "esp_timer.h"
#include "idf_boot.hpp"
#include "idf_contact_store.hpp"
#include "idf_time.hpp"
#include "idf_update.hpp"
#include "idf_worker.hpp"
#include "meshable/contacts/app.hpp"
#include "meshable/version.hpp"
#include "nvs.h"
#include "nvs_flash.h"
#include "saved_before.hpp"
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <new>
#include <string>
#include <vector>

using namespace meshable;
using namespace meshable::contacts;

namespace {
void result(const char* name, const char* problem) {
    std::printf(problem ? "CHECK %s FAIL %s\n" : "CHECK %s PASS\n", name, problem);
    std::fflush(stdout);
}
unsigned stack_free() {
    return static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr));
}

struct MemStore final : Store {
    std::vector<std::uint8_t> record;
    std::map<std::string, std::vector<std::uint8_t>> blobs;
    std::array<std::uint8_t, 32> key{};
    bool has{};
    StoreRead load(Saved& out) noexcept override {
        return decode(record.data(), record.size(), out) == Load::ok ? StoreRead::ok
                                                                     : StoreRead::corrupt;
    }
    bool save(const Saved& s) noexcept override {
        static std::uint8_t b[saved_max];
        const auto n = encode(s, b, sizeof b);
        record.assign(b, b + n);
        return n != 0;
    }
    bool load_secret(std::array<std::uint8_t, 32>& out) noexcept override {
        if (has) out = key;
        return has;
    }
    bool save_secret(const std::array<std::uint8_t, 32>& k) noexcept override {
        key = k;
        return has = true;
    }
    bool load_blob(const char* name, std::uint8_t* out, std::size_t& size) noexcept override {
        const auto i = blobs.find(name);
        if (i == blobs.end() || i->second.size() > size) return false;
        std::copy(i->second.begin(), i->second.end(), out);
        size = i->second.size();
        return true;
    }
    bool save_blob(const char* name, const std::uint8_t* d, std::size_t n) noexcept override {
        blobs[name].assign(d, d + n);
        return true;
    }
};
struct NoBluetooth final : Link {
    bool start() noexcept override { return false; }
    void stop() noexcept override {}
    bool publish(const Card&) noexcept override { return true; }
    bool trust(const Address*, std::size_t) noexcept override { return true; }
    bool discover(bool) noexcept override { return false; }
    bool pair(const Address&) noexcept override { return false; }
    bool confirm(const Address&, bool) noexcept override { return false; }
    bool send(const Address&, const Frame&, std::uint32_t) noexcept override { return false; }
    bool forget(const Address&) noexcept override { return true; }
    bool poll(Event&) noexcept override { return false; }
    bool random(std::uint8_t* out, std::size_t n) noexcept override {
        esp_fill_random(out, n);
        return true;
    }
};
// Starts, sends and hears nobody.
struct SilentRadio final : mesh::LoRaRadio {
    bool sending{};
    bool configure(const mesh::meshtastic::LoRaParams&) noexcept override {
        vTaskDelay(1);
        return true;
    }
    bool transmit(const std::uint8_t*, std::size_t) noexcept override { return sending = true; }
    bool channel_busy() noexcept override { return false; }
    Event poll(Frame&) noexcept override {
        if (!sending) return Event::none;
        sending = false;
        return Event::tx_done;
    }
    void sleep() noexcept override {}
    std::int8_t max_power_dbm(bool wide) const noexcept override { return wide ? 13 : 22; }
};

NoBluetooth link_;
SilentRadio radio;
mesh::Node node(radio);
mesh::CoreNode core(radio);
native_worker::IdfWorker worker;

void attach(App& app) {
    app.attach_lora(&node);
    app.attach_meshcore(&core);
    app.set_first_run_setup(true);
    app.show();
    worker.start();
    app.attach_worker(worker);
    node.attach_worker(worker);
    core.attach_worker(worker);
}
bool screen_says(const App& app, const char* words) {
    static ui::Screen s;
    app.draw(s);
    for (std::size_t r = 0; r < s.count; ++r) {
        char t[ui::line_bytes + 1];
        ui::plain(s.rows[r].text.data(), t, sizeof t);
        if (std::strstr(t, words)) return true;
    }
    return false;
}
// About as much stack as the frames above App::service take on the Pager.
__attribute__((noinline)) void pager_step(App& app, std::uint64_t now) {
    volatile std::uint8_t frames[912];
    frames[0] = 1;
    frames[911] = 2;
    app.service(now);
    static ui::Screen s;
    app.draw(s);
    (void)frames[now % 912];
}
__attribute__((noinline)) void on_meshcore_with_people(MemStore& store) {
    static Saved s;
    s.has_identity = s.setup_done = s.meshcore = true;
    s.id[0] = 1;
    s.name.assign("Alice");
    s.settings.meshtastic = {1, meshtastic::long_fast, 0};
    s.settings.meshcore = meshcore::presets[0].settings;
    store.save(s);
    store.key.fill(7);
    store.has = true;
    static mesh::CoreNode other(radio);
    for (std::uint8_t i = 1; i <= 3; ++i) {
        mesh::ed25519::PublicKey k{};
        k.fill(i);
        k[5] = 9;
        other.add_peer(k, "Someone");
    }
    static std::uint8_t b[mesh::CoreNode::saved_max];
    const auto n = other.save(b, sizeof b);
    store.save_blob(records::core_peers, b, n);
}

// One app after the other in the same memory: the emulated chip has none beside
// its own, where five of them have no room.
App& new_app(Store& store, Model model, KeyLabels keys) {
    alignas(App) static std::byte room[sizeof(App)];
    static App* last = nullptr;
    if (last) last->~App();
    last = new (room) App(link_, store, model, firmware_version, keys);
    return *last;
}
// The app on MeshCore with saved people, on the main task's own stack: its
// largest calls, such as making the keys, must leave room.
void app_stack() {
    static MemStore store;
    on_meshcore_with_people(store);
    App& app = new_app(store, Model::pager, pager_keys);
    attach(app);
    std::uint64_t now = 1000;
    for (int i = 0; i < 500 && !core.running(); ++i) {
        pager_step(app, now += 20);
        vTaskDelay(1);
    }
    for (int i = 0; i < 100; ++i) {
        pager_step(app, now += 20);
        vTaskDelay(1);
    }
    std::printf("Main task stack: %u of 8192 bytes never used\n", stack_free());
    result("app-stack", !core.running()       ? "MeshCore did not start"
                        : stack_free() < 2000 ? "less than 2,000 bytes of stack left"
                                              : nullptr);
}

// A device that faults 1.5 s after its LoRa radio started, every time: after
// a few restarts the radio rests, the device stays up and says so.
void restart_loop() {
    static MemStore store;
    on_meshcore_with_people(store);
    App& app = new_app(store, Model::pager, pager_keys);
    static native_restart::Boot boot(app);
    boot.begin();
    attach(app);
    // The emulator's clock goes on through a restart.
    const auto began = static_cast<std::uint64_t>(esp_timer_get_time()) / 1000;
    std::uint64_t on = 0;
    for (int i = 0;; ++i) {
        const auto now = static_cast<std::uint64_t>(esp_timer_get_time()) / 1000;
        app.service(now);
        boot.step(i > 20);
        vTaskDelay(2);
        if (core.running() && !on) on = now;
        if (on && now - on > 1500) {
            std::printf("Faults on purpose\n");
            std::fflush(stdout);
            volatile int* nowhere = nullptr;
            *nowhere = 1;
        }
        if (now - began > 8000) break;
    }
    char badge[24];
    app.lora_badge(badge, sizeof badge);
    std::printf("Up for 8 s: %s\n", badge);
    if (app.lora_state() != App::Lora::paused || !screen_says(app, "LORA PAUSED"))
        return result("restart-loop", "LoRa does not rest, or the screen does not say so");
    result("restart-loop", nullptr);
}

const char* const reads[] = {"ok", "empty", "corrupt", "error", "newer"};
const char* name_of(StoreRead r) {
    switch (r) {
        case StoreRead::ok:
            return reads[0];
        case StoreRead::empty:
            return reads[1];
        case StoreRead::corrupt:
            return reads[2];
        case StoreRead::newer:
            return reads[4];
        case StoreRead::error:
            break;
    }
    return reads[3];
}
std::uint8_t sector[4096];
std::uint32_t checksum(const esp_partition_t* p) {
    std::uint32_t c = 0;
    for (std::size_t at = 0; at < p->size; at += sizeof sector) {
        esp_partition_read(p, at, sector, sizeof sector);
        c = esp_rom_crc32_le(c, sector, sizeof sector);
    }
    return c;
}
// NVS in a newer page format, as after going back from a newer SDK: the store
// leaves it as it is until the owner starts over.
void newer_storage() {
    const auto* p =
        esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_NVS, nullptr);
    static Saved s, back;
    s.has_identity = s.setup_done = true;
    s.id[0] = 7;
    s.name.assign("Sam");
    {
        static native_bt::IdfContactStore first;
        if (!first.open() || !first.save(s) || first.load(back) != StoreRead::ok)
            return result("newer-storage", "could not save in the first place");
    }
    nvs_flash_deinit();
    // Page headers: state 4, sequence 4, version 1, unused 19, CRC-32 of bytes 4..27.
    for (std::size_t at = 0; at < p->size; at += sizeof sector) {
        esp_partition_read(p, at, sector, sizeof sector);
        if (sector[8] != 0xFE) continue;
        sector[8] = 0xFD;
        const std::uint32_t c = esp_rom_crc32_le(0xFFFFFFFF, sector + 4, 24);
        std::memcpy(sector + 28, &c, 4);
        esp_partition_erase_range(p, at, sizeof sector);
        esp_partition_write(p, at, sector, sizeof sector);
    }
    const auto before = checksum(p);
    static native_bt::IdfContactStore store;
    store.open();
    const auto read = store.load(back);
    std::printf("Newer format is read as %s\n", name_of(read));
    if (read != StoreRead::newer || store.save(s) || checksum(p) != before)
        return result("newer-storage", "it was not left alone");
    if (!store.start_over() || store.load(back) != StoreRead::empty || !store.save(s) ||
        store.load(back) != StoreRead::ok)
        return result("newer-storage", "starting over did not work");
    result("newer-storage", nullptr);
}

// What an older version saved, in real NVS under the names it used: this
// version starts from it without asking anything, and keeps it.
void update(int version) {
    const auto old = saved_before::device(version, "pager", "core");
    if (nvs_flash_init() != ESP_OK) return result("update", "no NVS");
    nvs_handle_t h{};
    bool ok = nvs_open("meshable", NVS_READWRITE, &h) == ESP_OK;
    for (const auto& r : old.records) {
        const auto b = saved_before::bytes(r.hex);
        ok = ok && nvs_set_blob(h, r.name, b.data(), b.size()) == ESP_OK;
    }
    ok = ok && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    nvs_flash_deinit();
    if (!ok) return result("update", "could not write the old records");
    static native_bt::IdfContactStore store;
    if (!store.open()) return result("update", "the store did not open");
    App& app = new_app(store, Model::pager, pager_keys);
    attach(app);
    std::uint64_t now = 1000;
    for (int i = 0; i < 500 && !core.running(); ++i) {
        app.service(now += 20);
        vTaskDelay(1);
    }
    const auto& s = app.state();
    std::printf("From v0.1.%d: %s, !%08x, %u people, %u channels\n", version, s.name.chars.data(),
                static_cast<unsigned>(app.node_number()), static_cast<unsigned>(s.book.size()),
                static_cast<unsigned>(app.channel_count()));
    if (app.view() != App::View::list || s.name.view() != "Ann" ||
        app.node_number() != 0xa180fdc2u || s.book.size() != 2 || app.channel_count() != 1)
        return result("update", "something is missing");
    if (!core.running() || app.meshcore_key()[0] != 0x6d || app.meshcore_key()[1] != 0x6e)
        return result("update", "another MeshCore identity");
    static Saved back;
    if (!store.save(s) || store.load(back) != StoreRead::ok || back.book.size() != 2)
        return result("update", "could not save again");
    result("update", nullptr);
}
bool choose(App& app, const char* words, std::uint64_t now) {
    static App::Rows rows;
    for (int i = 0; i < 60; ++i) {
        app.draw(rows);
        for (const auto& row : rows)
            if (row[0] == '>' && std::strstr(row.data(), words)) {
                app.input(Key::select, 0, now);
                return true;
            }
        app.input(Key::down, 0, now);
    }
    return false;
}
// The time over a restart (v0.1.253): typed on the first start, known again on
// the next one, with the zone, from the chip's own memory and counter.
void clock_restart() {
    static native_bt::IdfContactStore store;
    if (!store.open()) return result("clock-restart", "the store did not open");
    App& app = new_app(store, Model::tdeck_plus, deck_keys);
    static native_clock::IdfTime device_time(app, store, nullptr, nullptr);
    std::uint8_t look[clocks::look_size];
    std::size_t size = sizeof look;
    const bool second = store.load_blob("clock", look, size);
    device_time.begin();
    const auto& clock = device_time.clock();
    const auto now = static_cast<std::uint64_t>(esp_timer_get_time()) / 1000;
    if (!second) {
        if (clock.known())
            return result("clock-restart", "what was there after power-on was believed");
        app.show();
        app.service(now);
        if (!choose(app, "Time", now) || !choose(app, "Set it by hand", now))
            return result("clock-restart", "no page for the time");
        for (int i = 0; i < 60; ++i)
            app.input(Key::up, 0, now);
        if (!choose(app, "Berlin", now) || !choose(app, "Set it by hand", now))
            return result("clock-restart", "no list of zones");
        for (const char* c = "202612270200"; *c; ++c)
            app.input(Key::character, *c, now);
        app.input(Key::select, 0, now);
        device_time.step();
        if (!clock.known()) return result("clock-restart", "the time was not taken");
        vTaskDelay(pdMS_TO_TICKS(3000));
        std::printf("Restarts on purpose\n");
        std::fflush(stdout);
        esp_restart();
    }
    const auto here = clock.here(now);
    if (!here || clock.source() != clocks::Source::typed)
        return result("clock-restart", "the time was gone");
    std::printf("Known again: %u:%02u:%02u\n", here->hour, here->minute, here->second);
    if (here->hour != 2 || here->minute || here->second < 2 || here->second > 30)
        return result("clock-restart", "another time");
    result("clock-restart", nullptr);
}
// An update (v0.1.257) with the real bootloader and its record. The program in
// the second place behaves as `act` says; the rules are the firmware's own.
void update_places(std::uint8_t act) {
    const auto* here = esp_ota_get_running_partition();
    const bool second = here->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_1;
    if (second && act == 'd') std::abort();  // dead before anything of ours runs
    native_update::IdfUpdate update;
    update.begin();
    char text[80];
    update.trial().describe(text, sizeof text);
    std::printf("START %s at %x: %s\n", esp_app_get_description()->version,
                static_cast<unsigned>(here->address), text);
    std::fflush(stdout);
    const bool on_trial = update.trial().start() == Trial::Start::on_trial;
    vTaskDelay(pdMS_TO_TICKS(500));
    if (second && on_trial && act == 'c') std::abort();
    if (second && on_trial && act == 'r' && std::strstr(text, "start 1")) esp_restart();
    if (update.trial().start() == Trial::Start::usual) {
        std::printf("START ends\n");
        std::fflush(stdout);
        return;
    }
    while (!update.trial().settled()) {
        update.step(true, static_cast<std::uint64_t>(esp_timer_get_time()) / 1000);
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    esp_restart();  // is it still so after the next start?
}
}  // namespace

extern "C" void app_main() {
    std::uint8_t scene[2] = {0xff, 0xff};
    (void)esp_flash_read(nullptr, scene, 0xf000, sizeof scene);
    switch (scene[0]) {
        case 1:
            app_stack();
            break;
        case 2:
            restart_loop();
            break;
        case 3:
            newer_storage();
            break;
        case 4:
            update(237);
            break;
        case 5:
            update(243);
            break;
        case 6:
            clock_restart();
            break;
        case 7:
            update_places(scene[1]);
            break;
        default:
            result("scene", "unknown");
    }
    vTaskDelay(portMAX_DELAY);
}
