// Start-up and restarts (v0.1.245): what survives a restart, what the user and
// the boot log are told, the order screen then radio, LoRa left off when the
// device keeps restarting, and device settings that save themselves.
#include "../native-idf/main/idf_restart.hpp"
#include "app/settings_keeper.hpp"
#include "check.hpp"
#include "contacts_sim.hpp"
#include "meshable/contacts/startup.hpp"
#include "meshable/contacts/touch.hpp"
#include <cstring>
#include <memory>
#include <string>
#include <type_traits>

using namespace meshable;
using Cause = RestartCause;
using Stage = RestartTrail::Stage;

namespace {
// Memory as the chip leaves it: whatever was there.
static_assert(std::is_trivially_copyable_v<RestartTrail> &&
              std::is_trivially_default_constructible_v<RestartTrail>);
struct Kept {
    RestartTrail kept;
    explicit Kept(int fill = 0xA5) { std::memset(static_cast<void*>(&kept), fill, sizeof kept); }
    RestartTrail& trail() { return kept; }
};
std::string said(const RestartTrail::Report& r) {
    char out[160];
    RestartTrail::describe(r, out, sizeof out);
    return out;
}
std::string noted(const RestartTrail::Report& r) {
    const char* n = RestartTrail::note(r);
    return n ? n : "";
}

struct Store final : contacts::Store {
    contacts::Saved kept{};
    bool has{};
    contacts::StoreRead load(contacts::Saved& out) noexcept override {
        if (!has) return contacts::StoreRead::empty;
        out = kept;
        return contacts::StoreRead::ok;
    }
    bool save(const contacts::Saved& s) noexcept override {
        kept = s;
        return has = true;
    }
};
struct Radio final : mesh::LoRaRadio {
    unsigned starts{};
    bool configure(const mesh::meshtastic::LoRaParams&) noexcept override {
        ++starts;
        return true;
    }
    bool transmit(const std::uint8_t*, std::size_t) noexcept override { return true; }
    bool channel_busy() noexcept override { return false; }
    Event poll(Frame&) noexcept override { return Event::none; }
    void sleep() noexcept override {}
    std::int8_t max_power_dbm(bool) const noexcept override { return 22; }
    bool supports_wide() const noexcept override { return true; }
};
// A device set to Meshtastic in the US, as the owner's.
struct Device {
    sim::Air air;
    sim::FakeLink link{air, 1};
    Store store;
    Radio radio;
    std::unique_ptr<mesh::Node> node;
    std::unique_ptr<contacts::App> app;  // after what it uses
    std::unique_ptr<contacts::Startup> startup;
    std::uint64_t now{};

