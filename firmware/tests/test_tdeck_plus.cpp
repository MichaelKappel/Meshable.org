#include <string>
// Exercise assertions and their side effects in Release builds too.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../native-idf/main/idf_tdeck_plus.hpp"
#include <cassert>
#include <iostream>
static std::int64_t now_us{};
// Boot log lines with a text argument ("Touch panel: ...").
static std::string logged;
void stub_log(const char*, const char* format, const char* arg) {
    logged += format;
    logged += '|';
    logged += arg;
    logged += '\n';
}
extern "C" std::int64_t esp_timer_get_time() {
    return now_us;
}
static unsigned strips;
static esp_err_t transmit(spi_device_handle_t, spi_transaction_t* t) {
    if (t->length == 320 * 4 * 16) ++strips;
    return ESP_OK;
}
int main() {
    using namespace sdk_gpio_stub;
    using namespace sdk_i2c_alloc_stub;
    levels.fill(1);
    reset();
    sdk_spi_stub::polling_hook = transmit;
    meshable::deck::Session app;
    assert(app.start() && strips == 60 && levels[42] && levels[10] && levels[9] && levels[39]);
    assert(config.sda_io_num == 18 && config.scl_io_num == 8 && configs[0].device_address == 0x55);
    // No touch panel answers: both GT911 addresses are tried (handles kept
    // for the 20 s in which it is looked for again), nothing reported yet.
    assert(additions == 3 && configs[1].device_address == 0x5D &&
           configs[2].device_address == 0x14 && removals == 0);
    assert(logged.find("none found") == std::string::npos);
    auto& k = bus.devices[0];
    for (char c : std::string("hi!\b\r")) {
        k.registers[0] = c;
        assert(app.step());
    }
    assert(std::strcmp(app.screen()[4].data(), "hi") == 0);
    levels[0] = 0;
    assert(app.step() && app.step() && app.screen()[4][0] == '_');
    levels[0] = 1;
    k.registers[0] = 0;
    now_us = 59999999;
    assert(app.step() && app.step() && levels[42]);
    ++now_us;
    assert(app.step() && !levels[42]);
    k.registers[0] = 'x';
    assert(app.step() && levels[42] && app.screen()[4][0] == '_');
    k.registers[0] = 0;
    now_us += 60000000;
    assert(app.step() && !levels[42]);
    levels[0] = 0;
    assert(app.step() && !levels[42] && app.step() && levels[42]);
    assert(app.step() && app.screen()[4][0] == '_');
    k.fail_at = 1;
    assert(app.step() && std::strstr(app.screen()[12].data(), "unavailable"));
    app.dark();
    assert(!levels[42]);
    // After 20 s without an answer: reported once, no further devices added.
    assert(logged.find("Touch panel: %s|none found; keyboard and trackball only") !=
           std::string::npos);
    assert(additions == 3 && logged.find("none found") == logged.rfind("none found"));
    std::cout << "Deck panel, keyboard, note save/read, click, error and dark passed\n";
}
