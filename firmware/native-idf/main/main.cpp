#include "sdkconfig.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#ifdef MESHABLE_NATIVE_TDECK_PLUS
#if !CONFIG_IDF_TARGET_ESP32S3 || !CONFIG_SPIRAM_MODE_OCT || !CONFIG_ESPTOOLPY_FLASHSIZE_16MB || \
    ESP_IDF_VERSION != ESP_IDF_VERSION_VAL(5, 5, 6)
#error "T-Deck Plus requires ESP32-S3, octal PSRAM, 16MB and ESP-IDF 5.5.6"
#endif
#include "idf_tdeck_plus.hpp"
#include "idf_bluetooth.hpp"
#include "idf_contact_store.hpp"
#include "idf_worker.hpp"
#include "idf_boot.hpp"
#include "idf_check.hpp"
#include "idf_gps.hpp"
#include "idf_outer.hpp"
#include "idf_random.hpp"
#include "idf_wifi.hpp"
#include "meshable/map/mover.hpp"
MESHABLE_LIGHTS_OFF_EARLY(42);
extern "C" void app_main() {
    (void)meshable::native_random::seed_at_start();  // before any radio or ADC use
    ESP_LOGI("meshable", "Offline runtime: %s", "MESHABLE_TDECK_PLUS_915_EXPERIMENTAL_V1");
    // Contacts: NVS-backed record, the NimBLE link and Meshtastic LoRa.
    static meshable::native_bt::IdfContactStore contacts_store;
    // v0.1.236: an SD card carries a whole identity; without one the base
    // identity in NVS is used. The card service feeds this store.
    static auto& identity_store =
        meshable::native_memory::outer<meshable::contacts::IdentityStore>(contacts_store);
    static meshable::native_bt::IdfBluetooth bluetooth;
    static auto& contacts_app = meshable::native_memory::outer<meshable::contacts::App>(
        bluetooth, identity_store, meshable::contacts::Model::tdeck_plus,
        meshable::firmware_version, meshable::contacts::deck_keys);
    contacts_app.set_first_run_setup(true);
    if (!contacts_store.open())
        ESP_LOGI("meshable", "Device storage unavailable: %s", "contacts will not be kept");
    static meshable::deck::Session session(&contacts_app);
    session.attach_identity(&identity_store);
    static auto& maps = meshable::native_memory::outer<meshable::map::Viewer>();
    session.attach_viewer(&maps);
    contacts_app.attach_places(&maps);
    // Maps for others and from them (v0.1.258): Wi-Fi is on only meanwhile.
    static meshable::native_wifi::IdfWifi wifi;
    static auto& passing = meshable::native_memory::outer<meshable::map::Passing>();
    passing.mover.attach(&wifi, &passing.share, &passing.streets);
    static meshable::map::MapLog map_log(
        [](const char* line) { ESP_LOGI("meshable_maps", "%s", line); });
    session.attach_maps(&passing, &map_log);
    contacts_app.attach_passing(&passing, &contacts_store);
    // The way its owner walks, and back again (v0.1.260): only here and on the card.
    static auto& way = meshable::native_memory::outer<meshable::places::Way>();
    static auto& ways = meshable::native_memory::outer<meshable::places::WayKeeper>();
    ways.attach(&way);
    session.attach_ways(&ways);
    contacts_app.attach_ways(&ways);
    static meshable::native_bt::IdfDeviceSettings device_settings(contacts_store);
    session.attach_settings(&device_settings);
    static meshable::native_restart::Boot boot(contacts_app);
    boot.begin();
    // The time (v0.1.253): from the installer page over USB, or from the GPS
    // receiver, whose words arrive on GPIO 44; the place too, while a page or a
    // sharing needs it (v0.1.255).
    static meshable::native_clock::IdfGps gps(44);
    static meshable::native_clock::IdfTime device_time(contacts_app, contacts_store, nullptr, &gps);
    device_time.begin();
    // What works on this device, for the screen and the installer page (v0.1.254).
    static meshable::native_check::IdfCheck device_check(contacts_app, "T-Deck Plus");
    // Meshtastic LoRa on the SX1262 (experimental). The radio stays in reset
    // until the user has chosen a region; no NFC reader on this device.
    static meshable::native_radio::IdfSx1262 lora_radio(session,
                                                        meshable::native_radio::tdeck_sx1262);
    static auto& lora_node = meshable::native_memory::outer<meshable::mesh::Node>(lora_radio);
    contacts_app.attach_lora(&lora_node);
    // v0.1.232: MeshCore on the same radio; one network runs at a time.
    static auto& core_node = meshable::native_memory::outer<meshable::mesh::CoreNode>(lora_radio);
    contacts_app.attach_meshcore(&core_node);
    // v0.1.235: X25519 and Ed25519 on the second core, off the UI loop.
    static meshable::native_worker::IdfWorker crypto_worker;  // started after the identity line
    contacts_app.attach_worker(crypto_worker);
    lora_node.attach_worker(crypto_worker);
    core_node.attach_worker(crypto_worker);
    if (session.start()) {
        ESP_LOGI("meshable", "Meshable display ready: %s", "T-Deck Plus");
        (void)crypto_worker.start();  // jobs before this run inline
        while (session.step()) {
            boot.step(session.visible());
            device_time.step();
            device_check.step(boot, device_time,
                              [&](meshable::checks::Report& r) { session.facts(r); });
            vTaskDelay(pdMS_TO_TICKS(20) + 1);
        }
    }
    session.dark();
    ESP_LOGI("meshable", "T-Deck Plus: %s", "display or startup fault");
}
#else
#include "native_probe.hpp"
#include "idf_worker.hpp"
#include "idf_clock.hpp"
#include "idf_storage_dispatch.hpp"
#include "idf_power.hpp"
#include "idf_charger_inhibit.hpp"
#include "idf_pager_runtime.hpp"
#include "idf_stock_pager.hpp"
#include "idf_pager_i2c_bus.hpp"
#include "idf_board_review.hpp"
#include "idf_keyboard.hpp"
#include "idf_spi.hpp"
#include "idf_lr1121_probe.hpp"
#include "idf_pager_radio.hpp"
#include "idf_panel.hpp"
#include "idf_raw_sd.hpp"
#include "idf_sd_session.hpp"
#include "idf_offline_sd_board.hpp"
#include "idf_sd_detect.hpp"
#include "idf_prepared_sd_platform.hpp"
#include "idf_mounted_fat.hpp"
#ifdef MESHABLE_NATIVE_STOCK_PAGER
#include "idf_bluetooth.hpp"
#include "idf_boot.hpp"
#include "idf_check.hpp"
#include "idf_contact_store.hpp"
#include "idf_gps.hpp"
#include "idf_outer.hpp"
#include "idf_random.hpp"
#include "idf_time.hpp"
#include "idf_wifi.hpp"
#include "meshable/map/mover.hpp"
#include "meshable/version.hpp"
MESHABLE_LIGHTS_OFF_EARLY(meshable::pager_board::display_bl, meshable::pager_board::keyboard_bl);
#endif
#ifdef MESHABLE_NATIVE_CRYPTO_PROBE
#include "idf_sealed_probe.hpp"
#include "idf_nvs_checkpoint.hpp"
#include "idf_qualified_entropy.hpp"
#include "idf_hmac_vault.hpp"
#endif
#if !CONFIG_IDF_TARGET_ESP32S3 || ESP_IDF_VERSION != ESP_IDF_VERSION_VAL(5, 5, 6)
#error "Wrong target or SDK: require ESP32-S3 and ESP-IDF 5.5.6"
#endif
#if !CONFIG_SPIRAM || !CONFIG_SPIRAM_MODE_QUAD || CONFIG_SPIRAM_MODE_OCT
#error "Native probe requires QUAD PSRAM and forbids OCT PSRAM"
#endif
#if !CONFIG_ESPTOOLPY_FLASHSIZE_16MB || !CONFIG_APP_REPRODUCIBLE_BUILD
#error "Native probe requires 16MB flash and reproducible build configuration"
#endif
#if !CONFIG_FATFS_LFN_HEAP || CONFIG_FATFS_MAX_LFN != 64 || CONFIG_FATFS_VOLUME_COUNT != 1
#error "Native probe requires heap LFN, 64 character limit and one FAT volume"
#endif
#if !CONFIG_MBEDTLS_AES_C || !CONFIG_MBEDTLS_GCM_C || !CONFIG_MBEDTLS_HKDF_C
#error "Native probe requires AES, GCM and HKDF"
#endif
// Explicitly instantiate both native VFS adapters for actual compiler checking.
template class meshable::pager_storage::VfsJournalSlots<meshable::pager_storage::SlotIo,
                                                        meshable::pager_storage::Record>;
