#pragma once
// What both devices are made of, connected once (v0.1.262): the contacts app
// with its storage and Bluetooth, maps and ways, the two mesh networks on the
// board's radio, the clock, the device check, and the worker on the second
// core. main.cpp adds what only one board has and says when each part starts.
//
// Keep these in static storage: they live as long as the program, and the
// radio's buffers are moved by DMA. What only the main loop uses is in the
// outer memory (idf_outer.hpp).
#include "idf_bluetooth.hpp"
#include "idf_boot.hpp"
#include "idf_check.hpp"
#include "idf_contact_store.hpp"
#include "idf_device_settings.hpp"
#include "idf_gps.hpp"
#include "idf_off.hpp"
#include "idf_outer.hpp"
#include "idf_time.hpp"
#include "idf_wifi.hpp"
#include "idf_worker.hpp"
#include "meshable/map/mover.hpp"
#include "meshable/version.hpp"

namespace meshable::native_device {
using native_memory::outer;

// Contacts: the NVS-backed record, the NimBLE link and the app over them.
struct Contacts {
    template <class Keys>
    Contacts(contacts::Model model, const Keys& keys) noexcept
        : identity(outer<contacts::IdentityStore>(store)),
          app(outer<contacts::App>(bluetooth, identity, model, firmware_version, keys)) {
        app.set_first_run_setup(true);
    }
    void open() noexcept {
        if (!store.open())
            ESP_LOGI("meshable", "Device storage unavailable: %s", "contacts will not be kept");
    }

    native_bt::IdfContactStore store;
    // v0.1.236: an SD card carries a whole identity; without one the base
    // identity in NVS is used. The card service feeds this store.
    contacts::IdentityStore& identity;
    native_bt::IdfBluetooth bluetooth;
    contacts::App& app;
};

// What a board gives besides its radio; null for what it does not have.
struct Fittings {
    const char* name;
    int gps_pin;  // where the GPS receiver's words arrive
    native_clock::GpsPower* gps_power;
    native_clock::ChipBus* clock_chip;
};

template <class Radio>
class Device {
public:
    template <class Board, class... RadioArgs>
    Device(Contacts& c, Board& board, const Fittings& fittings, RadioArgs&&... radio_args) noexcept
        : app_(c.app),
          ways_(outer<places::WayKeeper>()),
          settings_(c.store),
          boot_(c.app),
          gps_(fittings.gps_pin, fittings.gps_power),
          time_(c.app, c.store, fittings.clock_chip, &gps_),
          check_(c.app, fittings.name),
          radio_(board, std::forward<RadioArgs>(radio_args)...),
          node_(outer<mesh::Node>(radio_)),
          core_(outer<mesh::CoreNode>(radio_)) {
        auto& card = board.card_service();
        card.attach_identity(&c.identity);
        auto& maps = outer<map::Viewer>();
        card.attach_viewer(&maps);
        c.app.attach_places(&maps);
        // Maps for others and from them (v0.1.258): Wi-Fi is on only meanwhile.
        auto& passing = outer<map::Passing>();
        passing.mover.attach(&wifi_, &passing.share, &passing.streets);
        card.attach_maps(&passing, &map_log_);
        c.app.attach_passing(&passing, &c.store);
        // The way its owner walks, and back again (v0.1.260): only here and on the card.
        ways_.attach(&outer<places::Way>());
        card.attach_ways(&ways_);
        c.app.attach_ways(&ways_);
        board.attach_settings(&settings_);
        c.app.offer_off(true);
        // Meshtastic and MeshCore (v0.1.232) on one radio, one network at a
        // time. It stays in reset until the user has chosen a region.
        c.app.attach_lora(&node_);
        c.app.attach_meshcore(&core_);
        // v0.1.235: X25519 and Ed25519 on the second core, off the UI loop.
        c.app.attach_worker(worker_);
        node_.attach_worker(worker_);
        core_.attach_worker(worker_);
    }
    Device(const Device&) = delete;
    Device& operator=(const Device&) = delete;

    // Why it started, and which version this is.
    void begin() noexcept { boot_.begin(); }
    // Once the storage is open and the clock chip's bus is up.
    void begin_time() noexcept { time_.begin(); }
    void start_worker() noexcept { (void)worker_.start(); }  // jobs before this run inline
    // Every loop. `facts(report, time)`: what only this board knows.
    template <class Facts>
    void step(bool visible, Facts facts) noexcept {
        boot_.step(visible);
        time_.step();
        check_.step(boot_, time_, [&](checks::Report& r) { facts(r, time_); });
    }
    // Something else than `nothing` once: the program ends now (v0.1.267).
    template <class Card>
    contacts::Off leaving(Card& card) noexcept {
        const auto what =
            leaving_.step(app_, card, static_cast<std::uint64_t>(esp_timer_get_time()) / 1000);
        if (what == contacts::Off::off) boot_.keep_version();
        return what;
    }

private:
    contacts::App& app_;
    native_off::Leaving leaving_{};
    native_wifi::IdfWifi wifi_;
    map::MapLog map_log_{[](const char* line) { ESP_LOGI("meshable_maps", "%s", line); }};
    places::WayKeeper& ways_;
    native_bt::IdfDeviceSettings settings_;
    native_restart::Boot boot_;
    // The time (v0.1.253): from the installer page over USB, the clock chip, the
    // GPS receiver, a device nearby or by hand; the place too, while a page or a
    // sharing needs it (v0.1.255).
    native_clock::IdfGps gps_;
    native_clock::IdfTime time_;
    // What works on this device, for the screen and the installer page (v0.1.254).
    native_check::IdfCheck check_;
    Radio radio_;
    mesh::Node& node_;
    mesh::CoreNode& core_;
    native_worker::IdfWorker worker_;
};

}  // namespace meshable::native_device
