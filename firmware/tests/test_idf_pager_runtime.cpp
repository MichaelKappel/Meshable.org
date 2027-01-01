#include "../native-idf/main/idf_pager_runtime.hpp"
#include "contacts_sim.hpp"
#include <cstdlib>
#include <iostream>
#include <string_view>
#include <vector>
#include "check.hpp"
using namespace meshable;
using namespace native_pager;
void stub_log(const char*, const char*, const char*) {}
struct Clock : pager_bus::SpiClock {
    std::uint64_t now{};
    bool missing{};
    std::optional<std::uint64_t> micros() noexcept override {
        return missing ? std::nullopt : std::optional<std::uint64_t>{now += 100};
    }
};
struct Board : BoardOwner {
    FakeI2cDevice charger, gauge, keyboard;
    FakeSpiDevice panel;
    std::uint64_t epoch{1};
    bool safe{true}, released{true}, light{}, latched{}, data{};
    bool keys_lit{}, keys_fail{};
    unsigned key_changes{};
    pager_app::SettingsPort* settings{};
    unsigned fail_spi_at{}, transfers{}, pixel_writes{}, hides{}, latches{};
    std::uint8_t command{};
    // The panel itself: what it was told, what it shows, and how it can fail.
    enum class Trouble { none, settings, reset };  // what it needs to listen again
    Trouble trouble{};
    bool can_answer{};
    std::uint8_t look{}, colours{};  // its registers 0x36 and 0x3a
    unsigned resets{}, writes_lost{}, windows[4]{};
    std::vector<std::uint16_t> glass = std::vector<std::uint16_t>(480 * 222);
    bool slow{};
    static Board* running;
    Board* const before = running;  // two may stand side by side
    Board() {
        running = this;
        sdk_spi_stub::polling_hook = transmit;
        charger.power_registers = true;
        charger.power_words[0x14] = 2;
        charger.power_words[3] = 0x1a;
        charger.power_words[4] = 32;
        gauge.power_registers = true;
        using namespace pager_gauge;
        gauge.power_words[battery_status] = 8;
        gauge.power_words[operation_status] = 0x20;
        gauge.power_words[voltage] = 3800;
        gauge.power_words[current] = 0;
        gauge.power_words[temperature] = 2982;
        gauge.power_words[remaining] = 750;
        gauge.power_words[full] = 1500;
        gauge.power_words[soc] = 50;
        gauge.power_words[design_capacity] = 1500;
        gauge.power_words[time_empty] = 100;
        gauge.power_words[time_full] = 0xffff;
        keyboard.keyboard = true;
        keyboard.registers[1] = 0x28;
    }
    ~Board() {
        running = before;
        if (!running) sdk_spi_stub::polling_hook = nullptr;
    }
    Handles handles() { return {&charger, &gauge, &keyboard, &panel}; }
    std::optional<std::uint64_t> runtime_epoch() noexcept override {
        return safe && !latched ? std::optional<std::uint64_t>{epoch} : std::nullopt;
    }
    bool keys_released() noexcept override { return released; }
    std::optional<std::uint64_t> continuity_epoch(i2c_master_dev_handle_t h) noexcept override {
        return (h == &charger || h == &gauge || h == &keyboard) ? runtime_epoch() : std::nullopt;
    }
    std::optional<std::uint64_t> continuity_epoch(spi_device_handle_t h) noexcept override {
        return h == &panel ? runtime_epoch() : std::nullopt;
    }
    bool externally_inhibited(i2c_master_dev_handle_t h, std::uint64_t e) noexcept override {
        return h == &charger && runtime_epoch() == e;
    }
    void latch_recovery() noexcept override {
        if (!latched) {
            latched = true;
            ++latches;
        }
    }
    bool data_mode(bool d) noexcept override {
        data = d;
        return safe && !latched;
    }
    bool light_visible(bool on) noexcept override {
        if (on && !runtime_epoch()) return false;
        light = on;
        if (!on) ++hides;
        return true;
    }
    bool light_level(unsigned p) noexcept override {
        return p >= 25 && p <= 100 && runtime_epoch().has_value();
    }
    bool keyboard_light(bool on) noexcept override {
        if (keys_fail) return false;
        key_changes += on != keys_lit;
        keys_lit = on;
        return true;
    }
    pager_app::SettingsPort* settings_port() noexcept override { return settings; }
    sound::Speaker* output{};
    sound::Speaker* speaker() noexcept override { return output; }
    sound::Motor* shaker{};
    sound::Motor* motor() noexcept override { return shaker; }
    static esp_err_t transmit(spi_device_handle_t h, spi_transaction_t* t) {
        auto& b = *running;
        if (h != &b.panel || !t || !t->tx_buffer || !t->length || t->length % 8)
            return ESP_ERR_INVALID_STATE;
        if (++b.transfers == b.fail_spi_at) return ESP_ERR_TIMEOUT;
        const auto* bytes = static_cast<const std::uint8_t*>(t->tx_buffer);
        const auto size = t->length / 8;
        if (!b.data) {
            b.command = bytes[0];
            if (size == 2 && (b.command == 0x0b || b.command == 0x0c)) {
                auto* said = static_cast<std::uint8_t*>(t->rx_buffer);
                if (!said || t->override_freq_hz != 4000000) return ESP_ERR_INVALID_STATE;
                said[1] = !b.can_answer || b.trouble != Trouble::none ? 0xff
                          : b.command == 0x0b                         ? b.look
                                                                      : b.colours;
                b.slow = true;
                return ESP_OK;
            }
            if (size != 1) return ESP_ERR_INVALID_STATE;
        }
        // The driver keeps the slow clock of a question until it is told.
        if (b.slow != (t->override_freq_hz == 20000000)) return ESP_ERR_INVALID_STATE;
        b.slow = false;
        if (!b.data) {
            if (b.command == 0x01) {
                ++b.resets;
                b.trouble = Trouble::none;
                b.look = b.colours = 0;
                std::fill(b.glass.begin(), b.glass.end(), std::uint16_t{0xffff});
            }
            if (b.command == 0xf0 && b.trouble == Trouble::settings) b.trouble = Trouble::none;
            return ESP_OK;
        }
        if (b.command == 0x36) b.look = b.trouble == Trouble::none ? bytes[0] : b.look;
        if (b.command == 0x3a) b.colours = b.trouble == Trouble::none ? bytes[0] : b.colours;
        const auto pair = [bytes](unsigned at) { return bytes[at] * 256u + bytes[at + 1]; };
        if (b.command == 0x2a || b.command == 0x2b) {
            if (size != 4) return ESP_ERR_INVALID_STATE;
            const unsigned at = b.command == 0x2a ? 0 : 2;
            b.windows[at] = pair(0);
            b.windows[at + 1] = pair(2);
        } else if (b.command == 0x2c) {
            const unsigned wide = b.windows[1] - b.windows[0] + 1,
                           high = b.windows[3] - b.windows[2] + 1;
            if (size != wide * high * 2 || wide != 480 || b.windows[3] >= 222)
                return ESP_ERR_INVALID_STATE;
            ++b.pixel_writes;
            if (b.trouble != Trouble::none) {
                ++b.writes_lost;
                return ESP_OK;
            }
            for (unsigned k = 0; k < wide * high; ++k)
                b.glass[b.windows[2] * 480 + k] = static_cast<std::uint16_t>(pair(2 * k));
        }
        return ESP_OK;
    }
    bool side{};
    bool side_button() noexcept override { return side; }
    void press(unsigned key) {
        keyboard.head = 0;
        keyboard.count = 2;
        keyboard.fifo[0] = static_cast<std::uint8_t>(0x80 | key);
        keyboard.fifo[1] = static_cast<std::uint8_t>(key);
        keyboard.registers[2] = 1;
    }
};
Board* Board::running = nullptr;
pager_input::KeyMap mapping() {
    pager_input::KeyMap map{};
    map[0] = {true, pager_app::Action::toggle_saver, 0};
    map[1] = {true, pager_app::Action::screen_off, 0};
    map[2] = {true, pager_app::Action::select, 0};
    map[3] = {true, pager_app::Action::toggle_keyboard_light, 0};
    return map;
}
// A speaker that takes everything at once and plays it in no time.
struct FakeSpeaker final : sound::Speaker {
    std::vector<std::int16_t> heard{};
    unsigned opens{}, closes{};
    bool on{}, fails{};
    Step open() noexcept override {
        if (fails) return Step::failed;
        on = true;
        ++opens;
        return Step::done;
    }
    std::optional<std::size_t> write(const std::int16_t* p, std::size_t n) noexcept override {
        heard.insert(heard.end(), p, p + n);
        return n;
    }
    Step close() noexcept override {
        closes += on;
        on = false;
        return Step::done;
    }
    std::size_t buffered() const noexcept override { return 0; }
    std::size_t take() {
        const auto n = heard.size();
        heard.clear();
        return n;
    }
};
struct FakeMotor final : sound::Motor {
    unsigned starts{};
    bool power{};
    bool motor_power(bool on) noexcept override {
        starts += on && !power;
        power = on;
        return true;
    }
    bool motor_read(std::uint8_t, std::uint8_t& value) noexcept override {
        value = 0;
        return power;
    }
    bool motor_write(std::uint8_t, std::uint8_t) noexcept override { return power; }
};
struct Graph {
    Board board;
    Clock clock;
    IdfPagerRuntime app{board, board.handles(), {0, 0, 480, 222}, mapping(), clock, 3000000};
    bool ticks(unsigned n) {
        for (unsigned i = 0; i < n; ++i)
            if (app.step() == IdfPagerRuntime::State::fault) return false;
        return true;
    }
};
// A screen that was dark is started from its beginning: a third of a second.
constexpr unsigned woken = 800;
struct SettingsMemory final : pager_app::SettingsPort {
    pager_app::SettingsBlob kept{};
    bool has{};
    unsigned writes{};
    pager_app::StorageRead read(pager_app::SettingsBlob& out) noexcept override {
        if (!has) return pager_app::StorageRead::missing;
        out = kept;
        return pager_app::StorageRead::ok;
    }
    bool write(const pager_app::SettingsBlob& b) noexcept override {
        kept = b;
        ++writes;
        return has = true;
    }
};
// v0.1.245 (owner: "keyboard should illuminate and it is not"): the keys are
// lit exactly while the screen is, unless switched off or saving energy.
void keyboard_light() {
    using State = IdfPagerRuntime::State;
    SettingsMemory memory;
    {
        Graph g;
        g.board.settings = &memory;
        CHECK(g.app.start() && !g.board.keys_lit);
        while (!g.app.visible())
            if (g.board.keys_lit || !g.ticks(1)) break;
        CHECK(g.app.visible() && g.ticks(5) && g.board.keys_lit && g.board.key_changes == 1);
        g.board.press(2);  // screen off
        CHECK(g.ticks(20) && !g.board.light && !g.board.keys_lit);
        g.board.press(3);
        CHECK(g.ticks(woken) && g.board.light && g.board.keys_lit);
        g.board.press(1);  // Energy Saver
        CHECK(g.ticks(100) && g.board.light && !g.board.keys_lit);
        g.board.press(1);
        CHECK(g.ticks(100) && g.board.keys_lit);
        const auto writes = memory.writes;
        g.board.press(4);  // the keyboard light itself
        CHECK(g.ticks(100) && g.board.light && !g.board.keys_lit);
        // Saved once, a moment after the last change.
        const auto until = g.clock.now + 3000000;
        while (g.clock.now < until && g.ticks(1)) {
        }
        CHECK(g.app.state() == State::running && memory.writes == writes + 1);
        CHECK(g.app.retire() && !g.board.keys_lit);
    }
    {
        // The choice is kept over a restart, and can be taken back.
        Graph g;
        g.board.settings = &memory;
        CHECK(g.app.start() && g.ticks(100) && g.board.light && !g.board.keys_lit);
        g.board.press(4);
        CHECK(g.ticks(100) && g.board.keys_lit);
        // A stop turns it off.
        ++g.board.epoch;
        CHECK(g.app.step() == State::fault && !g.board.keys_lit);
    }
    {
        // A light that does not answer never stops the device.
        Graph g;
        g.board.keys_fail = true;
        CHECK(g.app.start() && g.ticks(200) && g.app.state() == State::running && g.board.light);
    }
}
// v0.1.267 (owner: "I don't know what the bottom buttons do"): BOOT turns the
// screen off and on, and held it opens the page that says so.
void boot_button() {
    sim::Air air;
    sim::FakeLink link{air, 0x20};
    sim::MemoryStore store;
    contacts::App bt{link, store, contacts::Model::pager, firmware_version, contacts::pager_keys};
    bt.offer_off(true);
    struct WithApp : Board {
        contacts::App* app{};
        contacts::App* bluetooth() noexcept override { return app; }
    };
    WithApp board;
    board.app = &bt;
    Clock clock;
    IdfPagerRuntime app{board, board.handles(), {0, 0, 480, 222}, mapping(), clock, 3000000};
    const auto run = [&](std::uint64_t ms) {
        for (const auto until = clock.now + ms * 1000; clock.now < until;)
            if (app.step() == IdfPagerRuntime::State::fault) return false;
        return true;
    };
    const auto push = [&](std::uint64_t ms) {
        board.side = true;
        const bool ok = run(ms);
        board.side = false;
        return ok && run(900);
    };
    board.side = true;  // it woke the device: nothing until it is let go
    CHECK(app.start() && run(3000) && board.light && bt.view() != contacts::App::View::off);
    board.side = false;
    CHECK(run(200) && board.light);
    CHECK(push(200) && !board.light);
    CHECK(push(200) && board.light);
    CHECK(push(200) && !board.light);
    bt.hide();
    CHECK(push(2500) && board.light && bt.active() && bt.view() == contacts::App::View::off);
    // "Screen off" on that page.
    bt.input(contacts::Key::select, 0, clock.now / 1000);
    CHECK(run(900) && !board.light && app.state() == IdfPagerRuntime::State::running);
}
// v0.1.263 (owner: "pager was unresponsive"): a panel that stops taking pictures
// is brought back without a restart, whatever it needs for that.
void panel_that_stops() {
    using Trouble = Board::Trouble;
    const auto run = [](Graph& g, unsigned ms) {
        const auto until = g.clock.now + ms * 1000ull;
        while (g.clock.now < until)
            if (!g.ticks(1)) return false;
        return true;
    };
    // What is on the glass is what a device shows that never had any trouble.
    const auto same = [&run](Graph& g, bool saver) {
        Graph good;
        if (!good.app.start() || !run(good, 3000)) return false;
        if (saver) good.board.press(1);
        return run(good, 3000) && good.board.glass == g.board.glass;
    };
    {
        // Drawing everything again is not seen, and never comes before news.
        Graph g;
        CHECK(g.app.start() && run(g, 3000) && g.app.visible() && same(g, false));
        const auto was = g.board.glass;
        const auto hides = g.board.hides, writes = g.board.pixel_writes;
        CHECK(run(g, 12000) && g.board.glass == was && g.board.hides == hides && g.board.light);
        CHECK(g.board.pixel_writes > writes + 100 && g.board.resets == 0);
        for (const std::size_t line : {0u, 100u, 221u})
            g.board.glass[line * 480 + 7] ^= 1;
        CHECK(run(g, 6000) && g.board.glass == was);
    }
    {
        // One that can be asked: back within three seconds.
        Graph g;
        g.board.can_answer = true;
        g.board.look = 0xe8;
        g.board.colours = 0x55;
        CHECK(g.app.start() && run(g, 3000) && g.app.panel_care().answers());
        g.board.trouble = Trouble::reset;
        g.board.press(1);  // and its user presses keys and sees nothing
        CHECK(run(g, 1000) && g.board.writes_lost);
        CHECK(run(g, 3000) && g.board.light && g.app.panel_care().restarts() == 1 &&
              g.board.resets == 1 && same(g, true));
        CHECK(run(g, 20000) && g.app.panel_care().restarts() == 1);
    }
    {
        // One that cannot: what lost its settings has them again soon.
        Graph g;
        CHECK(g.app.start() && run(g, 3000) && !g.app.panel_care().answers());
        g.board.trouble = Trouble::settings;
        g.board.press(1);
        CHECK(run(g, 8000) && g.board.resets == 0 && same(g, true));
        // What needs a reset gets it when the screen goes dark.
        g.board.trouble = Trouble::reset;
        CHECK(run(g, 6000) && !same(g, false));
        g.board.press(2);
        CHECK(run(g, 1000) && !g.board.light && g.board.resets == 1);
        g.board.press(3);
        CHECK(run(g, 1000) && g.board.light && same(g, true));
        // Switched on again at once: nothing is shown before it is ready.
        g.board.press(2);
        CHECK(g.ticks(20) && !g.board.light);
        g.board.press(3);
        CHECK(run(g, 1500) && g.board.light && g.board.resets == 2 && same(g, true));
    }
}
// The wheel and the keys are never a reason to stop: what is uncertain is
// dropped, and they are watched anew as soon as they are let go.
void input_that_fails() {
    struct Wheel : Board {
        EncoderSample now{};
        unsigned revived{}, revive_after{};
        bool has_encoder() const noexcept override { return true; }
        std::optional<EncoderSample> encoder_sample() noexcept override { return now; }
        bool keys_released() noexcept override { return released && !now.pressed; }
        bool revive_keys() noexcept override {
            ++revived;
            if (revived < revive_after) return false;
            keyboard.registers[1] = 0x28;
            keyboard.fail_at = 0;
            return true;
        }
    };
    Wheel board;
    Clock clock;
    IdfPagerRuntime app{board, board.handles(), {0, 0, 480, 222}, mapping(), clock, 3000000};
    const auto run = [&](unsigned ms) {
        const auto until = clock.now + ms * 1000ull;
        while (clock.now < until)
            if (app.step() == IdfPagerRuntime::State::fault) return false;
        return true;
    };
    const auto turn = [&] {
        for (const unsigned phase : {1u, 3u, 2u, 0u}) {
            board.now.phase = static_cast<std::uint8_t>(phase);
            CHECK(run(5));
        }
    };
    const auto saver = [&] {
        return std::string_view(app.frame().lines[0].data()).find("ENERGY SAVER ON") !=
               std::string_view::npos;
    };
    CHECK(app.start() && run(3000) && app.visible());
    turn();
    CHECK(app.felt().steps == 1);
    // A radio that starts takes a second, with the wheel's button held down.
    board.now.pressed = true;
    clock.now += 900000;
    CHECK(run(500) && app.wheel_recoveries() == 0);
    turn();
    CHECK(app.felt().steps == 1);  // not certain, so nothing
    board.now.pressed = false;
    CHECK(run(100));
    turn();
    CHECK(app.felt().steps == 2 && app.wheel_recoveries() == 0);
    // Again and again, as with a card that is slow: it goes on.
    for (unsigned i = 0; i < 30; ++i) {
        clock.now += 150000;
        CHECK(run(20));
    }
    turn();
    CHECK(app.felt().steps == 3 && app.state() == IdfPagerRuntime::State::running);
    // A dip of the supply: the keyboard's chip has forgotten everything.
    const bool before = saver();
    board.revive_after = 3;
    board.keyboard.registers[1] = 0;
    CHECK(run(20000) && board.revived == 3 && board.light);
    board.press(1);
    CHECK(run(200) && saver() != before && app.felt().keys == 1);
    // One that never answers again: the wheel and the screen still do.
    board.keyboard.registers[1] = 0;
    board.revive_after = 1000;
    CHECK(run(120000) && app.state() == IdfPagerRuntime::State::running && board.latches == 0);
    // Some tries a minute, not hundreds.
    CHECK(board.revived > 5 && board.revived < 100);
}
int main() {
    boot_button();
    keyboard_light();
    panel_that_stops();
    input_that_fails();
    using State = IdfPagerRuntime::State;
    using Fault = IdfPagerRuntime::Fault;
    {
        Graph g;
        CHECK(g.app.step() == State::detached);
        CHECK(g.board.charger.calls == 0 && g.board.transfers == 0);
        CHECK(g.app.start() && g.app.state() == State::initial_power);
        CHECK(g.board.charger.calls == 8 && g.board.charger.writes == 2 &&
              g.board.keyboard.calls == 0 && !g.board.light && g.board.transfers == 0);
        CHECK(g.ticks(100) && g.app.state() == State::running && g.board.pixel_writes > 0 &&
              g.app.visible());
        CHECK(std::string_view(g.app.frame().lines[0].data()).find("RF OFF") !=
              std::string_view::npos);
        CHECK(std::string_view(g.app.frame().lines[1].data()).find("50%") !=
              std::string_view::npos);
        CHECK(g.board.keyboard.count == 0);
        g.board.press(1);
        CHECK(g.ticks(20));
        CHECK(std::string_view(g.app.frame().lines[0].data()).find("ENERGY SAVER ON") !=
              std::string_view::npos);
        g.board.press(2);
        CHECK(g.ticks(20) && g.app.frame().blank && !g.board.light);
        g.board.press(3);
        CHECK(g.ticks(woken) && !g.app.frame().blank && g.board.light);
        g.board.press(2);
        CHECK(g.ticks(20) && g.app.frame().blank && !g.board.light);
        g.board.press(35);
        CHECK(g.ticks(woken) && !g.app.frame().blank && g.board.light);
        CHECK(g.app.retire() && g.app.state() == State::retired && !g.board.light);
        const auto n = g.board.transfers;
        CHECK(g.app.step() == State::retired && g.board.transfers == n && !g.app.start());
    }
    {
        Graph g;
        g.board.safe = false;
        CHECK(!g.app.start() && g.app.fault() == Fault::admission && g.board.charger.calls == 0 &&
              g.board.transfers == 0);
    }
    for (unsigned n = 1; n <= 8; ++n) {
        Graph g;
        g.board.charger.fail_at = n;
        CHECK(!g.app.start() && g.app.fault() == Fault::charger && g.board.latches == 1 &&
              g.board.transfers == 0 && g.board.keyboard.calls == 0);
    }
    // Battery telemetry problems are shown, never fatal: an overtemperature
    // flag or a gauge that is not ready (battery absent, USB-only) still runs.
    {
        Graph g;
        CHECK(g.app.start());
        g.board.gauge.power_words[pager_gauge::battery_status] = 0x408;
        CHECK(g.ticks(100) && g.app.state() == State::running && g.board.light);
    }
    {
        Graph g;
        CHECK(g.app.start());
        g.board.gauge.power_words[pager_gauge::operation_status] = 0;
        CHECK(g.ticks(100) && g.app.state() == State::running && g.board.light);
        CHECK(std::string_view(g.app.frame().lines[1].data()).find("Battery unknown") == 0);
    }
    {
        Graph g;
        g.board.released = false;
        CHECK(g.app.start() && g.ticks(30) && g.app.state() == State::waiting_keys &&
              g.board.transfers == 0);
        g.board.released = true;
        CHECK(g.ticks(100) && g.app.state() == State::running);
    }
    {
        Graph g;
        CHECK(g.app.start() && g.ticks(100));
        ++g.board.epoch;
        const auto n = g.board.transfers;
        CHECK(g.app.step() == State::fault && g.app.fault() == Fault::continuity &&
              !g.board.light && g.board.transfers == n && g.board.latches == 1);
        CHECK(g.app.step() == State::fault && g.board.transfers == n);
    }
    {
        Graph g;
        CHECK(g.app.start());
        g.board.fail_spi_at = 1;
        CHECK(!g.ticks(30) && g.app.fault() == Fault::display && !g.board.light &&
              g.board.latches == 1);
    }
    {
        Graph g;
        CHECK(g.app.start() && g.ticks(100));
        // One transfer that fails is no reason to stop either (v0.1.263).
        g.board.keyboard.fail_at = g.board.keyboard.calls + 1;
        CHECK(g.ticks(100) && g.app.keyboard_recoveries() == 1 && g.board.light &&
              g.board.latches == 0);
    }
    {
        // v0.1.239 (review C4): a keyboard read slower than its 20 ms budget
        // re-synchronises the keyboard instead of stopping the device. The
        // key in the FIFO then is dropped, never replayed; later keys work.
        // After more than five in a minute there is a pause (v0.1.263).
        static Graph* slow = nullptr;
        static unsigned late_reads = 0;
        Graph g;
        slow = &g;
        sdk_i2c_stub::before_transfer = [](FakeI2cDevice* dev) {
            if (dev == &slow->board.keyboard && late_reads) {
                --late_reads;
                slow->clock.now += 25000;
            }
        };
        CHECK(g.app.start() && g.ticks(100));
        auto saver_on = [&] {
            return std::string_view(g.app.frame().lines[0].data()).find("ENERGY SAVER ON") !=
                   std::string_view::npos;
        };
        const bool before = saver_on();
        g.board.press(1);
        late_reads = 1;
        CHECK(g.ticks(40) && g.app.keyboard_recoveries() == 1 && saver_on() == before &&
              g.board.keyboard.count == 0 && g.board.latches == 0);
        g.board.press(1);
        CHECK(g.ticks(40) && saver_on() != before);
        for (unsigned i = 1; i < IdfPagerRuntime::input_fault_limit; ++i) {
            g.board.press(1);
            late_reads = 1;
            CHECK(g.ticks(40));
        }
        CHECK(g.app.keyboard_recoveries() == IdfPagerRuntime::input_fault_limit);
        g.board.press(1);
        late_reads = 1;
        CHECK(g.ticks(40) && g.board.light && g.app.state() == State::running);
        const bool then = saver_on();
        g.board.press(1);
        CHECK(g.ticks(40) && saver_on() == then);  // the pause
        g.clock.now += 1000000;
        CHECK(g.ticks(60));
        g.board.press(1);
        CHECK(g.ticks(40) && saver_on() != then);
        sdk_i2c_stub::before_transfer = nullptr;
    }
    {
        Graph g;
        CHECK(g.app.start());
        g.clock.missing = true;
        CHECK(g.app.step() == State::fault && g.app.fault() == Fault::clock && !g.board.light);
    }
    // Fixture inhibition is still re-inspected on every completed power sample.
    {
        Graph g;
        CHECK(g.app.start() && g.ticks(100));
        g.board.charger.power_words[4] = 32;
        g.clock.now += 1000000;
        CHECK(!g.ticks(30) && g.app.fault() == Fault::charger && !g.board.light);
    }
    {
        OfflineProtocol mt(dualmesh::Network::meshtastic), mc(dualmesh::Network::meshcore);
        dualmesh::MessagingService messages(mt, mc);
        CHECK(messages.activate(dualmesh::Network::meshtastic) != dualmesh::Error::none &&
              !messages.active_network());
        CHECK(messages.activate(dualmesh::Network::meshcore) != dualmesh::Error::none &&
              !messages.active_network());
    }
    // Bluetooth contacts on the real runtime path: B on Home opens it, keys
    // and pairing reach it, the header and Home hint show it, and a message
    // from the paired device wakes a dark screen.
    {
        struct BtBoard : Board {
            contacts::App* app{};
            contacts::App* bluetooth() noexcept override { return app; }
        };
        sim::Air air;
        sim::FakeLink link(air, 0x10);
        air.links.push_back(&link);
        sim::MemoryStore store;
        contacts::App bt(link, store, contacts::Model::pager, {0, 1, 213}, contacts::pager_keys);
        sim::Device other(air, 0x20, contacts::Model::tdeck_plus, contacts::deck_keys);
        BtBoard board;
        board.app = &bt;
        FakeSpeaker speaker;
        FakeMotor motor;
        board.output = &speaker;
        board.shaker = &motor;
        Clock clock;
        auto map = mapping();
        map[3] = {true, pager_app::Action::character, 'b'};
        map[4] = {true, pager_app::Action::back, 0};
        map[5] = {true, pager_app::Action::character, 'p'};
        IdfPagerRuntime app{board, board.handles(), {0, 0, 480, 222}, map, clock, 3000000};
        auto ticks = [&](unsigned n) {
            for (unsigned i = 0; i < n; ++i)
                if (app.step() == State::fault) return false;
            return true;
        };
        auto row = [&](unsigned r) { return std::string_view(app.frame().lines[r].data()); };
        // What the panel shows: legible contacts rows, or the shell frame.
        // Rows as a reader sees them (markup dropped).
        std::array<std::array<char, ui::line_bytes + 1>, 15> plain_rows{};
        auto shown = [&](unsigned r) {
            ui::plain(app.shown().text[r].data(), plain_rows[r].data(), plain_rows[r].size());
            return std::string_view(plain_rows[r].data());
        };
        auto shows = [&](std::string_view text) {
            for (unsigned r = 0; r < app.shown().tier->rows; ++r)
                if (shown(r).find(text) != std::string_view::npos) return true;
            return false;
        };
        auto legible = [&] { return app.shown().tier == &ui::pager_legible; };
        CHECK(app.start() && ticks(100) && app.state() == State::running);
        // The gauge reaches the app: below 15% passing on for others rests.
        CHECK(!bt.battery_low());
        for (const auto& [percent, low] : {std::pair{std::uint16_t{14}, true}, {50, false}}) {
            board.gauge.power_words[pager_gauge::soc] = percent;
            board.gauge.power_words[pager_gauge::remaining] =
                static_cast<std::uint16_t>(15 * percent);
            clock.now += 1100000;
            CHECK(ticks(400) && bt.battery_low() == low);  // a whole paint as well
        }
        CHECK(row(12).find("B: Bluetooth contacts") ==
              0);  // the compact frame is still built underneath
        // v0.1.219: Device tools Home is shown on the legible tier, same items and focus.
        CHECK(legible() && shown(0).find("Device tools") == 0 && shows("Networks") &&
              shows("SAVER OFF") && shows("B: Meshable"));
        CHECK(app.shown().roles[0] == ui::Role::title && app.shown().tone == ui::amber);
        board.press(4);
        CHECK(ticks(20) && bt.active());
        // One legible size: 8 rows of 40 columns, title band, key hint last.
        CHECK(legible() && bt.rows() == 8 && shows("Bluetooth OFF") &&
              shows("Pair a nearby device"));
        CHECK(shown(0).find("Bluetooth contacts") == 0 && app.shown().roles[0] == ui::Role::title);
        // v0.1.253: the time stands before the battery once it is known.
        CHECK(shown(0).find(" PM ") == std::string_view::npos);
        clocks::Clock time;
        CHECK(time.set(clocks::Source::computer, 1798335352u, clock.now / 1000));
        time.restore({{-360, clocks::Summer::america}, true, false, false});
        bt.attach_clock(&time);
        CHECK(ticks(4) && shown(0).find(" 7:35 PM ") != std::string_view::npos &&
              shown(0).find('%') > shown(0).find("PM"));
        bt.attach_clock(nullptr);
        CHECK(ticks(4) && shown(0).find(" PM ") == std::string_view::npos);
        CHECK(shown(7).find(" Wheel: move") == 0 && app.shown().roles[7] == ui::Role::hint);
        CHECK(ticks(120) && app.visible());  // a full legible paint completes and lights the panel
        board.press(1);
        CHECK(ticks(10) &&
              row(0).find("SAVER ON") != std::string_view::npos);  // saver shortcut still works
        CHECK(shown(0).find("SAVER") != std::string_view::npos &&
              app.shown().roles[0] == ui::Role::saver);
        board.press(1);
        CHECK(ticks(10) && row(0).find("SAVER ON") == std::string_view::npos);
        CHECK(app.shown().roles[0] == ui::Role::title);
        board.press(6);
        CHECK(ticks(20));
        CHECK(bt.power() == contacts::App::Power::on &&
              bt.stage() == contacts::App::Stage::searching);
        CHECK(shows("Open Pair on the other device too."));
        board.press(2);
        CHECK(ticks(20) && app.frame().blank);  // screen off while waiting
        other.app.show();
        other.tick();
        other.key(contacts::Key::character, 'p');
        for (int i = 0; i < 5; ++i) {
            other.tick();
            CHECK(ticks(5));
        }
        clock.now += 2000000;
        CHECK(ticks(5));
        other.tick();
        CHECK(ticks(5));
        CHECK(ticks(woken));  // the presenter paints a full frame before lighting
        CHECK(bt.stage() == contacts::App::Stage::code && !app.frame().blank && board.light &&
              shows("482 913"));  // the code lights the screen
        CHECK(speaker.take() == sound::length(sound::Chime::pairing));  // and is heard
        board.press(3);
        CHECK(ticks(10));  // Enter: the codes match
        other.key(contacts::Key::character, 'y');
        for (int i = 0; i < 3; ++i) {
            other.tick();
            CHECK(ticks(5));
        }
        CHECK(bt.state().book.size() == 1 && shows("Paired with T-Deck 3F20."));
        CHECK(ticks(20) && speaker.take() == sound::length(sound::Chime::paired) && !speaker.on);
        board.press(5);
        CHECK(ticks(10) && shows("T-Deck 3F20"));
        board.press(5);
        CHECK(ticks(10) && !bt.active());  // ALT again leaves the app
        CHECK(row(12).find("B: Bluetooth contacts") == 0 && legible() &&
              shown(0).find("Device tools") == 0);
        // v0.1.220: every other Device tools screen is legible too, from the shell's own frame.
        board.press(3);
        CHECK(ticks(20) && row(3).find("> Meshtastic") == 0);
        CHECK(legible() && shown(0).find("Networks") != std::string_view::npos &&
              shows("> Meshtastic") && shows("Offline / Recover"));
        CHECK(app.shown().tone == ui::violet && shows("ALT") && !shows("independent of display"));
        board.press(5);
        CHECK(ticks(20) && legible() && shown(0).find("Device tools") == 0);
        // Screen off, then the T-Deck writes: the Pager lights up.
        board.press(2);
        CHECK(ticks(20) && app.frame().blank && !board.light);
        other.key(contacts::Key::back);
        CHECK(other.choose("Pager 3F10"));
        other.key(contacts::Key::select);
        other.type("hello pager");
        other.key(contacts::Key::select);
        other.tick();
        CHECK(ticks(woken) && !app.frame().blank && board.light);
        CHECK(bt.unread() == 1 && row(12).find("B: Bluetooth contacts (1 new)") == 0);
        // v0.1.246: heard with the screen off, and in Energy Saver as well.
        CHECK(speaker.take() == sound::length(sound::Chime::message) && !speaker.on);
        board.press(1);
        CHECK(ticks(20) && row(0).find("SAVER ON") != std::string_view::npos);
        board.press(2);
        CHECK(ticks(20) && app.frame().blank);
        other.type("again");
        other.key(contacts::Key::select);
        other.tick();
        CHECK(ticks(100) && speaker.take() == sound::length(sound::Chime::message));
        board.press(1);
        CHECK(ticks(20));
        // Off means silent, not deaf: the message still lights the screen.
        const auto still = [&] {  // lets a vibration in progress end
            for (unsigned i = 0; i < 40; ++i) {
                clock.now += 50000;
                if (!ticks(1)) return false;
            }
            return !motor.power;
        };
        CHECK(still());
        const auto shaken = motor.starts;
        auto quiet = app.settings().value();
        quiet.mute = true;
        CHECK(app.settings().replace(quiet));
        board.press(2);
        CHECK(ticks(20) && app.frame().blank);
        other.type("quietly");
        other.key(contacts::Key::select);
        other.tick();
        CHECK(ticks(100) && !app.frame().blank && speaker.take() == 0);
        CHECK(motor.starts == shaken + 1);  // felt instead
        CHECK(still());
        quiet.mute = false;
        CHECK(app.settings().replace(quiet));
        // The device check (v0.1.254): with the sound and the vibration off the
        // user still hears and feels what is tried, and the keys blink.
        {
            CHECK(still());
            (void)speaker.take();
            auto silent = app.settings().value();
            silent.mute = true;
            silent.vibrate = silent.keyboard_light = false;
            CHECK(app.settings().replace(silent) && ticks(20) && !board.keys_lit);
            checks::Report report;
            for (const auto part :
                 {checks::Part::sound, checks::Part::vibration, checks::Part::light})
                report.measured(part, checks::Result::untried, "%s", "");
            bt.attach_checks(&report);
            using K = contacts::Key;
            const auto at_ms = [&] { return clock.now / 1000; };
            bt.show();
            while (bt.view() != contacts::App::View::list)
                bt.input(K::back, 0, at_ms());
            bt.show();
            const auto focused = [&](const char* words) {
                contacts::App::Rows rows{};
                bt.draw(rows);
                for (const auto& r : rows)
                    if (r[0] == '>' && std::strstr(r.data(), words)) return true;
                return false;
            };
            for (int i = 0; i < 40; ++i)
                bt.input(K::up, 0, at_ms());
            for (int i = 0; i < 40 && !focused("Check this device"); ++i)
                bt.input(K::down, 0, at_ms());
            CHECK(focused("Check this device"));
            (void)speaker.take();
            const auto shaken_before = motor.starts;
            bt.input(K::select, 0, at_ms());
            bt.input(K::select, 0, at_ms());
            CHECK(bt.trying(checks::Part::sound) && ticks(20));
            CHECK(speaker.take() == sound::length(sound::Chime::message));
            bt.input(K::select, 0, at_ms());  // yes, heard
            CHECK(bt.trying(checks::Part::vibration) && ticks(20) &&
                  motor.starts == shaken_before + 1 && still());
            bt.input(K::select, 0, at_ms());  // yes, felt
            CHECK(bt.trying(checks::Part::light));
            unsigned lit = 0, all = 0;
            for (const auto until = clock.now + 4800000; clock.now < until && ticks(1); ++all) {
                clock.now += 20000;
                lit += board.keys_lit;
            }
            CHECK(all > 50 && lit * 10 > all * 4 && lit * 10 < all * 6);
            bt.input(K::select, 0, at_ms());  // yes, they blink
            CHECK(ticks(20) && !board.keys_lit && report.count(checks::Result::works) == 3);
            // Nothing of the settings was changed by it.
            const auto now = app.settings().value();
            CHECK(now.mute && !now.vibrate && !now.keyboard_light);
            CHECK(speaker.take() == 0 && motor.starts == shaken_before + 1);
            while (bt.active())
                bt.input(K::back, 0, at_ms());
            bt.attach_checks(nullptr);
            silent.vibrate = silent.keyboard_light = true;
            silent.mute = false;
            CHECK(app.settings().replace(silent) && ticks(20));
        }
        // A speaker that fails, or a stop in the middle of a chime.
        const auto send = [&](const char* words) {
            other.type(words);
            other.key(contacts::Key::select);
            other.tick();
        };
        speaker.fails = true;
        for (const char* words : {"one", "two", "three", "four"}) {
            send(words);
            CHECK(ticks(50) && app.state() == State::running && !speaker.on);
        }
        CHECK(speaker.take() == 0);
        speaker.fails = false;
        quiet.volume = 100;
        CHECK(app.settings().replace(quiet));
        send("loud");
        CHECK(ticks(3) && speaker.on && motor.power);
        ++board.epoch;
        CHECK(app.step() == State::fault && !speaker.on && !motor.power);
    }
    std::cout << "Native Pager runtime: charger inhibition, non-fatal battery telemetry, real "
                 "driver path, keys, display, offline RF, Bluetooth contacts, fault latching\n";
    return meshable_test::summary("idf_pager_runtime");
}