template class meshable::pager_storage::VfsJournalSlots<meshable::pager_storage::WorkspaceSlots,
                                                        meshable::pager_storage::WorkspaceRecord>;
#ifndef MESHABLE_NATIVE_STOCK_PAGER
namespace {
// One-shot detached checks have nonoverlapping lifetimes. No SDK calls, no
// attached handle, no allocation of a full raw sector/session graph on the
// application stack at the same time as the portable probe.
bool detached_interfaces() noexcept {
    {
        static meshable::native_board::IdfBoardReview board;
        if (board.start(1000) || board.observation() ||
            board.step() != meshable::native_board::IdfBoardReview::State::detached)
            return false;
    }
#ifdef MESHABLE_NATIVE_CRYPTO_PROBE
    {
        meshable::native_crypto::IdfNvsCheckpoint cp;
        meshable::native_crypto::Checkpoint out{};
        if (cp.read({}, out) || cp.advance({}, out, out)) return false;
    }
    {
        meshable::native_crypto::IdfQualifiedEntropy source;
        if (source.acquire_qualified()) return false;
    }
    {
        meshable::native_crypto::IdfHmacVault source;
        if (source.acquire({})) return false;
    }
#endif
    {
        static meshable::native_sd::IdfMountedFat fat;
        if (fat.mount_public(1, "/meshable") || fat.close()) return false;
    }
    {
        meshable::native_input::IdfKeyboard keyboard;
        if (keyboard.poll_checked([]() noexcept -> std::optional<std::uint64_t> { return {}; },
                                  20) != meshable::native_input::IdfKeyboard::Result::detached)
            return false;
    }
    {
        meshable::native_sd::IdfPreparedSdPlatform platform;
        if (platform.claim(1)) return false;
    }
    {
        meshable::native_sd::IdfSdDetect detect;
        if (detect.sample() != meshable::native_sd::IdfSdDetect::Presence::unknown) return false;
    }
    {
        meshable::native_sd::IdfOfflineSdBoard board;
        if (board.reserve(1)) return false;
    }
    {
        meshable::native_sd::IdfSdSession session;
        if (session.acquire(1)) return false;
    }
    {
        meshable::native_sd::IdfRawReader raw;
        meshable::pager_storage::Sector512 scratch{};
        if (raw.read_sector(0, scratch)) return false;
    }
    {
        static meshable::native_display::IdfPanel panel;
        if (panel.write(0, 1, nullptr) != meshable::pager_display::PixelWrite::fault ||
            !panel.faulted())
            return false;
    }
    {
        static meshable::native_radio::IdfLr1121Probe probe;
        if (probe.start(100) ||
            probe.step() != meshable::native_radio::IdfLr1121Probe::State::detached ||
            probe.version() || !probe.retire() ||
            probe.step() != meshable::native_radio::IdfLr1121Probe::State::retired)
            return false;
    }
    {
        static meshable::pager_bus::IdfSpi spi;
        if (spi.poll(nullptr, 0) != meshable::pager_bus::IdfSpi::Result::rejected) return false;
    }
    {
        meshable::pager_bus::IdfPower detached;
        std::uint8_t value{};
        if (detached.read(meshable::pager_power::identity_register, value)) return false;
    }
    return true;
}
}  // namespace
#endif
extern "C" void app_main() {
#ifdef MESHABLE_NATIVE_STOCK_PAGER
    (void)meshable::native_random::seed_at_start();  // before any radio or ADC use
    using namespace meshable::native_pager;
    // Actual stock runtime, not a synthetic probe. Large graph remains static.
    // Identity on the SD card when one is in (v0.1.236), else in internal NVS;
    // Bluetooth bonds stay in NVS.
    // Bluetooth LE only when the user turns it on; LoRa after region setup; the
    // speaker only while a chime plays.
    // PMIC configured first.
    static StockPagerCommissioning stock;
    static meshable::native_bt::IdfContactStore contacts_store;
    // v0.1.236: an SD card carries a whole identity; without one the base
    // identity in NVS is used. The card service feeds this store.
    static auto& identity_store =
        meshable::native_memory::outer<meshable::contacts::IdentityStore>(contacts_store);
    static meshable::native_bt::IdfBluetooth bluetooth;
    static auto& contacts_app = meshable::native_memory::outer<meshable::contacts::App>(
        bluetooth, identity_store, meshable::contacts::Model::pager, meshable::firmware_version,
        meshable::contacts::pager_keys);
    static IdfPagerSession session(stock, &contacts_app);
    session.board().attach_identity(&identity_store);
    static auto& maps = meshable::native_memory::outer<meshable::map::Viewer>();
    session.board().attach_viewer(&maps);
    contacts_app.attach_places(&maps);
    // Maps for others and from them (v0.1.258): Wi-Fi is on only meanwhile.
    static meshable::native_wifi::IdfWifi wifi;
    static auto& passing = meshable::native_memory::outer<meshable::map::Passing>();
    passing.mover.attach(&wifi, &passing.share, &passing.streets);
    static meshable::map::MapLog map_log(
        [](const char* line) { ESP_LOGI("meshable_maps", "%s", line); });
    session.board().attach_maps(&passing, &map_log);
    contacts_app.attach_passing(&passing, &contacts_store);
    // The way its owner walks, and back again (v0.1.260): only here and on the card.
    static auto& way = meshable::native_memory::outer<meshable::places::Way>();
    static auto& ways = meshable::native_memory::outer<meshable::places::WayKeeper>();
    ways.attach(&way);
    session.board().attach_ways(&ways);
    contacts_app.attach_ways(&ways);
    static meshable::native_bt::IdfDeviceSettings device_settings(contacts_store);
    session.board().attach_settings(&device_settings);
    // LoRa (Meshtastic, experimental) and NFC join tags. Both radios stay
    // unpowered until the contacts app needs them; LoRa transmits only once
    // the user has chosen a region and only when sending a message, an
    // acknowledgement or this device's node info.
    // LR1121 or SX1262 edition, chosen by a chip check on the first LoRa start.
    static meshable::native_radio::IdfPagerRadio lora_radio(session.board());
    static auto& lora_node = meshable::native_memory::outer<meshable::mesh::Node>(lora_radio);
    // v0.1.232: MeshCore, one network at a time
    static auto& core_node = meshable::native_memory::outer<meshable::mesh::CoreNode>(lora_radio);
    static meshable::native_nfc::IdfSt25r3916 nfc_reader(session.board());
    contacts_app.attach_lora(&lora_node);
    contacts_app.attach_meshcore(&core_node);
    contacts_app.attach_nfc(&nfc_reader);
    // v0.1.235: X25519 and Ed25519 on the second core, off the UI loop (the
    // Pager's input checks stop it after a 100 ms gap in the loop).
    static meshable::native_worker::IdfWorker crypto_worker;  // started after the identity line
    contacts_app.attach_worker(crypto_worker);
    lora_node.attach_worker(crypto_worker);
    core_node.attach_worker(crypto_worker);
    contacts_app.set_first_run_setup(true);
    // v0.1.218: Meshable messaging is the front door. The device shell (power,
    // diagnostics, SD notes, energy saver) is one item away as "Device tools";
    // its Home row "B: Contacts and LoRa" comes back.
    contacts_app.set_extra("Device tools");
    contacts_app.show();
    // Identify this offline application in both the image and USB boot log.
    ESP_LOGI("meshable", "Pager offline runtime: %s",
             "MESHABLE_PAGER_RUNTIME_LR1121_EXPERIMENTAL_V1");
    static meshable::native_restart::Boot boot(contacts_app);
    boot.begin();
    (void)crypto_worker.start();  // jobs before this run inline
    if (!contacts_store.open())
        ESP_LOGI("meshable", "Device storage unavailable: %s", "contacts will not be kept");
    // What works on this device, for the screen and the installer page (v0.1.254).
    static meshable::native_check::IdfCheck device_check(contacts_app, "T-LoRa Pager");
    // The time (v0.1.253): kept by the clock chip, set by the installer page
    // over USB, a device nearby or by hand. The GPS receiver, whose words arrive
    // on GPIO 4, has power only while a page or a sharing needs the place (v0.1.255).
    static meshable::native_clock::IdfGps gps(meshable::pager_board::gnss_rx, &session.board());
    static meshable::native_clock::IdfTime device_time(contacts_app, contacts_store,
                                                       &session.board(), &gps);
    const auto report_fault = [](IdfPagerRuntime::Fault fault) {
        using F = IdfPagerRuntime::Fault;
        const char* reason = "board initialization or retirement";
        switch (fault) {
            case F::admission:
                reason = "board admission";
                break;
            case F::continuity:
                reason = "hardware continuity";
                break;
            case F::charger:
                reason = "charger check";
                break;
            case F::power:
                reason = session.power_detail();
                break;
            case F::clock:
                reason = "clock";
                break;
            case F::input:
                reason = "keyboard or encoder";
                break;
            case F::display:
                reason = "display";
                break;
            default:
                break;
        }
        ESP_LOGI("meshable", "Pager stopped: %s", reason);
    };
    if (!session.start()) {
        report_fault(session.runtime_fault());
        return;
    }
    ESP_LOGI("meshable", "Pager offline runtime: %s",
             "session started; waiting for power and input");
    device_time.begin();  // the chip's bus is up now
    bool announced = false;
    while (session.step() == IdfPagerSession::State::running) {
        if (!announced && session.visible()) {
            ESP_LOGI("meshable", "Meshable display ready: %s", "Pager");
            announced = true;
        }
        boot.step(announced);
        device_time.step();
        device_check.step(boot, device_time, [&](meshable::checks::Report& r) {
            session.facts(r, device_time.chip());
        });
        vTaskDelay(1);
    }
    report_fault(session.runtime_fault());
#else
    meshable::native_time::IdfClock clock;
#ifdef MESHABLE_NATIVE_CRYPTO_PROBE
    const bool crypto_ok = meshable::native_crypto::public_vector_probe();
#else
    const bool crypto_ok = true;  // Non-Linux host API-shape entry test only.
#endif
    const bool ok = crypto_ok && detached_interfaces() &&
                    meshable::native_probe::run_with_clock([&] { return clock.sample(); });
    ESP_LOGI("meshable", "COMPILE-ONLY synthetic self-test %s; RF and board I/O disabled",
             ok ? "PASS" : "FAIL");
#endif
}

#endif
