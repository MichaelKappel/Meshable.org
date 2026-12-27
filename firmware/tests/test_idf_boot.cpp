// The lines the owner's boot log is read by (v0.1.250): why the device
// started, what is left of the main task's stack and of the internal memory,
// and each time the LoRa chip is in trouble. Start-up itself is tested in test_startup.cpp.
#include "check.hpp"
#include "esp_log.h"
#include "phone_sim.hpp"
#include <cstdio>
#include <string>
#include <vector>

namespace {
std::vector<std::string> lines;
template <class... A>
void say(const char*, const char* format, A... args) {
    char text[200];
    std::snprintf(text, sizeof text, format, args...);
    lines.emplace_back(text);
}
std::int64_t clock_us = 0;
}  // namespace
#undef ESP_LOGI
#undef ESP_LOGW
#define ESP_LOGI(...) say(__VA_ARGS__)
#define ESP_LOGW(...) say(__VA_ARGS__)
#include "../native-idf/main/idf_boot.hpp"

void stub_log(const char*, const char*, const char*) {}
extern "C" std::int64_t esp_timer_get_time() {
    return clock_us;
}

static void the_log() {
    using namespace sim;
    Air air;
    Ether ether;
    Phone phone{air, ether, 0x10, Model::pager};
    phone.provision(false);
    meshable::native_restart::Boot boot(*phone.app);
    boot.begin();
    REQUIRE(lines.size() == 1);
    CHECK(lines[0] == "Start reason: power on or RST button");
    const auto run = [&](std::uint64_t ms) {
        for (std::uint64_t t = 0; t < ms; t += 20) {
            clock_us += 20000;
            phone.tick(20);
            boot.step(true);
        }
    };
    run(59000);
    CHECK(lines.size() == 1 && phone.node.running());
    run(2000);
    REQUIRE(lines.size() == 3);
    CHECK(lines[1].find("Main task stack: ") == 0 &&
          lines[1].find(" bytes never used") != std::string::npos);
    CHECK(lines[2] == "Internal memory: 81920 bytes free, 61440 at the least");
    // Once per trouble, not in every pass of the loop.
    phone.mt_radio.faulty = true;
    run(20);
    REQUIRE(lines.size() == 4);
    CHECK(lines[3] == "LoRa radio trouble: 1 since the start");
    run(600);
    CHECK(lines.size() == 4);
    run(1000);
    CHECK(lines.size() == 5 && lines.back() == "LoRa radio trouble: 2 since the start");
    phone.mt_radio.faulty = false;
    run(60000);
    CHECK(lines.size() == 5 && phone.node.running());
}

int main() {
    the_log();
    return meshable_test::summary("idf_boot");
}
