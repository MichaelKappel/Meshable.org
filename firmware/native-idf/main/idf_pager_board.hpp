#pragma once
#include "idf_pager_i2c_bus.hpp"
#include "idf_pager_runtime.hpp"
#include "pager_panel_startup.hpp"
#include "power/ship.hpp"
#include "idf_key_light.hpp"
#include "idf_radio_board.hpp"
#include "idf_speaker.hpp"
#include "idf_st25r3916.hpp"
#include "idf_time.hpp"
#include "driver/gpio.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <optional>

namespace meshable::native_pager {
// Fixture commissioning requires independent electrical inhibition. Stock
// commissioning instead owns a checked software power policy and exact
// LR1121 pinout; it must not claim independent inhibition through reset.
class BoardCommissioning : public I2cAuthority {
public:
    virtual bool keys_released(std::uint64_t epoch) noexcept = 0;
    virtual bool encoder_forward() const noexcept = 0;
    virtual bool software_power_ready(std::uint64_t) noexcept { return false; }
    virtual bool service_software_power(std::uint64_t) noexcept { return true; }
    virtual bool verify_software_power_now(std::uint64_t e) noexcept {
        return service_software_power(e);
    }
    virtual bool stock_board() const noexcept { return false; }
    // Short on-screen warning when the power policy needs attention, else null.
    virtual const char* power_policy_note(std::uint64_t) noexcept { return nullptr; }
    // The battery away from the board, by the user's own command (v0.1.267).
    virtual pager_power::Cut cut_power() noexcept { return pager_power::Cut::no_answer; }
};

// Sole board owner for the offline Pager UI. GPIO, SPI and I2C are allocated
// here; no other task may use them. Power admission is checked throughout
// the session. Fault paths stop new traffic and turn the light off.
class IdfPagerBoard final : public BoardOwner,
                            private PanelStartupOwner,
                            public native_radio::RadioBoard,
                            public native_nfc::NfcBoard,
                            public native_clock::ChipBus,
                            public native_clock::GpsPower,
                            private native_sound::SoundBoard,
                            private sound::Motor {
public:
    explicit IdfPagerBoard(BoardCommissioning& authority) noexcept
        : authority_(authority), bus_(authority) {}
    IdfPagerBoard(const IdfPagerBoard&) = delete;
    IdfPagerBoard& operator=(const IdfPagerBoard&) = delete;
    bool open() noexcept {
        if (used_) return false;
        used_ = true;
        auto e = authority_.prepared_epoch();
        if (!e || !*e || !authority_.bus_permitted(*e)) return false;
        epoch_ = *e;
        opening_ = true;
        // PMIC is the FIRST actual peripheral transaction. No GPIO, gauge,
        // expander or panel operation before accepted charge policy.
        if (!bus_.open() || !power_ready()) return fail();
        i2c_ = bus_.handles();
        if (!i2c_.complete()) return fail();
        // All other SPI targets deselected before configuring the bus. Keep
        // the display and keyboard lights dark and DC low during initialization.
        if (!output(pager_board::display_bl, 0)) return fail();
        light_gpio_ = true;
        if (!output(pager_board::keyboard_bl, 0) || !output(pager_board::display_dc, 0))
            return fail();
        for (int pin : {pager_board::sd_cs, pager_board::radio_cs, pager_board::display_cs,
                        pager_board::nfc_cs})
            if (!output(pin, 1)) return fail();
        if (!output(pager_board::radio_reset, 0) || !prepare_encoder()) return fail();
        if (!prepare_rails() || !prepare_keyboard()) return fail();
        spi_bus_config_t cfg{};
        cfg.mosi_io_num = pager_board::spi_mosi;
        cfg.miso_io_num = pager_board::spi_miso;
        cfg.sclk_io_num = pager_board::spi_sck;
        cfg.quadwp_io_num = cfg.quadhd_io_num = cfg.data4_io_num = cfg.data5_io_num =
            cfg.data6_io_num = cfg.data7_io_num = -1;
        cfg.max_transfer_sz = pager_display::strip_rows * pager_app::Frame::width * 2;
        if (!current() || spi_bus_initialize(SPI2_HOST, &cfg, SPI_DMA_CH_AUTO) != ESP_OK ||
            !current())
            return fail();
        if (authority_.stock_board()) {
            // Selected Pager variant P1.4 SD power and P1.3 pull enable.
            constexpr auto sd = static_cast<std::uint8_t>(pager_board::sd_power.mask() |
                                                          pager_board::sd_pull.mask());
            if (!masked(i2c_.expander, 3, sd, sd) || !masked(i2c_.expander, 7, sd, 0) ||
                !delay_ms(40))
                return fail();
            if (!storage_.start(pager_board::sd_cs) && !output(pager_board::sd_cs, 1))
                return fail();
            if (!authority_.service_software_power(epoch_)) return fail();
        }
        spi_device_interface_config_t panel_cfg{};
        panel_cfg.clock_speed_hz = native_display::panel_write_hz;
        panel_cfg.mode = 0;
        panel_cfg.spics_io_num = pager_board::display_cs;
        panel_cfg.queue_size = 1;
        if (spi_bus_add_device(SPI2_HOST, &panel_cfg, &panel_) != ESP_OK || !panel_ || !current())
            return fail();
        if (!panel_boot_.initialize(*this, panel_) || !current() ||
            !authority_.service_software_power(epoch_))
            return fail();
        if (authority_.stock_board()) {
            // LR1121 (8 MHz, mode 0) and ST25R3916 (4 MHz, mode 1) share SPI2.
            // Both stay unpowered until the contacts app asks for them.
            spi_device_interface_config_t radio_cfg{};
            radio_cfg.clock_speed_hz = 8 * 1000 * 1000;
            radio_cfg.mode = 0;
            radio_cfg.spics_io_num = pager_board::radio_cs;
            radio_cfg.queue_size = 1;
            spi_device_interface_config_t nfc_cfg{};
            nfc_cfg.clock_speed_hz = 4 * 1000 * 1000;
            nfc_cfg.mode = 1;
            nfc_cfg.spics_io_num = pager_board::nfc_cs;
            nfc_cfg.queue_size = 1;
            if (spi_bus_add_device(SPI2_HOST, &radio_cfg, &radio_spi_) != ESP_OK)
                radio_spi_ = nullptr;
            if (spi_bus_add_device(SPI2_HOST, &nfc_cfg, &nfc_spi_) != ESP_OK) nfc_spi_ = nullptr;
        }
        opening_ = false;
        ready_ = true;
        return true;
    }
    // Radio and NFC owners (see idf_lr1121.hpp, idf_st25r3916.hpp).
    bool radio_ready() noexcept override { return radio_spi_ && runtime_epoch().has_value(); }
    bool radio_power(bool on) noexcept override {
        return runtime_epoch().has_value() && masked(i2c_.expander, 2, 0x08, on ? 0x08 : 0);
    }
    bool gps_power(bool on) noexcept override {
        constexpr auto bit = pager_board::gnss.mask();
        return runtime_epoch().has_value() && masked(i2c_.expander, 2, bit, on ? bit : 0);
    }
    spi_device_handle_t radio_spi() noexcept override { return radio_spi_; }
    bool nfc_ready() noexcept override { return nfc_spi_ && runtime_epoch().has_value(); }
    bool nfc_power(bool on) noexcept override {
        return runtime_epoch().has_value() && masked(i2c_.expander, 2, 0x20, on ? 0x20 : 0);
    }
    spi_device_handle_t nfc_spi() noexcept override { return nfc_spi_; }
    Handles handles() noexcept {
        return runtime_epoch() ? Handles{i2c_.charger, i2c_.gauge, i2c_.keyboard, panel_}
                               : Handles{};
    }
    std::optional<std::uint64_t> runtime_epoch() noexcept override {
        if (!ready_ || !current()) return {};
        return epoch_;
    }
    std::optional<std::uint64_t> continuity_epoch(i2c_master_dev_handle_t h) noexcept override {
        return runtime_epoch() ? bus_.continuity_epoch(h) : std::nullopt;
    }
    std::optional<std::uint64_t> continuity_epoch(spi_device_handle_t h) noexcept override {
        return h && h == panel_ ? runtime_epoch() : std::nullopt;
    }
    bool externally_inhibited(i2c_master_dev_handle_t h, std::uint64_t e) noexcept override {
        return runtime_epoch() == e && bus_.externally_inhibited(h, e);
    }
    bool keys_released() noexcept override {
        return runtime_epoch().has_value() && authority_.keys_released(epoch_) &&
               (!authority_.stock_board() ||
                (keyboard_released_ && gpio_get_level(pin(pager_board::encoder_push)) == 1));
    }
    bool software_power_ready() noexcept override {
        return ready_ && current() && authority_.software_power_ready(epoch_);
    }
    bool service_power() noexcept override {
        return current() && authority_.service_software_power(epoch_) && current();
    }
    bool verify_power_now() noexcept override {
        return current() && authority_.verify_software_power_now(epoch_) && current();
    }
    const char* power_note() noexcept override {
        return current() ? authority_.power_policy_note(epoch_) : "CHARGER ?";
    }
    portable::Service* notebook() noexcept override {
        return (storage_.started() || storage_.unavailable()) ? &storage_ : nullptr;
    }
    // Off works at any time; on only while the board is in order.
    // The keyboard's chip once more from its reset, as at the start: after a dip
    // of the supply it knows nothing of its matrix. Takes 170 ms.
    bool revive_keys() noexcept override {
        const auto h = i2c_.expander;
        return runtime_epoch().has_value() && masked(h, 3, key_power, key_power) &&
               masked(h, 7, key_power, 0) && masked(h, 2, key_reset, 0) &&
               masked(h, 6, key_reset, 0) && delay_ms(5) && masked(h, 2, key_reset, key_reset) &&
               delay_ms(120) && prepare_keyboard();
    }
    bool keyboard_light(bool on) noexcept override {
        return (!on || runtime_epoch().has_value()) && key_light_.set(on);
    }
    // Its failures are the speaker's own; they never stop the board.
    sound::Speaker* speaker() noexcept override { return i2c_.codec ? &speaker_ : nullptr; }
    sound::Motor* motor() noexcept override { return i2c_.motor ? this : nullptr; }
    // The clock chip; not answering is its own trouble, never the board's.
    bool clock_read(std::uint8_t first, std::uint8_t* out, std::size_t size) noexcept override {
        return i2c_.clock && runtime_epoch() && bus_.continuity_epoch(i2c_.clock) == epoch_ &&
               i2c_master_transmit_receive(i2c_.clock, &first, 1, out, size, 20) == ESP_OK &&
               current();
    }
    bool clock_write(std::uint8_t first, const std::uint8_t* data,
                     std::size_t size) noexcept override {
        std::uint8_t out[1 + clocks::pcf85063::register_count]{first};
        if (size >= sizeof out) return false;
        std::memcpy(out + 1, data, size);
        return i2c_.clock && runtime_epoch() && bus_.continuity_epoch(i2c_.clock) == epoch_ &&
               i2c_master_transmit(i2c_.clock, out, size + 1, 20) == ESP_OK && current();
    }
    pager_app::SettingsPort* settings_port() noexcept override { return settings_; }
    void attach_settings(pager_app::SettingsPort* port) noexcept { settings_ = port; }
    contacts::App* bluetooth() noexcept override { return bluetooth_; }
    // The Bluetooth contacts app is owned by the entry point (static storage).
    void attach_bluetooth(contacts::App* app) noexcept { bluetooth_ = app; }
    // v0.1.236: identities on the SD card; before start().
    auto& card_service() noexcept { return storage_; }
    bool has_encoder() const noexcept override { return true; }
    bool encoder_forward() const noexcept override { return authority_.encoder_forward(); }
    std::optional<EncoderSample> encoder_sample() noexcept override {
        if (!runtime_epoch()) return {};
        const int a = gpio_get_level(pin(pager_board::encoder_a)),
                  b = gpio_get_level(pin(pager_board::encoder_b)),
                  pressed = gpio_get_level(pin(pager_board::encoder_push));
        if ((a != 0 && a != 1) || (b != 0 && b != 1) || (pressed != 0 && pressed != 1) ||
            !current())
            return {};
        return EncoderSample{static_cast<std::uint8_t>((a << 1) | b), pressed == 0};
    }
    bool data_mode(bool data) noexcept override {
        return current() && gpio_set_level(pin(pager_board::display_dc), data) == ESP_OK &&
               current();
    }
    // Full/off backlight is the vendor's ESP-IDF board-manager mode. For
    // intermediate levels the pulse driver advances one step on each edge.
    bool light_visible(bool on) noexcept override {
        if (!light_gpio_) return false;
        if (!on) {
            lit_ = false;
            return gpio_set_level(pin(pager_board::display_bl), 0) == ESP_OK;
        }
        if (!runtime_epoch()) return false;
        if (lit_) return true;
        // Guarantee a clean off period, then enable and count down from max.
        if (gpio_set_level(pin(pager_board::display_bl), 0) != ESP_OK || !delay_ms(3) ||
            gpio_set_level(pin(pager_board::display_bl), 1) != ESP_OK)
            return fail();
        esp_rom_delay_us(100);
        for (unsigned i = target_level_; i < 16; ++i) {
            const auto before = esp_timer_get_time();
            if (before < 0 || !current() ||
                gpio_set_level(pin(pager_board::display_bl), 0) != ESP_OK)
                return fail();
            esp_rom_delay_us(2);
            if (gpio_set_level(pin(pager_board::display_bl), 1) != ESP_OK) return fail();
            const auto after = esp_timer_get_time();
            if (after < before || after - before > 450) return fail();
            esp_rom_delay_us(2);
        }
        if (!current()) return fail();
        lit_ = true;
        return true;
    }
    bool light_level(unsigned percent) noexcept override {
        if (!runtime_epoch() || percent < 25 || percent > 100) return false;
        const unsigned next = (percent * 16 + 50) / 100;
        if (target_level_ == next) return true;
        target_level_ = next;
        if (!lit_) return true;
        return light_visible(false) && light_visible(true);
    }
    void latch_recovery() noexcept override { (void)fail(); }
    // BOOT, the middle button on the bottom edge. The chip reads it at a reset
    // only; afterwards it is a button like any other.
    bool side_button() noexcept override { return gpio_get_level(pin(pager_board::boot)) == 0; }
    // After the session has ended: the supply goes away here. When it does not,
    // because the cable feeds the board, this returns with everything dark that
    // can be: the panel asleep, the card, the radios and the keyboard unpowered.
    pager_power::Cut shut_down() noexcept {
        const auto cut = authority_.cut_power();
        for (const std::uint8_t command : {0x28, 0x10}) {  // ST7796: display off, sleep
            spi_transaction_t t{};
            t.tx_buffer = &command;
            t.length = 8;
            if (data_mode(false)) (void)spi_device_polling_transmit(panel_, &t);
        }
        (void)masked(i2c_.expander, 2, rails0, 0);
        (void)masked(i2c_.expander, 3, rails1, 0);
        return cut;
    }

private:
    static gpio_num_t pin(int value) noexcept { return static_cast<gpio_num_t>(value); }
    bool power_ready() noexcept {
        return authority_.charge_inhibited(epoch_) || authority_.software_power_ready(epoch_);
    }
    bool current() noexcept {
        return !fault_ && (opening_ || ready_) && authority_.prepared_epoch() == epoch_ &&
               power_ready();
    }
    bool output(int n, int level) noexcept {
        gpio_config_t cfg{};
        cfg.pin_bit_mask = std::uint64_t{1} << n;
        cfg.mode = GPIO_MODE_OUTPUT;
        return current() && gpio_set_level(pin(n), level) == ESP_OK &&
               gpio_config(&cfg) == ESP_OK && current();
    }
    bool read(i2c_master_dev_handle_t h, std::uint8_t reg, std::uint8_t& result) noexcept {
        return current() && bus_.continuity_epoch(h) == epoch_ &&
               i2c_master_transmit_receive(h, &reg, 1, &result, 1, 20) == ESP_OK && current();
    }
    bool write_checked(i2c_master_dev_handle_t h, std::uint8_t reg, std::uint8_t value) noexcept {
        std::uint8_t data[]{reg, value}, observed{};
        return current() && bus_.continuity_epoch(h) == epoch_ &&
               i2c_master_transmit(h, data, 2, 20) == ESP_OK && current() &&
               read(h, reg, observed) && observed == value;
    }
    bool masked(i2c_master_dev_handle_t h, std::uint8_t reg, std::uint8_t bits,
                std::uint8_t value) noexcept {
        std::uint8_t old{};
        return read(h, reg, old) &&
               write_checked(h, reg, static_cast<std::uint8_t>((old & ~bits) | (value & bits)));
    }
    // What the speaker needs (idf_speaker.hpp). The chip changes some of its
    // registers itself, so writes are not read back.
    bool sound_ready() noexcept override { return runtime_epoch().has_value(); }
    bool codec_read(std::uint8_t reg, std::uint8_t& value) noexcept override {
        return read(i2c_.codec, reg, value);
    }
    bool codec_write(std::uint8_t reg, std::uint8_t value) noexcept override {
        return write(i2c_.codec, reg, value);
    }
    bool amplifier(bool on) noexcept override {
        constexpr auto bit = pager_board::amp.mask();
        return masked(i2c_.expander, 2, bit, on ? bit : 0);
    }
    bool motor_power(bool on) noexcept override {
        constexpr auto bit = pager_board::haptics.mask();
        return masked(i2c_.expander, 2, bit, on ? bit : 0);
    }
    bool motor_read(std::uint8_t reg, std::uint8_t& value) noexcept override {
        return read(i2c_.motor, reg, value);
    }
    bool motor_write(std::uint8_t reg, std::uint8_t value) noexcept override {
        return write(i2c_.motor, reg, value);
    }
    bool write(i2c_master_dev_handle_t h, std::uint8_t reg, std::uint8_t value) noexcept {
        const std::uint8_t data[]{reg, value};
        return current() && bus_.continuity_epoch(h) == epoch_ &&
               i2c_master_transmit(h, data, 2, 20) == ESP_OK && current();
    }
    bool prepare_encoder() noexcept {
        gpio_config_t cfg{};
        for (int n : {pager_board::encoder_a, pager_board::encoder_b, pager_board::encoder_push,
                      pager_board::boot})
            cfg.pin_bit_mask |= std::uint64_t{1} << n;
        cfg.mode = GPIO_MODE_INPUT;
        cfg.pull_up_en = GPIO_PULLUP_ENABLE;
        return current() && gpio_config(&cfg) == ESP_OK && current();
    }
    static constexpr std::uint8_t key_reset = 0x04, key_power = 0x01,  // of the expander
        rails0 = 0x3f, rails1 = 0x13;
    bool prepare_rails() noexcept {
        // XL9555 output latches precede direction changes. Exact port/bit map
        // from the pinned variant. Haptic, audio, RF, GNSS, NFC and initially SD rails
        // remain off; keyboard is enabled with its reset asserted.
        auto h = i2c_.expander;
        return masked(h, 2, rails0, 0) && masked(h, 3, rails1, 0) && masked(h, 6, rails0, 0) &&
               masked(h, 7, rails1, 0) && masked(h, 3, rails1, key_power) && delay_ms(20) &&
               masked(h, 2, key_reset, key_reset) && delay_ms(120);
    }
    bool prepare_keyboard() noexcept {
        // TCA8418 4x10 scan matrix. No event FIFO drain or silent loss:
        // physical all-released proof remains external; existing poller
        // checks event count/status before delivering any input.
        auto h = i2c_.keyboard;
        if (authority_.stock_board()) {
            // Known reset, all ten columns low and the four row inputs pulled
            // up. No opposing driven levels on the matrix. Disable debounce
            // only for this pre-scan, then restore before keypad mode.
            if (!write_checked(h, 0x1d, 0) || !write_checked(h, 0x1e, 0) ||
                !write_checked(h, 0x1f, 0) || !write_checked(h, 0x23, 0) ||
                !write_checked(h, 0x2c, 0) || !write_checked(h, 0x29, 0x0f) ||
                !write_checked(h, 0x18, 0) || !write_checked(h, 0x19, 0) ||
                !write_checked(h, 0x24, 0xff) || !write_checked(h, 0x25, 3) || !delay_ms(20))
                return false;
            std::uint8_t a{}, b{};
            if (!read(h, 0x14, a) || !read(h, 0x14, b)) return false;
            keyboard_released_ = ((a & b & 0x0f) == 0x0f);
            // Restore column input directions even on a held-key observation.
            if (!write_checked(h, 0x24, 0) || !write_checked(h, 0x25, 0) ||
                !write_checked(h, 0x29, 0) || !keyboard_released_)
                return false;
        }
        return write_checked(h, 0x1d, 0x0f) && write_checked(h, 0x1e, 0xff) &&
               write_checked(h, 0x1f, 0x03) && write_checked(h, 0x01, 0x28);
    }
    std::optional<std::uint64_t> exclusive_epoch(spi_device_handle_t h) noexcept override {
        return opening_ && h && h == panel_ && current() ? std::optional<std::uint64_t>{epoch_}
                                                         : std::nullopt;
    }
    bool hide() noexcept override { return light_visible(false); }
    bool delay_ms(unsigned ms) noexcept override {
        if (!current()) return false;
        // Round up scheduler delay and add a tick so actual wait is not short.
        vTaskDelay(pdMS_TO_TICKS(ms) + 1);
        return current() && authority_.service_software_power(epoch_) && current();
    }
    void latch_fault() noexcept override { (void)fail(); }
    bool fail() noexcept {
        storage_.stop();
        if (!fault_) {
            fault_ = true;
            ready_ = opening_ = false;
            (void)light_visible(false);
            (void)key_light_.set(false);
            authority_.bus_fault();
        }
        return false;
    }
    portable::Service storage_;
    contacts::App* bluetooth_{};
    pager_app::SettingsPort* settings_{};
    native_input::IdfKeyLight key_light_{pager_board::keyboard_bl};
    native_sound::IdfPagerSpeaker speaker_{
        *this,
        {pager_board::i2s_mclk, pager_board::i2s_sck, pager_board::i2s_ws, pager_board::i2s_out}};
    BoardCommissioning& authority_;
    IdfPagerI2cBus bus_;
    I2cHandles i2c_{};
    IdfPagerPanelStartup panel_boot_;
    spi_device_handle_t panel_{}, radio_spi_{}, nfc_spi_{};
    std::uint64_t epoch_{};
    unsigned target_level_{12};
    bool used_{}, opening_{}, ready_{}, fault_{}, light_gpio_{}, lit_{}, keyboard_released_{};
};
}  // namespace meshable::native_pager
