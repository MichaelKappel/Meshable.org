#include "driver/sdspi_host.h"
#include "driver/i2c_master.h"
#include "driver/gpio.h"
#include "esp_vfs_fat.h"
#include "nvs.h"
#include "esp_random.h"
#include "esp_hmac.h"
#include <cstdlib>
#include <cstring>
#include <iostream>
#include "check.hpp"
extern "C" void app_main();
static std::int64_t clock_raw = 1000;
static unsigned log_count{};
static bool passed{};
extern "C" std::int64_t esp_timer_get_time() {
    return clock_raw++;
}
void stub_log(const char* tag, const char* format, const char* result) {
    ++log_count;
    passed = std::strcmp(tag, "meshable") == 0 &&
             std::strcmp(format,
                         "COMPILE-ONLY synthetic self-test %s; RF and board I/O disabled") == 0 &&
             std::strcmp(result, "PASS") == 0;
}
int main(int argc, char**) {
    // Separate processes for positive and invalid-clock cases; app_main is one-shot.
    if (argc > 1) clock_raw = -100;
    app_main();
    CHECK(log_count == 1 && passed == (argc == 1));
    CHECK(sdk_i2c_stub::calls == 0 && sdk_spi_stub::queue_calls == 0 &&
          sdk_spi_stub::result_calls == 0 && sdk_spi_stub::polling_calls == 0 &&
          sdk_raw_sd_stub::calls == 0);
    CHECK(sdk_bus_stub::starts == 0 && sdk_bus_stub::frees == 0 && sdk_gpio_stub::calls == 0 &&
          sdk_spi_device_stub::adds == 0 && sdk_i2c_alloc_stub::calls == 0);
    CHECK(sdk_sd_stub::host_starts == 0 && sdk_sd_stub::host_stops == 0 &&
          sdk_sd_stub::attaches == 0 && sdk_sd_stub::inits == 0 && sdk_sd_stub::removes == 0 &&
          sdk_sd_stub::cid_reads == 0);
    CHECK(sdk_fat_stub::drive_queries == 0 && sdk_fat_stub::registers == 0 &&
          sdk_fat_stub::vfs_registers == 0 && sdk_fat_stub::mounts == 0 &&
          sdk_fat_stub::unmounts == 0 && sdk_raw_sd_stub::writes == 0 &&
          sdk_raw_sd_stub::statuses == 0);
    CHECK(sdk_nvs_stub::state.opens == 0 && sdk_nvs_stub::state.sets == 0 &&
          sdk_nvs_stub::state.commits == 0 && sdk_random_stub::calls == 0 &&
          sdk_hmac_stub::calls == 0);
    return meshable_test::summary("native_entry");
}
