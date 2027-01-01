#include "bootloader_random.h"
#include "esp_random.h"
#include "../native-idf/main/idf_stock_pager.hpp"
#include <cstdlib>
#include <string>
#include <string_view>
#include <iostream>
#include "esp_sleep.h"
#include "esp_system.h"
#include "check.hpp"
using namespace meshable;
using namespace native_pager;
struct Commissioning : BoardCommissioning {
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
#ifndef MESHABLE_NATIVE_STOCK_PAGER
void stub_log(const char*, const char*, const char*) {}
#else
extern "C" void app_main();
static std::string entry_log;
static bool identified{};
void stub_log(const char*, const char* format, const char* msg) {
    if (entry_log.empty())
        identified = std::string_view(msg) == "MESHABLE_PAGER_RUNTIME_LR1121_EXPERIMENTAL_V1";
    entry_log += format;
    entry_log += '|';
    entry_log += msg;
    entry_log += '\n';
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
        if (address == 0x51) {
            d.board_registers = false;
            d.clock_chip = true;
        }
        if (address == 0x34) {
            d.keyboard = true;
            d.registers[0x14] = held_key ? 0x0e : 0x0f;
        }
    }
}
static void reset() {
    sdk_i2s_stub::reset();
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
#ifndef MESHABLE_NATIVE_STOCK_PAGER
// v0.1.246: the speaker on the real board owner. Clocks before the sound chip,
// the amplifier last on and first off, and no other switch touched.
static void speaker() {
    using Step = sound::Speaker::Step;
    auto& expander = sdk_i2c_alloc_stub::bus.devices[3];
    auto& codec = sdk_i2c_alloc_stub::bus.devices[4];
    const auto amplifier = [&] { return (expander.registers[2] & 0x02) != 0; };
    const auto open = [&](sound::Speaker& s) {
        unsigned steps = 1;
        for (auto r = s.open();; r = s.open(), ++steps) {
            CHECK(r != Step::busy || !amplifier());
            CHECK(r != Step::busy || sdk_i2s_stub::enabled);
            CHECK(!amplifier() || codec.registers[0x32] == 0xbf);
            if (r != Step::busy) return std::pair{r, steps};
        }
    };
    const auto close = [&](sound::Speaker& s) {
        auto r = s.close();
        CHECK(!amplifier() || sdk_i2c_stub::before_transfer);  // off first
        while (r == Step::busy)
            r = s.close();
        CHECK(!amplifier());
        return r;
    };
    reset();
    Commissioning c;
    IdfPagerBoard b(c);
    CHECK(!b.speaker() && b.open());
    REQUIRE(b.speaker());
    auto& s = *b.speaker();
    const auto rails = expander.registers[2];
    CHECK(!amplifier() && !sdk_i2s_stub::exists && !codec.writes);  // off until needed
    const auto opened = open(s);
    CHECK(opened.first == Step::done && opened.second <= 8 && amplifier());
    CHECK(expander.registers[2] == (rails | 0x02) && codec.registers[0] == 0x80);
    // The GPS receiver's switch is its own (v0.1.255).
    CHECK(b.gps_power(true) && expander.registers[2] == (rails | 0x12));
    CHECK(b.gps_power(false) && expander.registers[2] == (rails | 0x02));
    {
        using namespace sdk_i2s_stub;
        CHECK(config.gpio_cfg.mclk == 10 && config.gpio_cfg.bclk == 11 &&
              config.gpio_cfg.ws == 18 && config.gpio_cfg.dout == 45 && config.gpio_cfg.din == -1 &&
              config.clk_cfg.sample_rate_hz == 16000 && config.clk_cfg.mclk_multiple == 256 &&
              config.slot_cfg.data_bit_width == 16 && config.slot_cfg.slot_mode == 1 &&
              config.slot_cfg.slot_mask == 3 && config.slot_cfg.ws_width == 16 &&
              config.slot_cfg.bit_shift && config.slot_cfg.left_align);
        CHECK(made.dma_desc_num * made.dma_frame_num == s.buffered() && made.auto_clear_after_cb);
    }
    // The ring takes what fits and says how much that was.
    std::array<std::int16_t, 128> pcm{};
    std::size_t taken = 0;
    for (unsigned i = 0; i < 20; ++i) {
        const auto n = s.write(pcm.data(), pcm.size());
        CHECK(n && (*n == pcm.size() || *n == 0));
        taken += n.value_or(0);
    }
    CHECK(taken == s.buffered());
    sdk_i2s_stub::play(50);
    CHECK(s.write(pcm.data(), pcm.size()) == 50u);
    CHECK(close(s) == Step::done && expander.registers[2] == rails && !sdk_i2s_stub::exists &&
          codec.registers[0x0d] == 0xfc && codec.registers[0x32] == 0);
    CHECK(s.close() == Step::done && !s.write(pcm.data(), 1));
    // Any transfer or call that fails while switching on: everything is off
    // again afterwards, the board goes on, and the next attempt works.
    const auto transfers = [&] { return codec.calls + expander.calls; };
    const auto before = transfers();
    CHECK(open(s).first == Step::done && close(s) == Step::done);
    const auto whole = transfers() - before;
    unsigned made_good = 0;
    for (unsigned n = 1; n <= whole; ++n) {
        codec.fail_at = expander.fail_at = 0;
        // The n-th transfer counted over both chips fails.
        static unsigned left;
        static FakeI2cDevice *one, *two;
        left = n;
        one = &codec;
        two = &expander;
        sdk_i2c_stub::before_transfer = [](FakeI2cDevice* d) {
            if ((d == one || d == two) && left && !--left) d->fail_at = d->calls + 1;
        };
        const auto r = open(s);
        const auto closed = close(s);
        made_good += r.first == Step::done && closed == Step::done;
        CHECK(!sdk_i2s_stub::exists && b.runtime_epoch() && !c.faults);
        sdk_i2c_stub::before_transfer = nullptr;
        CHECK(open(s).first == Step::done && close(s) == Step::done && !amplifier());
        CHECK(expander.registers[2] == rails);
    }
    // Only the amplifier's switch is tried twice: its read, write and check.
    CHECK(made_good == 3);
    for (unsigned n = 1; n <= 3; ++n) {
        sdk_i2s_stub::fail_at = sdk_i2s_stub::calls + n;
        CHECK(open(s).first == Step::failed && !amplifier() && close(s) == Step::done);
        CHECK(open(s).first == Step::done && close(s) == Step::done);
    }
    // Clocks that do not stop are stopped before the next start.
    CHECK(open(s).first == Step::done);
    sdk_i2s_stub::fail_at = sdk_i2s_stub::calls + 1;
    CHECK(close(s) == Step::failed && sdk_i2s_stub::enabled && !amplifier());
    CHECK(open(s).first == Step::done && close(s) == Step::done && !sdk_i2s_stub::exists);
    // The vibration motor: its own switch on the same expander, and its chip.
    {
        auto& chip = sdk_i2c_alloc_stub::bus.devices[5];
        REQUIRE(b.motor());
        sound::Vibration v;
        v.attach(b.motor());
        v.play(sound::Chime::message);
        std::uint64_t now = 0;
        unsigned turning = 0;
        for (; now < 1000; now += 10) {
            v.step(now);
            const bool powered = (expander.registers[2] & 0x01) != 0;
            turning += powered && chip.registers[1] == 5 && chip.registers[2] == 0x7f;
            CHECK((expander.registers[2] & ~0x01) == rails);
        }
        CHECK(turning == 36 && !v.busy() && expander.registers[2] == rails && !v.failures());
    }
    // Without the sound chip or the motor the Pager works, and says so.
    reset();
    sdk_i2c_alloc_stub::fail_at = 6;
    IdfPagerBoard mute(c);
    CHECK(mute.open() && !mute.speaker() && mute.motor() && mute.runtime_epoch());
    reset();
    sdk_i2c_alloc_stub::fail_at = 7;
    IdfPagerBoard still(c);
    CHECK(still.open() && still.speaker() && !still.motor() && still.runtime_epoch());
    // Nor does it play on a board that has stopped.
    c.qualified = false;
    CHECK(s.open() == Step::failed);
}
// v0.1.253: the clock chip on the Pager's bus, whole registers at a time.
// v0.1.267: what is left when the supply cannot go away: the card closed, the
// panel asleep, and nothing that the expander feeds has power.
static void shut_down() {
    reset();
    struct : Commissioning {
        unsigned cuts{};
        pager_power::Cut cut_power() noexcept override {
            ++cuts;
            return pager_power::Cut::cable;
        }
    } c;
    IdfPagerBoard b(c);
    CHECK(b.open() && b.side_button() == false);
    sdk_gpio_stub::levels[0] = 0;
    CHECK(b.side_button() && b.radio_power(true) && b.gps_power(true) && b.nfc_power(true));
    static std::string told;
    told.clear();
    sdk_spi_stub::polling_hook = [](spi_device_handle_t, spi_transaction_t* t) {
        told += static_cast<char>(*static_cast<const std::uint8_t*>(t->tx_buffer));
        return ESP_OK;
    };
    auto& expander = sdk_i2c_alloc_stub::bus.devices[3];
    const auto kept = expander.registers[3] & ~0x13;
    CHECK(b.shut_down() == pager_power::Cut::cable && c.cuts == 1 && told == "\x28\x10");
    CHECK((expander.registers[2] & 0x3f) == 0 && expander.registers[3] == kept);
}
static void clock_chip() {
    namespace chip = meshable::clocks::pcf85063;
    auto& device = sdk_i2c_alloc_stub::bus.devices[6];
    reset();
    Commissioning c;
    IdfPagerBoard b(c);
    chip::Registers r{};
    CHECK(!b.clock_read(0, r.data(), r.size()) && b.open());
    const auto set = chip::encode(meshable::clocks::Source::computer, 1798335352u);
    CHECK(b.clock_write(chip::control, set.data(), set.size()) && device.writes == 1);
    CHECK(b.clock_read(chip::control, r.data(), r.size()) && r == set);
    CHECK(b.clock_write(chip::control, &chip::running, 1) && device.registers[0] == 0 &&
          device.registers[4] == 0x52);
    std::array<std::uint8_t, chip::register_count + 1> long_one{};
    CHECK(!b.clock_write(0, long_one.data(), long_one.size()) && device.writes == 2);
    // A chip that does not answer once is no reason to stop the Pager.
    device.fail_at = device.calls + 1;
    CHECK(!b.clock_read(0, r.data(), r.size()) && b.runtime_epoch());
    device.fail_at = device.calls + 1;
    CHECK(!b.clock_write(0, set.data(), set.size()) && b.runtime_epoch());
    CHECK(b.clock_read(0, r.data(), r.size()));
    c.qualified = false;
    CHECK(!b.clock_read(0, r.data(), r.size()) && !b.clock_write(0, set.data(), set.size()));
    c.qualified = true;
    reset();
    sdk_i2c_alloc_stub::fail_at = 8;
    IdfPagerBoard without(c);
    CHECK(without.open() && !without.clock_read(0, r.data(), r.size()) &&
          !without.clock_write(0, set.data(), set.size()) && without.runtime_epoch());
}
#endif
int main() {
#ifdef MESHABLE_NATIVE_STOCK_PAGER
    reset();
    stock = true;
    entry_test = true;
    // v0.1.267: a start that is none. The Pager is off and lies on its cable:
    // nothing but its charger is asked, and it sleeps on. Without the cable the
    // battery is taken away.
    sdk_system_stub::reason = ESP_RST_DEEPSLEEP;
    sdk_sleep_stub::cause = ESP_SLEEP_WAKEUP_TIMER;
    for (const bool cable : {true, false}) {
        reset();
        stock = true;
        static bool plugged;
        plugged = cable;
        sdk_i2c_alloc_stub::on_add = [](FakeI2cDevice& d, std::uint16_t address) {
            init_peripheral(d, address);
            d.power_words[0x0b] = plugged ? 0x20 : 0;
        };
        sdk_sleep_stub::sleeps = 0;
        app_main();
        const auto& pmic = sdk_i2c_alloc_stub::bus.devices[0];
        CHECK(sdk_sleep_stub::sleeps == 1 && sdk_sleep_stub::timer_us == 30000000);
        CHECK(pmic.writes == (cable ? 0u : 1u) && pmic.power_words[9] == (cable ? 0 : 0x20));
        CHECK(!pixel_writes && sdk_i2c_alloc_stub::additions == 1 && entry_log.empty() &&
              !sdk_gpio_stub::levels[42]);
    }
    sdk_system_stub::reason = ESP_RST_POWERON;
    reset();
    stock = true;
    sdk_random_stub::counting = true;  // the chip's noise source works
    app_main();
    CHECK(bootloader_random_stub::enabled == 1 && !bootloader_random_stub::on);
    CHECK(identified && entry_saw_light && entry_reapplied && pmic_first && pixel_writes > 0 &&
          sdk_gpio_stub::levels[42] == 0);
    if (!identified) std::cout << entry_log;
    // v0.1.245: why it started comes straight after the identity line.
    CHECK(entry_log.find("EXPERIMENTAL_V1\nStart reason: %s|power on or RST button\n") !=
          std::string::npos);
    CHECK(sdk_i2c_alloc_stub::bus.devices[1].gauge.design == 1500);
    std::cout << "Actual stock app_main: charging policy, gauge capacity, display; PMIC reset "
                 "re-applied; display fault stops\n";
#else
    speaker();
    shut_down();
    clock_chip();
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
        // What only this board knows, for the device check (v0.1.254).
        using checks::Part;
        using checks::Result;
        const auto facts = [&](bool chip) {
            checks::Report r;
            r.measured(Part::battery, Result::works, "50%%");
            r.measured(Part::clock, Result::works, "from your computer");
            sess->facts(r, chip);
            return r;
        };
        {
            const auto r = facts(true);
            CHECK(r.result(Part::light) == Result::untried && !r.has(Part::keys) &&
                  !r.has(Part::roller) && r.result(Part::battery) == Result::works &&
                  r.result(Part::clock) == Result::works);
            const auto no_chip = facts(false);
            CHECK(no_chip.result(Part::clock) == Result::look &&
                  std::string_view(no_chip.measured(Part::clock).detail.data()) ==
                      "from your computer, no clock chip");
        }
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
        {
            const auto r = facts(true);
            CHECK(r.result(Part::battery) == Result::look &&
                  std::string_view(r.measured(Part::battery).detail.data()) ==
                      "CHARGER CHECK FAILED");
        }
        // A main loop that was away for longer than 100 ms, as with a radio that
        // starts or a slow SD write, watches the wheel anew. Six of them in a
        // minute stopped the device until v0.1.262; it is no trouble at all.
        for (unsigned g = 0; g < 30; ++g) {
            us += 300000;
            for (unsigned i = 0; i < 6; ++i) {
                CHECK(sess->step() == IdfPagerSession::State::running);
                us += 10000;
            }
        }
        CHECK(sdk_gpio_stub::levels[42] == 1 && !facts(true).has(Part::roller));
        // The keyboard's chip after a dip of the supply: everything is gone. It
        // is set up again, from its reset.
        k.registers = {};
        k.registers[0x14] = 0x0f;  // no key is down: that is outside of the chip
        for (unsigned i = 0; i < 1000 && k.registers[0x01] != 0x28; ++i) {
            us += 10000;
            CHECK(sess->step() == IdfPagerSession::State::running);
        }
        CHECK(k.registers[0x01] == 0x28 && k.registers[0x1d] == 15 && k.registers[0x1e] == 0xff &&
              k.registers[0x1f] == 3);
        CHECK(facts(true).result(Part::keys) == Result::look);
        for (unsigned i = 0; i < 100; ++i) {
            us += 10000;
            CHECK(sess->step() == IdfPagerSession::State::running);
        }
        CHECK(sdk_gpio_stub::levels[42] == 1);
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
