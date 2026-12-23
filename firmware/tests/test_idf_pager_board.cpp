#include "../native-idf/main/idf_stock_pager.hpp"
#include <cstdlib>
#include <string_view>
#include <iostream>
#include "check.hpp"
using namespace meshable;
using namespace native_pager;
struct Commissioning final : BoardCommissioning {
    std::uint64_t epoch = 1;
    bool qualified = true, release = true;
    unsigned faults{};
    std::optional<std::uint64_t> prepared_epoch() noexcept override {
        return qualified ? std::optional<std::uint64_t>{epoch} : std::nullopt;
    }
    bool charge_inhibited(std::uint64_t e) noexcept override { return qualified && e == epoch; }
    void bus_fault() noexcept override { ++faults; }
    bool keys_released(std::uint64_t e) noexcept override {
        return release && qualified && e == epoch;
    }
    bool encoder_forward() const noexcept override { return true; }
};
static std::int64_t us = 1000;
static bool entry_test{}, entry_saw_light{}, entry_reapplied{};
static unsigned commands{}, pixel_writes{}, spi_fault_at{};
// Stock entry scenario: once the display is lit, simulate a charger power-on
// reset (must be re-applied, not fatal), then a display transfer fault
// (structural, fatal) so app_main returns.
extern "C" std::int64_t esp_timer_get_time() {
    auto& p = sdk_i2c_alloc_stub::bus.devices[0];
    if (entry_test && sdk_gpio_stub::levels[42] == 1 && sdk_gpio_stub::calls > 10 &&
        !entry_saw_light) {
        entry_saw_light = true;
        p.power_words[3] = 0x1a;
        p.power_words[4] = 32;
        p.power_words[6] = 0x72;
        p.power_words[7] = 0x9d;
        us += 260000;
    }
    if (entry_test && entry_saw_light && !entry_reapplied && p.writes == 8 &&
        p.power_words[4] == 10) {
        // Change what the screen shows so the next pixel transfer happens,
        // and make that transfer fail: a structural display fault.
        entry_reapplied = true;
        spi_fault_at = commands + 1;
        sdk_i2c_alloc_stub::bus.devices[1].gauge.words[pager_gauge::soc] = 40;
    }
    return us += 10;
}
#ifdef MESHABLE_NATIVE_STOCK_PAGER
extern "C" void app_main();
static unsigned entry_logs{};
static bool identified{};
void stub_log(const char*, const char*, const char* msg) {
    if (!entry_logs)
        identified = std::string_view(msg) == "MESHABLE_PAGER_RUNTIME_LR1121_EXPERIMENTAL_V1";
    ++entry_logs;
}
#endif
struct Clock final : pager_bus::SpiClock {
    std::optional<std::uint64_t> micros() noexcept override { return us += 100; }
};
static bool stock{}, held_key{}, pmic_first{};
static esp_err_t spi_send(spi_device_handle_t h, spi_transaction_t* t) {
    if (h != &sdk_spi_device_stub::panel || !t->length || !t->tx_buffer)
        return ESP_ERR_INVALID_STATE;
    if (++commands == spi_fault_at) return ESP_ERR_TIMEOUT;
    if (t->length > 128) ++pixel_writes;
    return ESP_OK;
}
static void init_peripheral(FakeI2cDevice& d, std::uint16_t address) {
    if (address == 0x6b) {
        // BQ25896 power-on defaults: charging on at 2048 mA, 4208 mV, 40 s watchdog.
        d.power_registers = true;
        d.power_words[0x14] = 2;
        d.power_words[3] = 0x1a;
        d.power_words[4] = 32;
        d.stock_charger = stock;
        d.power_words[6] = 0x5e;
        d.power_words[7] = 0x9d;
    } else if (address == 0x55) {
        d.power_registers = true;
        // Charging policy applied and read back before any other device or GPIO.
        if (stock) {
            auto& pmic = sdk_i2c_alloc_stub::bus.devices[0];
            pmic_first = pmic.writes == 4 && pmic.power_words[3] == 0x1a &&
                         pmic.power_words[4] == 10 && pmic.power_words[6] == 0x5e &&
                         pmic.power_words[7] == 0x8d && sdk_gpio_stub::calls == 0;
        }
        using namespace pager_gauge;
        auto& w = stock ? (d.gauge_model = true, d.gauge.words) : d.power_words;
        w[battery_status] = 8;
        w[operation_status] = 0x20;
        w[voltage] = 3800;
        w[current] = 0;
        w[temperature] = 2982;
        w[remaining] = 750;
        w[full] = 1500;
        w[soc] = 50;
        w[time_empty] = 100;
        w[time_full] = 0xffff;
        if (stock) d.gauge.sync();
    } else {
        d.board_registers = true;
        if (address == 0x20) {
            d.registers[2] = d.registers[3] = d.registers[6] = d.registers[7] = 0xff;
        }
        if (address == 0x34) {
            d.keyboard = true;
            d.registers[0x14] = held_key ? 0x0e : 0x0f;
        }
    }
}
static void reset() {
    sdk_i2c_alloc_stub::reset();
    sdk_i2c_alloc_stub::on_add = init_peripheral;
    sdk_gpio_stub::levels.fill(1);
    sdk_gpio_stub::calls = sdk_gpio_stub::fail_at = 0;
    sdk_bus_stub::starts = 0;
    sdk_bus_stub::start_result = ESP_OK;
    sdk_spi_device_stub::adds = 0;
    sdk_spi_device_stub::result = ESP_OK;
    sdk_spi_stub::polling_hook = spi_send;
    commands = pixel_writes = spi_fault_at = 0;
    stock = held_key = pmic_first = false;
    entry_saw_light = entry_reapplied = false;
}
int main() {
#ifdef MESHABLE_NATIVE_STOCK_PAGER
    reset();
    stock = true;
    entry_test = true;
    app_main();
    CHECK(identified && entry_saw_light && entry_reapplied && pmic_first && pixel_writes > 0 &&
          sdk_gpio_stub::levels[42] == 0 && entry_logs == 5);  // v0.1.235: + the crypto worker line
    CHECK(sdk_i2c_alloc_stub::bus.devices[1].gauge.design == 1500);
    std::cout << "Actual stock app_main: charging policy, gauge capacity, display; PMIC reset "
                 "re-applied; display fault stops\n";
#else
    {
        reset();
        Commissioning c;
        c.qualified = false;
        IdfPagerBoard b(c);
        CHECK(!b.open() && sdk_gpio_stub::calls == 0 && sdk_i2c_alloc_stub::calls == 0 &&
              commands == 0);
    }
    {
        reset();
        Commissioning c;
        IdfPagerBoard b(c);
        CHECK(b.open() && b.handles().valid());
        CHECK(sdk_bus_stub::cfg.mosi_io_num == 34 && sdk_bus_stub::cfg.sclk_io_num == 35 &&
              sdk_spi_device_stub::config.spics_io_num == 38);
        CHECK(sdk_gpio_stub::levels[42] == 0 && sdk_gpio_stub::levels[36] == 1 &&
              sdk_gpio_stub::levels[47] == 0);
        auto& exp = sdk_i2c_alloc_stub::bus.devices[3];
        CHECK((exp.registers[2] & 0x3f) == 0x04 && (exp.registers[3] & 0x13) == 1 &&
              (exp.registers[6] & 0x3f) == 0 && (exp.registers[7] & 0x13) == 0);
        auto h = b.handles();
        CHECK(h.keyboard->registers[0x1d] == 15 && h.keyboard->registers[0x1e] == 255 &&
              h.keyboard->registers[0x1f] == 3 && h.keyboard->registers[1] == 0x28);
        CHECK(commands > 20 && pixel_writes == 0);
        Clock clock;
        static std::optional<IdfPagerRuntime> app;
        app.emplace(b, h, pager_window, pager_base_map(), clock, 20000);
        CHECK(app->start());
        for (unsigned i = 0; i < 200; ++i)
            CHECK(app->step() != IdfPagerRuntime::State::fault);
        CHECK(app->visible() && pixel_writes > 0 && sdk_gpio_stub::levels[42] == 1);
        CHECK(std::string_view(app->frame().lines[0].data()).find("RF OFF") !=
              std::string_view::npos);
        c.qualified = false;
        CHECK(app->step() == IdfPagerRuntime::State::fault && sdk_gpio_stub::levels[42] == 0);
        const auto n = commands;
        CHECK(app->step() == IdfPagerRuntime::State::fault && commands == n);
        app.reset();
    }
    {
        reset();
        Commissioning c;
        static std::optional<IdfPagerSession> live;
        live.emplace(c);
        CHECK(live->start() && live->state() == IdfPagerSession::State::running);
        for (unsigned i = 0; i < 200; ++i)
            CHECK(live->step() == IdfPagerSession::State::running);
        CHECK(live->visible() && live->frame() && pixel_writes > 0);
        // GPIO encoder turn and active-low center switch travel through the real
        // event decoder; advance clock deliberately to exercise debounce.
        for (auto phase : {1, 0, 2, 3}) {
            sdk_gpio_stub::levels[40] = (phase >> 1) & 1;
            sdk_gpio_stub::levels[41] = phase & 1;
            us += 3000;
            CHECK(live->step() == IdfPagerSession::State::running);
        }
        sdk_gpio_stub::levels[7] = 0;
        us += 3000;
        CHECK(live->step() == IdfPagerSession::State::running);
        us += 30000;
        CHECK(live->step() == IdfPagerSession::State::running);
        sdk_gpio_stub::levels[7] = 1;
        us += 3000;
        CHECK(live->step() == IdfPagerSession::State::running);
        us += 30000;
        CHECK(live->step() == IdfPagerSession::State::running);
        CHECK(live->retire() && sdk_gpio_stub::levels[42] == 0 && !live->start());
        const auto n = commands;
        CHECK(live->step() == IdfPagerSession::State::retired && commands == n);
        live.reset();
    }
    for (unsigned n = 1; n <= 5; ++n) {
        reset();
        Commissioning c;
        IdfPagerBoard b(c);
        sdk_i2c_alloc_stub::fail_at = n;
        CHECK(!b.open() && !b.handles().valid() && commands == 0 && sdk_gpio_stub::calls == 0);
    }
    {
        reset();
        Commissioning c;
        IdfPagerBoard b(c);
        spi_fault_at = 3;
        CHECK(!b.open() && !b.handles().valid() && commands == 3 &&
              sdk_gpio_stub::levels[42] == 0 && !b.open());
    }
    {
        reset();
        stock = true;
        StockPagerCommissioning c;
        static std::optional<IdfPagerSession> sess;
        sess.emplace(c);
        CHECK(sess->start() && pmic_first && !c.charge_inhibited(1) && c.software_power_ready(1));
        auto& p = sdk_i2c_alloc_stub::bus.devices[0];
        auto& k = sdk_i2c_alloc_stub::bus.devices[2];
        CHECK(k.registers[0x24] == 0 && k.registers[0x25] == 0 && k.registers[0x29] == 0 &&
              k.registers[0x1d] == 15);
        for (unsigned i = 0; i < 240; ++i) {
            us += 1000;
            CHECK(sess->step() == IdfPagerSession::State::running);
        }
        CHECK(sess->visible() && pixel_writes > 0 && p.writes == 4 &&
              sdk_gpio_stub::levels[42] == 1);
        CHECK(c.gauge_result() == pager_gauge::CapacityResult::configured &&
              sdk_i2c_alloc_stub::bus.devices[1].gauge.design == 1500);
        CHECK(std::string_view(sess->frame()->lines[0].data()) ==
              "Meshable | SAVER OFF | RF OFF | NO SD | ON BATTERY");
        CHECK(std::string_view(sess->frame()->lines[1].data()).find("Battery 50%") == 0);
        // Charger power-on reset: policy re-applied, UI keeps running.
        p.power_words[3] = 0x1a;
        p.power_words[4] = 32;
        p.power_words[7] = 0x9d;
        for (unsigned i = 0; i < 30; ++i) {
            us += 10000;
            CHECK(sess->step() == IdfPagerSession::State::running);
        }
        CHECK(sdk_gpio_stub::levels[42] == 1);
        CHECK(p.writes == 8 && p.power_words[4] == 10 && p.power_words[7] == 0x8d &&
              c.reapplications() == 1);
        // USB plugged in and charging: shown in the header and status row.
        p.power_words[0x0b] = 0x54;
        for (unsigned i = 0; i < 1200; ++i) {
            us += 1000;
            CHECK(sess->step() == IdfPagerSession::State::running);
        }
        CHECK(std::string_view(sess->frame()->lines[0].data()) ==
              "Meshable | SAVER OFF | RF OFF | NO SD | CHARGING");
        CHECK(std::string_view(sess->frame()->lines[1].data()).find("Battery 50% CHG") == 0);
        // Gauge sample faults are shown, not fatal.
        sdk_i2c_alloc_stub::bus.devices[1].gauge.words[pager_gauge::battery_status] = 0;
        for (unsigned i = 0; i < 1200; ++i) {
            us += 1000;
            CHECK(sess->step() == IdfPagerSession::State::running);
        }
        CHECK(std::string_view(sess->frame()->lines[1].data()).find("Battery unknown CHG") == 0);
        // Repeated charger transport failure: warning shown, still running.
        p.fail_at = p.calls + 1;
        for (unsigned i = 0; i < 4; ++i) {
            for (unsigned k = 0; k < 26; ++k) {
                us += 10000;
                CHECK(sess->step() == IdfPagerSession::State::running);
                p.fail_at = p.calls + 1;
            }
        }
        p.fail_at = 0;
        CHECK(c.health() == StockPagerCommissioning::Health::degraded);
        CHECK(std::string_view(sess->frame()->lines[0].data()) ==
              "Meshable | SAVER OFF | RF OFF | NO SD | CHARGER CHECK FAILED");
        // A main-loop stall longer than the 100 ms wheel continuity window (for
        // example a slow SD write) re-anchors the wheel instead of stopping.
        for (unsigned g = 0; g < IdfPagerRuntime::wheel_recovery_limit; ++g) {
            us += 300000;
            CHECK(sess->step() == IdfPagerSession::State::running);
            for (unsigned i = 0; i < 5; ++i) {
                us += 10000;
                CHECK(sess->step() == IdfPagerSession::State::running);
            }
        }
        // Repeated stalls within a minute indicate a hardware fault: stop.
        us += 300000;
        CHECK(sess->step() == IdfPagerSession::State::fault &&
              sess->runtime_fault() == IdfPagerRuntime::Fault::input);
        CHECK(sdk_gpio_stub::levels[42] == 0);
        sess.reset();
    }
    {
        reset();
        stock = true;
        held_key = true;
        StockPagerCommissioning c;
        IdfPagerBoard b(c);
        CHECK(!b.open() && pmic_first && !b.handles().valid() && commands == 0 &&
              sdk_gpio_stub::levels[42] == 0);
    }
    std::cout << "Prepared board graph: GPIO, I2C rails and keyboard, SPI panel, actual UI, epoch "
                 "fault\n";
#endif
    return meshable_test::summary("idf_pager_board");
}