    // One start of the device; the trail and the store outlive it.
    RestartTrail::Report boot(RestartTrail& trail, Cause cause) {
        store.kept.has_identity = store.kept.setup_done = store.kept.lora = store.has = true;
        store.kept.id = {1, 2, 3, 4};
        store.kept.name.assign("Pager");
        store.kept.settings.meshtastic.region = 1;  // US
        radio.starts = 0;
        now = 0;
        startup.reset();
        app.reset();
        app = std::make_unique<contacts::App>(link, store, contacts::Model::pager,
                                              contacts::Version{0, 1, 0}, contacts::pager_keys);
        // A restart begins with a radio nobody has started.
        node = std::make_unique<mesh::Node>(radio);
        app->attach_lora(node.get());
        app->show();
        startup = std::make_unique<contacts::Startup>(trail, *app);
        return startup->begin(cause);
    }
    void run(std::uint64_t ms, bool visible) {
        for (const auto end = now + ms; now < end; now += 20) {
            app->service(now);
            startup->step(visible, now);
        }
    }
    bool shows(const char* text) {
        ui::Screen s{};
        app->draw(s);
        char plain[ui::line_bytes + 1];
        for (std::size_t i = 0; i < s.count; ++i) {
            ui::plain(s.rows[i].text.data(), plain, sizeof plain);
            if (std::strstr(plain, text)) return true;
        }
        return false;
    }
    bool choose(const char* text) {
        ui::Screen s{};
        char plain[ui::line_bytes + 1];
        for (int i = 0; i < 30; ++i)
            app->input(contacts::Key::up, 0, now);
        for (int i = 0; i < 30; ++i) {
            app->draw(s);
            const int f = contacts::focus_row(s);
            if (f < 0) return false;
            ui::plain(s.rows[static_cast<std::size_t>(f)].text.data(), plain, sizeof plain);
            if (std::strstr(plain, text)) {
                app->input(contacts::Key::select, 0, now);
                return true;
            }
            app->input(contacts::Key::down, 0, now);
        }
        return false;
    }
};

void trail() {
    {
        // Whatever the memory holds after a power cut is never believed.
        for (const int fill : {0x00, 0xA5, 0xFF}) {
            Kept k{fill};
            const auto r = k.trail().begin(Cause::crash);
            CHECK(!r.known && r.in_a_row == 0 && r.seconds == 0 && !r.pause_radio());
            CHECK(said(r) == "a program fault");
        }
        // Even an intact trail says nothing about a start by the user.
        Kept k;
        k.trail().begin(Cause::power_on);
        k.trail().alive(5000);
        const auto r = k.trail().begin(Cause::power_on);
        CHECK(!r.known && said(r) == "power on or RST button" && noted(r).empty());
    }
    {
        Kept k;
        auto& t = k.trail();
        t.begin(Cause::power_on);
        t.stage(Stage::screen_on);
        t.stage(Stage::radio_start);
        t.alive(4999);
        t.alive(5001);
        auto r = t.begin(Cause::power_dip);
        CHECK(r.known && r.unexpected() && r.stage == Stage::radio_start && r.seconds == 5 &&
              r.in_a_row == 1 && !r.pause_radio());
        CHECK(said(r) ==
              "the supply voltage dropped too low (brownout), while the LoRa radio "
              "started, 5 s after start, 1 in a row");
        CHECK(noted(r) == "Restarted: power dropped. Charge the battery.");
        // The third in a row with the radio starting pauses it; the count
        // goes on while the radio stays off and the device still restarts.
        t.stage(Stage::radio_start);
        CHECK(t.begin(Cause::crash).in_a_row == 2);
        t.stage(Stage::radio_start);
        r = t.begin(Cause::stuck);
        CHECK(r.in_a_row == 3 && r.pause_radio() &&
              noted(r) == "LoRa paused: the device kept restarting.");
        t.stage(Stage::running);
        r = t.begin(Cause::power_dip);
        CHECK(r.in_a_row == 4 && r.pause_radio() &&
              noted(r) == "LoRa paused: power kept dropping. Charge the battery.");
        // Before the screen came on, the radio had nothing to do with it.
        r = t.begin(Cause::crash);
        CHECK(r.in_a_row == 5 && !r.pause_radio() &&
              noted(r) == "Restarted after a fault. Please report it.");
        // A minute of normal running ends the row; so does a restart on purpose.
        t.stage(Stage::running);
        t.alive(60000);
        r = t.begin(Cause::crash);
        CHECK(r.in_a_row == 1 && r.seconds == 60);
        t.stage(Stage::running);
        r = t.begin(Cause::usb);
        CHECK(r.known && !r.unexpected() && r.in_a_row == 0 && noted(r).empty() &&
              said(r) == "reset by the computer over USB");
        CHECK(t.begin(Cause::crash).in_a_row == 1);
    }
    {
        // One changed bit anywhere is noticed.
        Kept k;
        k.trail().begin(Cause::power_on);
        k.trail().stage(Stage::running);
        k.trail().alive(12000);
        const auto good = k;
        unsigned believed = 0;
        for (std::size_t i = 0; i < sizeof good.kept * 8; ++i) {
            Kept bad = good;
            unsigned char bytes[sizeof bad.kept];
            std::memcpy(bytes, &bad.kept, sizeof bytes);
            bytes[i / 8] ^= static_cast<unsigned char>(1u << (i % 8));
            std::memcpy(static_cast<void*>(&bad.kept), bytes, sizeof bytes);
            const auto r = bad.trail().begin(Cause::crash);
            // Padding bytes carry nothing.
            if (r.known && (r.stage != Stage::running || r.seconds != 12 || r.in_a_row != 1))
                ++believed;
        }
        CHECK(believed == 0);
    }
    {
        // The count stops growing; it never wraps back to "first".
        Kept k;
        k.trail().begin(Cause::crash);
        for (int i = 0; i < 400; ++i)
            k.trail().begin(Cause::crash);
        CHECK(k.trail().begin(Cause::crash).in_a_row >= 200);
    }
    for (const auto c : {Cause::power_on, Cause::power_dip, Cause::crash, Cause::stuck, Cause::usb,
                         Cause::software, Cause::other})
        CHECK(std::strlen(RestartTrail::words(c)) > 4);
    for (const auto s : {Stage::starting, Stage::screen_on, Stage::radio_start, Stage::running})
        CHECK(std::strlen(RestartTrail::words(s)) > 4);
}

void causes() {
    // What the chip reports, as told to the user. A plain watchdog reset is
    // how the installer restarts a device: nothing to warn about.
    const std::pair<esp_reset_reason_t, Cause> all[] = {{ESP_RST_POWERON, Cause::power_on},
                                                        {ESP_RST_EXT, Cause::power_on},
                                                        {ESP_RST_BROWNOUT, Cause::power_dip},
                                                        {ESP_RST_PWR_GLITCH, Cause::power_dip},
                                                        {ESP_RST_PANIC, Cause::crash},
                                                        {ESP_RST_CPU_LOCKUP, Cause::crash},
                                                        {ESP_RST_INT_WDT, Cause::stuck},
                                                        {ESP_RST_TASK_WDT, Cause::stuck},
                                                        {ESP_RST_USB, Cause::usb},
                                                        {ESP_RST_JTAG, Cause::usb},
                                                        {ESP_RST_SW, Cause::software},
                                                        {ESP_RST_DEEPSLEEP, Cause::software},
                                                        {ESP_RST_WDT, Cause::other},
                                                        {ESP_RST_UNKNOWN, Cause::other}};
    for (const auto& [reason, cause] : all) {
        sdk_system_stub::reason = reason;
        CHECK(native_restart::cause() == cause);
    }
}

void order() {
    Kept k;
    Device d;
    CHECK(noted(d.boot(k.trail(), Cause::power_on)).empty());
    using Lora = contacts::App::Lora;
    // However long the first screen takes, the radio waits for it.
    d.run(5000, false);
    CHECK(d.radio.starts == 0 && d.app->lora_state() == Lora::starting);
    char badge[24];
    d.app->lora_badge(badge, sizeof badge);
    CHECK(std::string(badge) == "LORA ...");
    d.run(200, true);
    CHECK(d.radio.starts == 0);
    d.run(400, true);
    CHECK(d.radio.starts > 0 && d.app->lora_state() == Lora::on);
    // The trail followed along.
    d.run(1000, true);
    CHECK(k.trail().begin(Cause::crash).stage == Stage::running);
}

void repeated_restarts() {
    Kept k;
    Device d;
    using Lora = contacts::App::Lora;
    d.boot(k.trail(), Cause::power_on);
    // It stops each time shortly after the radio started.
    for (int i = 1; i <= 2; ++i) {
        d.run(1000, true);
        CHECK(d.radio.starts > 0);
        const auto r = d.boot(k.trail(), Cause::power_dip);
        CHECK(r.in_a_row == static_cast<unsigned>(i));
        d.run(40, true);
        CHECK(d.shows("Restarted: power dropped."));
    }
    d.run(1000, true);
    CHECK(d.boot(k.trail(), Cause::power_dip).pause_radio());
    d.run(15000, true);
    CHECK(d.radio.starts == 0 && d.app->lora_state() == Lora::paused);
    CHECK(d.shows("LoRa paused: power kept dropping"));
    char badge[24];
    d.app->lora_badge(badge, sizeof badge);
    CHECK(std::string(badge) == "LORA PAUSED");
    d.run(8000, true);  // the note leaves the screen by itself
    CHECK(!d.shows("LoRa paused: power kept"));
    // The choice is the user's: LoRa is still switched on, and one tap away.
    CHECK(d.store.kept.lora);
    CHECK(d.choose("My network") && d.shows("Try LoRa again") && d.choose("Try LoRa again"));
    d.run(100, true);
    CHECK(d.radio.starts > 0 && d.app->lora_state() == Lora::on && d.store.kept.lora);
    // A start by the user starts LoRa as usual.
    d.boot(k.trail(), Cause::power_on);
    d.run(1000, true);
    CHECK(d.radio.starts > 0);
}

struct Port final : pager_app::SettingsPort {
    pager_app::SettingsBlob kept{};
    pager_app::StorageRead state{pager_app::StorageRead::missing};
    unsigned reads{}, writes{};
    bool fail{};
    pager_app::StorageRead read(pager_app::SettingsBlob& out) noexcept override {
        ++reads;
        if (state == pager_app::StorageRead::ok) out = kept;
        return state;
    }
    bool write(const pager_app::SettingsBlob& b) noexcept override {
        ++writes;
        if (fail) return false;
        kept = b;
        state = pager_app::StorageRead::ok;
        return true;
    }
};

void settings() {
    using namespace pager_app;
    Port port;
    std::uint64_t now = 0;
    const auto run = [&](SettingsKeeper& k, DeviceSettings& s, std::uint64_t ms) {
        for (const auto end = now + ms; now < end; now += 20)
            k.service(s, port, now);
    };
    {
        // Nothing saved yet: the defaults stay, nothing is written.
        SettingsKeeper k;
        DeviceSettings s;
        run(k, s, 5000);
        CHECK(port.reads == 1 && port.writes == 0 && s.value() == PreferencesState{});
        // Several changes in a row are one write, soon after the last.
        auto v = s.value();
        for (const std::uint8_t level : {100, 25, 50}) {
            v.brightness = level;
            CHECK(s.replace(v));
            run(k, s, 1000);
        }
        CHECK(port.writes == 0);
        run(k, s, 1000);
        CHECK(port.writes == 1 && !s.changes_pending() && s.status() == SettingsStatus::saved);
        run(k, s, 60000);
        CHECK(port.writes == 1);
        v.keyboard_light = false;
        CHECK(s.replace(v));
        run(k, s, 2000);
        CHECK(port.writes == 2);
    }
    {
        // After a restart they are back.
        SettingsKeeper k;
        DeviceSettings s;
        run(k, s, 20);
        CHECK(s.value().brightness == 50 && !s.value().keyboard_light);
        // A failed write is not hammered; the next change tries again.
        port.fail = true;
        const auto writes = port.writes;
        auto v = s.value();
        v.mute = true;
        CHECK(s.replace(v));
        run(k, s, 60000);
        CHECK(port.writes == writes + 1 && s.value().mute);
        port.fail = false;
        v.volume = 20;
        CHECK(s.replace(v));
        run(k, s, 2000);
        CHECK(!s.changes_pending());
        // Asked for on the settings page: save now, load, and compare.
        v.volume = 40;
        CHECK(s.replace(v) && s.request_save());
        run(k, s, 20);
        CHECK(!s.changes_pending() && !s.request());
        v.volume = 100;
        CHECK(s.replace(v) && s.request_load());
        run(k, s, 20);
        CHECK(!s.request() && s.value().volume == 40);
        CHECK(s.request_revalidation());
        run(k, s, 20);
        CHECK(!s.request() && s.baseline_check() == BaselineCheck::matched);
    }
    {
        // A change made before the first load wins over the stored copy.
        SettingsKeeper k;
        DeviceSettings s;
        auto v = s.value();
        v.brightness = 100;
        CHECK(s.replace(v));
        run(k, s, 3000);
        CHECK(s.value().brightness == 100 && !s.changes_pending());
        PreferencesState back{};
        CHECK(decode_settings(port.kept, back) && back.brightness == 100);
    }
    // Each answer of the store is told apart when comparing.
    const std::pair<StorageRead, BaselineCheck> answers[] = {
        {StorageRead::missing, BaselineCheck::no_baseline},
        {StorageRead::invalid, BaselineCheck::invalid},
        {StorageRead::unsupported, BaselineCheck::unsupported},
        {StorageRead::unavailable, BaselineCheck::unavailable}};
    for (const auto& [state, expect] : answers) {
        SettingsKeeper k;
        DeviceSettings s;
        port.state = state;
        run(k, s, 20);
        CHECK(s.request_revalidation());
        run(k, s, 20);
        CHECK(s.baseline_check() == expect);
    }
}
}  // namespace

int main() {
    trail();
    causes();
    order();
    repeated_restarts();
    settings();
    return meshable_test::summary("startup");
}
