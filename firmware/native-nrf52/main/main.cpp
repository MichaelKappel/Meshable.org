// Meshable on the SenseCAP T1000-E (v0.1.264): the tracker that goes with a
// T-LoRa Pager or T-Deck Plus. What it does is in core/include/meshable/tracker;
// here it gets its chips.
#include "FreeRTOS.h"
#include "board.hpp"
#include "chip.hpp"
#include "esp_log.h"
#include "idf_bluetooth.hpp"
#include "idf_contact_store.hpp"
#include "idf_lr11xx.hpp"
#include "idf_random.hpp"
#include "idf_worker.hpp"
#include "log.hpp"
#include "meshable/tracker/button.hpp"
#include "meshable/tracker/check.hpp"
#include "power/battery_level.hpp"
#include "pulse.h"
#include "task.h"
#include "usb.hpp"

namespace meshable {
namespace {
namespace pin = t1000e;
constexpr const char* tag = "meshable";

struct RadioOnBoard final : native_radio::RadioBoard {
    bool radio_ready() noexcept override { return true; }
    bool radio_power(bool) noexcept override { return true; }  // always has it
    spi_device_handle_t radio_spi() noexcept override {
        return reinterpret_cast<spi_device_handle_t>(1);  // the only one
    }
};
constexpr native_radio::Lr11xxBoard lr1110{{pin::radio_reset, pin::radio_busy, pin::radio_irq},
                                           0x01,
                                           0x00,
                                           {0x0f, 0x00, 0x09, 0x0b, 0x0a, 0x00, 0x04, 0x00},
                                           false};

RadioOnBoard radio_board;
native_radio::IdfLr11xx radio{radio_board, lr1110};
mesh::Node node{radio};
mesh::CoreNode core{radio};
native_worker::IdfWorker worker;
native_bt::IdfContactStore store;
chip::Flash places{0xA0000, 64};
board::Gps gps;
board::Motion motion;
board::Player player;

contacts::Version version() {
    const char* t = MESHABLE_PROJECT_VERSION;
    const auto number = [&t] {
        const auto n = base::read_number(t);
        if (*t == '.') ++t;
        return static_cast<std::uint8_t>(n);
    };
    contacts::Version v{};
    v.major = number();
    v.minor = number();
    v.patch = static_cast<decltype(v.patch)>(base::read_number(t));
    return v;
}

// Everything off; the button or the cable starts it again.
tracker::Facts facts;
std::uint32_t percent = 255;
bool leaving;  // as soon as its last word has gone out

[[noreturn]] void switch_off() {
    node.stop();
    core.stop();
    gps.on(false);
    chip::set(pin::motion_power, false);
    chip::ran_well();
    while (chip::pin(pin::button))
        vTaskDelay(10);
    chip::sleep_until(pin::button);
}

// Its battery, a few times a minute.
void look_at_battery(tracker::Tracker& tracker, std::uint64_t now) {
    static unsigned empty;
    const bool cable = chip::usb_power();
    const auto supply = chip::supply();
    const int mv = supply.battery_mv;
    percent = mv ? pager_battery::percent_from_voltage(static_cast<std::uint16_t>(mv)) : 255;
    facts.battery_mv = mv;
    facts.charging = cable && !chip::pin(pin::charging);
    facts.warmth = tracker::degrees(supply.warmth_mv, mv);
    tracker.battery(percent, facts.charging, now);
    tracker.warm(facts.warmth, now);
    // Before the battery protects itself: a program that starts again and again
    // on an empty one looks like a broken one.
    empty = mv > 2000 && mv < 3150 && !cable ? empty + 1 : 0;
    if (empty == 3) {
        ESP_LOGI(tag, "Battery empty: %d mV", mv);
        tracker.goodbye(true, now);
        leaving = true;
    }
}

void tell_how_it_is(const tracker::Tracker& tracker, std::uint64_t now) {
    facts.gps_on = gps.is_on();
    facts.gps_lines = gps.lines();
    facts.motion = motion.there();
    facts.bluetooth = tracker.bluetooth_on();
    facts.stack_left = uxTaskGetStackHighWaterMark(nullptr) * 4;
    facts.memory_left = xPortGetMinimumEverFreeHeapSize();
    tracker::check(tracker, facts, MESHABLE_PROJECT_VERSION, percent, now, [](const char* line) {
        ESP_LOGI(tag, "Check: %s", line);
        // The log holds three thousand characters; the cable takes them meanwhile.
        for (int i = 0; i < 8; ++i) {
            usb::service();
            vTaskDelay(1);
        }
    });
}

void run(void*) {
    ESP_LOGI(tag, "Meshable %s on the SenseCAP T1000-E, started by %s, %u bad starts before",
             MESHABLE_PROJECT_VERSION, chip::start_reason(), chip::bad_starts());
    chip::watch();
    facts.started = chip::start_reason();
    facts.gave_up = chip::gave_up();
    facts.bad_starts = chip::bad_starts();
    facts.store = store.open();
    if (!facts.store) ESP_LOGE(tag, "%s", "Its records cannot be read");
    static native_bt::IdfBluetooth bluetooth;
    static tracker::Tracker tracker{bluetooth, store, places, node, core, version()};
    if (worker.start()) tracker.attach_worker(worker);
    ESP_LOGI(tag, "Movement sensor: %s", motion.begin() ? "there" : "no answer");
    usb::begin(tracker.log());

    tracker::Button button;
    std::uint64_t battery_at = 0, words_at = 60000;
    bool cable = chip::usb_power(), well = false;
    unsigned held_with_cable = 0;
    for (;;) {
        const auto now = chip::now_ms();
        chip::feed();
        if (const int task = pulse_missing()) device_failed("Bluetooth", task);
        usb::service();
        if (usb::asked()) tell_how_it_is(tracker, now);
        gps.service(tracker, now);
        if (motion.felt(now)) tracker.moved(now);
        tracker.service(now);
        gps.on(tracker.wants_places(now));
        if (now >= battery_at) {
            battery_at = now + 20000;
            look_at_battery(tracker, now);
        }

        // The way to a new version, whatever else works: the button held while
        // the cable goes in.
        const bool down = chip::pin(pin::button), plugged = chip::usb_power();
        if (plugged && !cable && down) held_with_cable = 1;
        cable = plugged;
        held_with_cable = held_with_cable && down && plugged ? held_with_cable + 1 : 0;
        if (held_with_cable > 25 || usb::drive_wanted()) chip::open_drive();

        using Told = tracker::Button::Told;
        switch (button.step(down, now)) {
            case Told::step:
                player.step();
                break;
            case Told::press:
                tracker.pressed(now);
                break;
            case Told::twice:
                tracker.all_well(now);
                break;
            case Told::help:
                tracker.help(now);
                break;
            case Told::pair:
                tracker.held(now);
                break;
            case Told::forget:
                tracker.forget_everything(now);
                break;
            case Told::off:
                player.off();
                while (player.playing()) {
                    player.service(chip::now_ms());
                    vTaskDelay(5);
                }
                tracker.goodbye(false, now);
                leaving = true;
                break;
            case Told::nothing:
                break;
        }
        if (leaving && tracker.may_go(now)) switch_off();
        if (const auto s = tracker.take_sound(); s != tracker::Sound::none) player.play(s);
        if (tracker.calling(now) && !player.playing()) player.play(tracker::Sound::call);
        if (tracker.alarming(now) && !player.playing()) player.play(tracker::Sound::alarm);
        player.service(now);
        // Quick: it can be paired with. A short light every three seconds: it runs.
        // Every ten: it does not know its place.
        const auto beat = tracker.pairing(now) ? now % 400 < 200
                          : tracker.calling(now) || tracker.helping(now) || tracker.alarming(now)
                              ? now % 200 < 100
                          : tracker.known(now) ? now % 3000 < 30
                                               : now % 10000 < 30;
        chip::set(pin::light, beat);

        if (!well && now > 20000) {
            well = true;
            chip::ran_well();
        }
        if (now >= words_at) {
            words_at = now + 600000;
            ESP_LOGI(tag,
                     "%u owners, GPS %s with %lu lines, LoRa %s, %u places kept, free: "
                     "stack %lu, memory %lu",
                     static_cast<unsigned>(tracker.owners()), gps.is_on() ? "on" : "off",
                     static_cast<unsigned long>(gps.lines()), tracker.radio_on() ? "on" : "off",
                     static_cast<unsigned>(tracker.log().size()),
                     static_cast<unsigned long>(uxTaskGetStackHighWaterMark(nullptr) * 4),
                     static_cast<unsigned long>(xPortGetMinimumEverFreeHeapSize()));
        }
        vTaskDelay(usb::in_use() || tracker.giving() ? 1 : tracker.dozing() ? 60 : 20);
    }
}
}  // namespace
}  // namespace meshable

int main() {
    using namespace meshable;
    namespace pin = t1000e;
    chip::begin();
    if (!native_random::seed_at_start()) device_failed("random", 0);
    chip::pin_in(pin::button, -1);
    chip::pin_in(pin::charging, 1);
    for (const int p :
         {pin::light, pin::buzzer, pin::buzzer_power, pin::sensor_power, pin::sensors_on,
          pin::motion_power, pin::gps_power, pin::gps_sleep, pin::radio_reset})
        chip::pin_out(p, p == pin::radio_reset);
    chip::pin_out(pin::radio_select, true);
    chip::pin_out(pin::radio_clock, false);
    chip::pin_out(pin::radio_mosi, false);
    chip::pin_in(pin::radio_miso);
    // The button held while the cable starts it: the drive of the bootloader.
    if (chip::started_by_cable()) {
        unsigned down = 0;
        while (chip::pin(pin::button) && down < 500000)
            ++down;
        if (down == 500000) chip::open_drive();
    }
    static StaticTask_t task;
    static StackType_t stack[3072];
    (void)xTaskCreateStatic(run, "tracker", std::size(stack), nullptr, 2, stack, &task);
    vTaskStartScheduler();
    return 0;
}
