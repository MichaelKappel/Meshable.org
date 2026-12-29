#pragma once
#include "display/raster.hpp"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "driver/i2c_master.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <cstring>
#include "esp_timer.h"
#include "idf_portable.hpp"
#include "meshable/contacts/app.hpp"
#include "meshable/contacts/touch.hpp"
#include "esp_log.h"
#include "meshable/ui/render.hpp"
#include "meshable/version.hpp"
#include "idf_speaker.hpp"
#include "idf_sx1262.hpp"
#include "app/device_sounds.hpp"
#include "app/settings_keeper.hpp"
#include <atomic>
#include <optional>

// LILYGO T-Deck Plus only. Shared SPI flash peripherals remain deselected.
// The C3 keyboard owns address 0x55. Never use Pager power drivers here.
namespace meshable::deck {
// Trackball: hall-sensor pulses on GPIO 3 (up), 15 (down), 1 (left) and
// 2 (right), active low with pull-ups, as in LilyGoLib (pins_arduino.h,
// rev 7d81fa3) and Meshtastic's T-Deck variant (TB_UP/DOWN/LEFT/RIGHT,
// FALLING, threshold 3). The ISR only counts; the loop decides. The GPIO ISR
// service is installed without ESP_INTR_FLAG_IRAM, so the handler stays in
// flash and is simply deferred while flash is busy.
namespace trackball {
inline constexpr int pins[4] = {3, 15, 1, 2};  // up, down, left, right
inline std::atomic<std::uint32_t> pulses[4];
inline void on_pulse(void* arg) {
    pulses[reinterpret_cast<std::uintptr_t>(arg)].fetch_add(1, std::memory_order_relaxed);
}
inline constexpr std::uint32_t threshold = 3;
inline constexpr std::int64_t settle_us = 400000;  // forget partial rolls
}  // namespace trackball

// Touch panel (v0.1.230): GT911 on the keyboard's I2C bus (SDA 18, SCL 8),
// address 0x5D (0x14 if the panel strapped that way), polled; INT (GPIO 16)
// unused. Orientation as LilyGO's T-Deck Touchpad example for this display
// rotation (MADCTL 0x60): max 320x240, swap XY, mirror Y; SensorLib applies
// swap then mirror, so screen x = raw y and screen y = 240 - raw x.
namespace touch {
inline constexpr std::uint16_t addresses[2] = {0x5D, 0x14};
inline constexpr std::uint16_t product_id = 0x8140, status = 0x814E, point1 = 0x814F;
inline contacts::Touch to_screen(std::uint16_t raw_x, std::uint16_t raw_y) {
    contacts::Touch t{};
    t.pressed = true;
    t.x = raw_y > 319 ? 319 : raw_y;
    const int y = 240 - (raw_x > 240 ? 240 : raw_x);
    t.y = y > 239 ? 239 : y;
    return t;
}
}  // namespace touch

class Session final : public native_radio::RadioBoard {
    portable::Service storage_;
    spi_device_handle_t lcd_{}, radio_{};
    bool started_{};
    i2c_master_bus_handle_t bus_{};
    i2c_master_dev_handle_t keys_{}, touch_{};
    std::array<i2c_master_dev_handle_t, 2> touch_dev_{};
    contacts::Gestures gestures_{};
    bool touch_ok_{};
    // v0.1.231: the panel may answer late, so it is looked for again every
    // 2 s for 20 s; the last touch is shown on the bottom row for 6 s.
    std::int64_t started_us_{}, touch_until_{}, touch_next_{}, touch_seen_us_{};
    contacts::Touch touch_last_{};
    bool tap_moved_{};
    std::uint16_t raw_x_{}, raw_y_{};
    using Line = std::array<char, ui::line_bytes + 1>;
    std::array<Line, 15> rows_{}, painted_{};
    std::array<ui::Role, 15> roles_{}, painted_role_{};
    std::uint8_t tone_{ui::mint}, painted_tone_{ui::mint};
    ui::Screen screen_{};
    std::array<ui::Pixel, 320 * 4> strip_{};
    std::array<char, 321> draft_{}, note_{};
    std::size_t used_{};
    std::int64_t last_input_{};
    bool draining_{}, reading_{}, down_{}, lit_{}, keyboard_ok_{}, saved_{}, trackball_ok_{};
    contacts::App* app_{};
    std::uint32_t attention_{};
    // Keyboard light (v0.1.245): the keyboard's own processor drives it, on
    // command 0x01 with a level (T-Deck Keyboard_ESP32C3.ino, 2024-12-25 or
    // later; older keyboard firmware ignores it and only knows its ALT+B).
    static constexpr std::uint8_t key_light_level = 127;
    pager_app::SettingsPort* settings_port_{};
    pager_app::DeviceSettings settings_{};
    pager_app::SettingsKeeper keeper_{};
    bool keys_lit_{};
    std::int64_t keys_retry_{};
    native_sound::IdfDeckSpeaker speaker_{};
    sound::Player player_{speaker_};
    sound::Vibration motor_{};  // this device has none
    std::array<std::uint32_t, 4> roll_{};
    std::int64_t last_roll_{};
    unsigned stable_{};
    alignas(4) std::array<std::uint8_t, 320 * 2 * 4> pixels_{};
    static gpio_num_t pin(int n) { return static_cast<gpio_num_t>(n); }
    static bool output(int n, int value) {
        gpio_config_t c{};
        c.mode = GPIO_MODE_OUTPUT;
        c.pin_bit_mask = 1ULL << n;
        return gpio_set_level(pin(n), value) == ESP_OK && gpio_config(&c) == ESP_OK;
    }
    static void wait(unsigned ms) { vTaskDelay(pdMS_TO_TICKS(ms) + 1); }
    bool send(bool data, const void* p, unsigned size) {
        spi_transaction_t t{};
        t.tx_buffer = p;
        t.length = size * 8;
        return gpio_set_level(pin(11), data) == ESP_OK &&
               spi_device_polling_transmit(lcd_, &t) == ESP_OK;
    }
    bool cmd(std::uint8_t op) { return send(false, &op, 1); }
    bool reg(std::uint8_t op, std::uint8_t val) { return cmd(op) && send(true, &val, 1); }
    // One text row through the shared renderer, in four-scanline strips.
    bool draw(unsigned row) {
        const unsigned y = row * 16;
        const std::uint8_t xs[] = {0, 0, 1, 63}, ys[] = {0, static_cast<std::uint8_t>(y), 0,
                                                         static_cast<std::uint8_t>(y + 15)};
        if (!cmd(0x2a) || !send(true, xs, 4) || !cmd(0x2b) || !send(true, ys, 4) || !cmd(0x2c))
            return false;
        for (unsigned strip = 0; strip < 16; strip += 4) {
            ui::render_row(ui::deck, ui::night,
                           std::string_view(rows_[row].data(), rows_[row].size()), roles_[row],
                           strip, 4, strip_.data(), tone_, app_ ? app_->picture() : nullptr);
            for (unsigned i = 0; i < strip_.size(); ++i) {
                pixels_[2 * i] = strip_[i] >> 8;
                pixels_[2 * i + 1] = strip_[i] & 255;
            }
            if (!send(true, pixels_.data(), pixels_.size())) return false;
        }
        painted_[row] = rows_[row];
        painted_role_[row] = roles_[row];
        return true;
    }
    bool paint(bool all) {
        if (tone_ != painted_tone_) {
            all = true;
            painted_tone_ = tone_;
        }  // a new section repaints every row
        for (unsigned n = 0; n < 15; ++n)
            if ((all || rows_[n] != painted_[n] || roles_[n] != painted_role_[n]) && !draw(n))
                return false;
        return true;
    }
    void line(unsigned n, const char* s) {
        std::memcpy(rows_[n].data(), s, std::min<std::size_t>(40, std::strlen(s)));
    }
    bool app_screen() const { return app_ && app_->active() && !storage_.book.visible(); }
    bool render(bool all = false) {
        rows_ = {};
        roles_.fill(ui::Role::text);
        tone_ = ui::mint;
        if (app_screen()) {
            app_->draw(screen_);
            tone_ = screen_.tone;
            for (unsigned i = 0; i < screen_.count && i < 13; ++i) {
                rows_[i] = screen_.rows[i].text;
                roles_[i] = screen_.rows[i].role;
            }
            // Status chips (Bluetooth, LoRa) left, the time right, or the version
            // while it is not known; the words say it all.
            char chips[ui::line_bytes + 1], time[12], right[16];
            app_->status_line(chips, sizeof chips);
            app_->clock_text(time, sizeof time);
            if (*time)
                std::snprintf(right, sizeof right, "%s ", time);
            else
                std::snprintf(right, sizeof right, "v%s ", meshable::version_text);
            ui::Line l{};
            ui::spread(l, ui::Role::muted, chips, right);
            rows_[13].fill(0);
            std::memcpy(rows_[13].data(), l.text.data(), l.size());
            roles_[13] = ui::Role::muted;
            // Keyboard or trackball problems first, then a touch in the last
            // 6 s, then the SD notice, then a missing touch panel.
            const char* problem = !keyboard_ok_    ? " Keyboard unavailable"
                                  : !trackball_ok_ ? " Trackball unavailable"
                                                   : nullptr;
            if (problem) {
                line(14, problem);
                roles_[14] = ui::Role::warn;
            } else if (!touch_line(true)) {
                if (storage_.unavailable()) {
                    line(14, " SD unavailable - notes in RAM only");
                    roles_[14] = ui::Role::warn;
                } else
                    (void)touch_line(false);
            }
            return paint(all);
        }
        if (storage_.book.visible()) {
            storage_.book.draw(storage_.rows, false);
            for (unsigned i = 0; i < storage_.rows.size(); ++i)
                std::memcpy(rows_[i].data(), storage_.rows[i].data(),
                            std::min(rows_[i].size(), storage_.rows[i].size()));
            roles_[0] = ui::Role::title;
            if (!keyboard_ok_) {
                line(13, "Keyboard unavailable");
                roles_[13] = ui::Role::warn;
            }
            return paint(all);
        }
        line(0, " Meshable OS   |   T-Deck Plus");
        roles_[0] = ui::Role::title;
        line(1, " Notes on this device");
        roles_[1] = ui::Role::strong;
        if (app_) line(3, " Trackball left: Bluetooth contacts");
        line(2, reading_ ? " Saved note   /   RAM only" : " Local draft   /   RAM only");
        roles_[2] = ui::Role::strong;
        const auto& src = reading_ ? note_ : draft_;
        for (unsigned i = 0; i < 320 && src[i]; ++i)
            rows_[4 + i / 40][i % 40] = src[i];
        if (!reading_ && used_ < 320) rows_[4 + used_ / 40][used_ % 40] = '_';
        if (reading_ && !saved_) line(4, " No note saved yet.");
        line(12, !keyboard_ok_  ? " Keyboard unavailable"
                 : reading_     ? " Click trackball to resume editing"
                 : used_ == 320 ? " Draft full   /   Backspace to edit"
                                : " Enter saves one note in RAM");
        line(13, reading_ ? " Typing resumes your draft" : " Click trackball to view saved note");
        line(14, storage_.unavailable() ? " SD unavailable - RAM only"
                                        : " Restart clears the draft and note");
        for (unsigned n = 12; n < 15; ++n)
            roles_[n] = ui::Role::hint;
        if (!keyboard_ok_) roles_[12] = ui::Role::warn;
        if (storage_.unavailable()) roles_[14] = ui::Role::warn;
        return paint(all);
    }
    // One trackball step from the pulse counts, or nothing yet.
    std::optional<contacts::Key> roll(std::int64_t now) {
        bool moved = false;
        for (unsigned i = 0; i < 4; ++i) {
            const auto n = trackball::pulses[i].exchange(0, std::memory_order_relaxed);
            if (n) {
                roll_[i] += n;
                moved = true;
            }
        }
        if (moved)
            last_roll_ = now;
        else if (now - last_roll_ > trackball::settle_us)
            roll_ = {};
        unsigned best = 0;
        for (unsigned i = 1; i < 4; ++i)
            if (roll_[i] > roll_[best]) best = i;
        if (roll_[best] < trackball::threshold) return std::nullopt;
        roll_ = {};
        constexpr contacts::Key keys[4] = {contacts::Key::up, contacts::Key::down,
                                           contacts::Key::back, contacts::Key::select};
        return keys[best];
    }
    bool gt911_read(std::uint16_t reg, std::uint8_t* out, std::size_t n) {
        const std::uint8_t a[2] = {static_cast<std::uint8_t>(reg >> 8),
                                   static_cast<std::uint8_t>(reg)};
        return touch_ && i2c_master_transmit_receive(touch_, a, 2, out, n, 20) == ESP_OK;
    }
    bool gt911_clear() {
        const std::uint8_t a[3] = {static_cast<std::uint8_t>(touch::status >> 8),
                                   static_cast<std::uint8_t>(touch::status), 0};
        return touch_ && i2c_master_transmit(touch_, a, 3, 20) == ESP_OK;
    }
    // Product ID "911" at 0x5D, then 0x14; three reads each, as SensorLib.
    bool probe_touch() {
        for (std::size_t i = 0; i < touch_dev_.size(); ++i) {
            if (!touch_dev_[i]) {
                i2c_device_config_t t{};
                t.dev_addr_length = I2C_ADDR_BIT_LEN_7;
                t.device_address = touch::addresses[i];
                t.scl_speed_hz = 100000;
                if (i2c_master_bus_add_device(bus_, &t, &touch_dev_[i]) != ESP_OK) {
                    touch_dev_[i] = nullptr;
                    continue;
                }
            }
            touch_ = touch_dev_[i];
            for (int attempt = 0; attempt < 3; ++attempt) {
                std::uint8_t id[4]{};
                if (gt911_read(touch::product_id, id, sizeof id) && id[0] == '9' && id[1] == '1' &&
                    id[2] == '1') {
                    (void)gt911_clear();
                    ESP_LOGI("meshable", "Touch panel: %s",
                             i == 0 ? "GT911 at 0x5D" : "GT911 at 0x14");
                    return true;
                }
            }
        }
        touch_ = nullptr;
        return false;
    }
    void look_for_touch(std::int64_t now) {
        if (touch_ok_ || !keyboard_ok_ || now < touch_next_ || touch_until_ == 0) return;
        touch_next_ = now + 2000000;
        touch_ok_ = probe_touch();
        if (!touch_ok_ && touch_next_ >= touch_until_) {
            touch_until_ = 0;
            ESP_LOGI("meshable", "Touch panel: %s", "none found; keyboard and trackball only");
        }
    }
    // One poll: a report with a finger (count 1..5, read even without the
    // ready bit, as SensorLib), a report of no finger (ready bit, count 0),
    // or nothing new (status 0).
    // True when the panel has something new to say.
    bool read_touch(contacts::Touch& t) {
        std::uint8_t st{};
        if (!gt911_read(touch::status, &st, 1) || st == 0) return false;
        const unsigned points = st & 0x0f;
        std::uint8_t p[8]{};
        if (points >= 1 && points <= 5 && gt911_read(touch::point1, p, sizeof p)) {
            raw_x_ = static_cast<std::uint16_t>(p[1] | (p[2] << 8));
            raw_y_ = static_cast<std::uint16_t>(p[3] | (p[4] << 8));
            t = touch::to_screen(raw_x_, raw_y_);
            touch_last_ = t;
            touch_seen_us_ = esp_timer_get_time();
        }
        (void)gt911_clear();
        return t.pressed || (st & 0x80);
    }
    // The bottom row: the last touch (recent), or that no panel was found.
    bool touch_line(bool recent) {
        const auto now = esp_timer_get_time();
        char text[ui::line_bytes + 1];
        if (recent) {
            if (!touch_ok_ || !touch_seen_us_ || now - touch_seen_us_ >= 6000000) return false;
            if (tap_moved_)  // v0.1.237: the first tap only highlighted a row
                std::snprintf(text, sizeof text, " Tap again to choose (row %d, %d,%d)",
                              touch_last_.y / 16, touch_last_.x, touch_last_.y);
            else
                std::snprintf(text, sizeof text, " Touch %d,%d row %d (raw %u,%u)", touch_last_.x,
                              touch_last_.y, touch_last_.y / 16, static_cast<unsigned>(raw_x_),
                              static_cast<unsigned>(raw_y_));
            line(14, text);
            roles_[14] = tap_moved_ ? ui::Role::strong : ui::Role::muted;
            return true;
        }
        if (touch_ok_ || touch_until_ != 0 || now - started_us_ >= 60000000) return false;
        line(14, " Touch panel not found");
        roles_[14] = ui::Role::muted;
        return true;
    }
    void app_touch(const contacts::Gestures::Result& g, std::uint64_t now_ms) {
        if (contacts::map_gesture(*app_, g)) {
            tap_moved_ = false;
        } else if (g.kind == contacts::Gestures::Kind::tap &&
                   contacts::check_tap(*app_, screen_, g.x, g.y)) {
            tap_moved_ = false;
        } else if (g.kind == contacts::Gestures::Kind::tap) {
            const auto row = static_cast<std::size_t>(g.y / 16);
            ESP_LOGI("meshable", "Touch tap: row %u at %d,%d raw %u,%u", static_cast<unsigned>(row),
                     g.x, g.y, static_cast<unsigned>(raw_x_), static_cast<unsigned>(raw_y_));
            // Touch pattern (v0.1.237): first tap highlights, a second tap
            // on the highlighted row acts. The bottom row says so.
            tap_moved_ = contacts::tap(*app_, screen_, row, now_ms) == contacts::TapResult::moved;
        } else if (g.kind != contacts::Gestures::Kind::none) {
            tap_moved_ = false;
            contacts::swipe(*app_, g, now_ms);
        }
    }
    bool start_trackball() {
        gpio_config_t c{};
        for (const int p : trackball::pins)
            c.pin_bit_mask |= 1ULL << p;
        c.mode = GPIO_MODE_INPUT;
        c.pull_up_en = GPIO_PULLUP_ENABLE;
        c.intr_type = GPIO_INTR_NEGEDGE;
        if (gpio_config(&c) != ESP_OK) return false;
        const auto e = gpio_install_isr_service(0);
        if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) return false;
        for (std::uintptr_t i = 0; i < 4; ++i)
            if (gpio_isr_handler_add(pin(trackball::pins[i]), trackball::on_pulse,
                                     reinterpret_cast<void*>(i)) != ESP_OK)
                return false;
        return true;
    }
    void light_keys(std::int64_t now) {
        const bool wanted = settings_.value().keyboard_light;
        const bool want = lit_ && (app_ ? app_->key_light(wanted) : wanted);
        if (want == keys_lit_ || !keys_ || now < keys_retry_) return;
        const std::uint8_t command[2] = {0x01, want ? key_light_level : std::uint8_t{}};
        if (i2c_master_transmit(keys_, command, 2, 20) == ESP_OK)
            keys_lit_ = want;
        else
            keys_retry_ = now + 2000000;  // the keyboard may still be starting
    }
    // Keys and trackball for the Bluetooth contacts app.
    void app_input(bool click, bool ok, std::uint8_t key, std::optional<contacts::Key> dir,
                   std::uint64_t now_ms) {
        using K = contacts::Key;
        if (click) app_->input(K::select, 0, now_ms);
        // The trackball moves the map; everywhere else left is back and right opens.
        if (dir && app_->map_open()) {
            constexpr int step = 64;
            app_->map_pan(*dir == K::back     ? -step
                          : *dir == K::select ? step
                                              : 0,
                          *dir == K::up     ? -step
                          : *dir == K::down ? step
                                            : 0);
        } else if (dir) {
            app_->input(*dir, 0, now_ms);
        }
        if (ok && key) {
            if (key == 13 || key == 10)
                app_->input(K::select, 0, now_ms);
            else if (key == 8 || key == 127)
                app_->input(K::erase, 0, now_ms);
            else if (key >= 32 && key <= 126)
                app_->input(K::character, static_cast<char>(key), now_ms);
        }
        (void)app_->take_extra();  // leaving the app shows the notes
        if (app_->take_key_light()) {
            auto state = settings_.value();
            state.keyboard_light = !state.keyboard_light;
            (void)settings_.replace(state);
        }
    }

public:
    explicit Session(contacts::App* app = nullptr) : app_(app) {}
    // v0.1.236: identities on the SD card; before start().
    void attach_identity(contacts::IdentityStore* store) { storage_.attach_identity(store); }
    void attach_viewer(map::Viewer* viewer) { storage_.attach_viewer(viewer); }
    void attach_maps(map::Passing* pass, map::MapLog* log) { storage_.attach_maps(pass, log); }
    void attach_ways(places::WayKeeper* ways) { storage_.attach_ways(ways); }
    void attach_settings(pager_app::SettingsPort* port) { settings_port_ = port; }
    bool visible() const { return lit_; }
    // What only this board knows, for the device check (v0.1.254).
    void facts(checks::Report& r) const {
        using checks::Part;
        using checks::Result;
        if (!keyboard_ok_) r.measured(Part::keys, Result::fails, "the keyboard does not answer");
        if (!trackball_ok_) r.measured(Part::roller, Result::fails, "did not start");
        if (touch_ok_)
            r.measured(Part::touch, Result::untried, "the panel answers");
        else if (touch_until_)
            r.measured(Part::touch, Result::untried, "being looked for");
        else
            r.measured(Part::touch, Result::fails, "no panel found");
    }
    void dark() {
        storage_.stop();
        if (lit_) gpio_set_level(pin(42), 0);
        lit_ = false;
        light_keys(keys_retry_);
        player_.shut(static_cast<std::uint64_t>(esp_timer_get_time()) / 1000);
    }
    bool start() {
        if (!output(42, 0) || !output(9, 1) || !output(39, 1) || !output(12, 1) || !output(11, 0) ||
            !output(10, 1))
            return false;
        wait(250);
        gpio_config_t button{};
        button.pin_bit_mask = 1;
        button.mode = GPIO_MODE_INPUT;
        button.pull_up_en = GPIO_PULLUP_ENABLE;
        if (gpio_config(&button) != ESP_OK) return false;
        down_ = gpio_get_level(pin(0)) == 0;
        spi_bus_config_t spi{};
        spi.mosi_io_num = 41;
        spi.miso_io_num = 38;
        spi.sclk_io_num = 40;
        spi.quadwp_io_num = spi.quadhd_io_num = spi.data4_io_num = spi.data5_io_num =
            spi.data6_io_num = spi.data7_io_num = -1;
        spi.max_transfer_sz = pixels_.size();
        spi_device_interface_config_t dev{};
        dev.clock_speed_hz = 20000000;
        dev.spics_io_num = 12;
        dev.queue_size = 1;
        if (spi_bus_initialize(SPI2_HOST, &spi, SPI_DMA_CH_AUTO) != ESP_OK) return false;
        if (!storage_.start(39) && !output(39, 1)) return false;
        if (spi_bus_add_device(SPI2_HOST, &dev, &lcd_) != ESP_OK || !cmd(1)) return false;
        // SX1262 (CS 9, mode 0, 8 MHz) on the same bus; idle until LoRa is set up.
        spi_device_interface_config_t radio{};
        radio.clock_speed_hz = 8000000;
        radio.spics_io_num = 9;
        radio.queue_size = 1;
        if (spi_bus_add_device(SPI2_HOST, &radio, &radio_) != ESP_OK) radio_ = nullptr;
        wait(160);
        if (!cmd(0x11)) return false;
        wait(130);
        if (!reg(0x3a, 0x55) || !reg(0x36, 0x60) || !cmd(0x21) || !cmd(0x13) || !cmd(0x29))
            return false;
        wait(30);
        i2c_master_bus_config_t b{};
        b.i2c_port = I2C_NUM_0;
        b.clk_source = I2C_CLK_SRC_DEFAULT;
        b.sda_io_num = pin(18);
        b.scl_io_num = pin(8);
        b.glitch_ignore_cnt = 7;
        b.flags.enable_internal_pullup = true;
        i2c_device_config_t k{};
        k.dev_addr_length = I2C_ADDR_BIT_LEN_7;
        k.device_address = 0x55;
        k.scl_speed_hz = 100000;
        keyboard_ok_ = i2c_new_master_bus(&b, &bus_) == ESP_OK &&
                       i2c_master_bus_add_device(bus_, &k, &keys_) == ESP_OK;
        trackball_ok_ = start_trackball();
        started_us_ = esp_timer_get_time();
        touch_ok_ = keyboard_ok_ && probe_touch();
        if (!touch_ok_) {
            touch_until_ = started_us_ + 20000000;
            touch_next_ = started_us_ + 2000000;
        }
        if (app_) {
            app_->set_extra("Notes (RAM only)");
            app_->show();
        }
        if (!render(true) || gpio_set_level(pin(42), 1) != ESP_OK) return false;
        lit_ = true;
        started_ = true;
        last_input_ = esp_timer_get_time();
        return true;
    }
    // LoRa radio owner (idf_sx1262.hpp): same task, after start().
    bool radio_ready() noexcept override { return started_ && radio_; }
    spi_device_handle_t radio_spi() noexcept override { return radio_; }
    bool radio_power(bool) noexcept override {
        return true;
    }  // powered with the peripherals (GPIO 10)
    bool step() {
        const bool pressed = gpio_get_level(pin(0)) == 0;
        bool changed = false, click = false;
        if (pressed == down_)
            stable_ = 0;
        else if (++stable_ >= 2) {
            down_ = pressed;
            stable_ = 0;
            click = pressed;
        }
        std::uint8_t key{};
        const bool ok = keys_ && i2c_master_receive(keys_, &key, 1, 20) == ESP_OK;
        if (ok != keyboard_ok_) {
            keyboard_ok_ = ok;
            changed = true;
        }
        const auto now = esp_timer_get_time();
        if (now < last_input_) return false;
        const auto now_ms = static_cast<std::uint64_t>(now) / 1000;
        if (settings_port_) keeper_.service(settings_, *settings_port_, now_ms);
        light_keys(now);
        const auto dir = trackball_ok_ ? roll(now) : std::nullopt;
        look_for_touch(now);
        contacts::Touch finger{};
        const bool report = touch_ok_ && read_touch(finger);
        const auto gesture =
            gestures_.feed(report ? std::optional<contacts::Touch>{finger} : std::nullopt, now_ms);
        const bool touched = report && finger.pressed;
        // Bluetooth runs every loop, screen on or off. A new message lights
        // the screen; any change on the visible app screen repaints it.
        bool message = false;
        if (app_) {
            app_->set_key_light(settings_.value().keyboard_light ? contacts::App::KeyLight::on
                                                                 : contacts::App::KeyLight::off);
            app_->service(now_ms);
            if (app_->attention() != attention_) {
                attention_ = app_->attention();
                message = true;
            }
            if (app_screen()) changed = true;
        }
        pager_app::service_sounds(player_, motor_, settings_, app_, now_ms);
        if (storage_.poll(now_ms)) changed = true;
        if (storage_.boundary()) draining_ = true;
        if (draining_) {
            if (!pressed && !down_ && ok && !key) draining_ = false;
            return !lit_ || !changed || render();
        }
        if (click || (ok && key) || dir || message || touched ||
            gesture.kind != contacts::Gestures::Kind::none) {
            last_input_ = now;
            if (!lit_) {
                if (!render() || gpio_set_level(pin(42), 1) != ESP_OK) return false;
                lit_ = true;
                gestures_.cancel();
                return true;  // the waking input is not acted on
            }
        } else if (!lit_)
            return true;
        else if (!pressed && now - last_input_ >= 60000000) {
            if (gpio_set_level(pin(42), 0) != ESP_OK) return false;
            storage_.book.cancel_setup();
            lit_ = false;
            return true;
        }
        if (app_screen()) {
            app_input(click, ok, key, dir, now_ms);
            if (app_screen()) app_touch(gesture, now_ms);
            return render();
        }
        if (app_ && dir == contacts::Key::back && !storage_.book.visible()) {
            app_->show();
            return render();
        }
        if (storage_.book.visible()) {
            if (click || (ok && key)) {
                portable::Profile local{};
                if (storage_.book.menu()) {
                    local.note = note_;
                    local.draft = draft_;
                    local.reading = reading_;
                }
                storage_.book.input(ok ? key : 0, click, static_cast<std::uint64_t>(now) / 1000,
                                    &local);
                changed = true;
            }
            return !changed || render();
        }
        if (click) {
            reading_ = !reading_;
            changed = true;
        }
        if (ok && key) {
            if (key == 13 || key == 10) {
                if (!reading_ && used_) {
                    note_ = draft_;
                    saved_ = true;
                    draft_ = {};
                    used_ = 0;
                }
                reading_ = true;
            } else if (key == 8 || key == 127) {
                reading_ = false;
                if (used_) draft_[--used_] = 0;
            } else if (key >= 32 && key <= 126 && used_ < 320) {
                reading_ = false;
                draft_[used_++] = static_cast<char>(key);
            }
            changed = true;
        }
        return !changed || render();
    }
    const auto& screen() const { return rows_; }
};
}  // namespace meshable::deck
