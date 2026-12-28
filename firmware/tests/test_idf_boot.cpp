// The lines the owner's boot log is read by (v0.1.250): why the device
// started, what is left of the main task's stack and of the internal memory,
// and each time the LoRa chip is in trouble. Start-up itself is tested in test_startup.cpp.
// And whether a new version is kept (v0.1.257).
#include "check.hpp"
#include "esp_log.h"
#include "phone_sim.hpp"
#include <cstdio>
#include <optional>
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
    REQUIRE(lines.size() == 2);
    CHECK(lines[0] == "Start reason: power on or RST button");
    CHECK(lines[1] == std::string("Program: ") + meshable::version_text);
    lines.pop_back();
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

// A device with programs in both places and ESP-IDF's record of them, from its
// start until `seconds` later. `lit`: when the first screen comes.
namespace {
using meshable::Trial;
struct Started {
    std::vector<std::string> log;
    std::string note;  // on the first screen
    Trial::Start start{};
};
Started start(unsigned seconds, unsigned lit_ms = 200) {
    using namespace sim;
    lines.clear();
    Air air;
    Ether ether;
    Phone phone{air, ether, 0x10, Model::pager};
    std::optional<meshable::native_restart::Boot> boot;
    phone.at_start = [&](App& app) { boot.emplace(app).begin(); };
    phone.provision(false);
    Started out;
    for (unsigned t = 0; t < seconds * 1000; t += 20) {
        clock_us += 20000;
        phone.tick(20);
        boot->step(t >= lit_ms);
        if (t != 400) continue;
        meshable::ui::Screen screen{};
        phone.app->draw(screen);
        char plain[meshable::ui::line_bytes + 1];
        for (std::size_t i = 0; i < screen.count; ++i) {
            meshable::ui::plain(screen.rows[i].text.data(), plain, sizeof plain);
            (out.note += plain) += '\n';
        }
    }
    out.start = boot->trial().start();
    for (const auto& line : lines)
        if (line.find("Program: ") == 0) out.log.push_back(line.substr(9));
    return out;
}
const std::string now = meshable::version_text;
}  // namespace

// What the bootloader does with the record at every start.
static void bootloader() {
    auto& s = sdk_ota_stub::state;
    for (auto& row : s.rows)
        if (row.ota_state == ESP_OTA_IMG_PENDING_VERIFY) row.ota_state = ESP_OTA_IMG_ABORTED;
    std::size_t best = 2;
    for (std::size_t i = 0; i < 2; ++i)
        if (s.good(i) && s.rows[i].ota_state != ESP_OTA_IMG_ABORTED &&
            (best == 2 || s.rows[i].ota_seq > s.rows[best].ota_seq))
            best = i;
    s.running = best == 2 ? 0 : (s.rows[best].ota_seq - 1) % 2;
    if (best < 2 && s.rows[best].ota_state == ESP_OTA_IMG_NEW)
        s.rows[best].ota_state = ESP_OTA_IMG_PENDING_VERIFY;
}

static void a_new_version_is_kept() {
    auto& s = sdk_ota_stub::state;
    // Installed by an earlier version: the first program keeps its row, the
    // new one stands beside it.
    const auto installed = [&] {
        s = {};
        s.set(0, 1, ESP_OTA_IMG_VALID);
        s.set(1, 2, ESP_OTA_IMG_NEW);
        s.versions = {"0.1.256-pager", "0.1.257-pager"};
        bootloader();
        REQUIRE(s.running == 1);
    };
    installed();
    auto r = start(10);
    CHECK(r.start == Trial::Start::on_trial && s.marks == 0);
    REQUIRE(r.log.size() == 1);
    CHECK(r.log[0] == now + " on trial, start 1 of 3");
    CHECK(r.note.find("Updated to " + now + ".") != std::string::npos);
    // Too short, but the next start tries it again.
    bootloader();
    REQUIRE(s.running == 1);
    r = start(40);
    CHECK(s.marks == 1 && s.erases == 0 && s.rows[1].ota_state == ESP_OTA_IMG_VALID);
    REQUIRE(r.log.size() == 2);
    CHECK(r.log[0] == now + " on trial, start 2 of 3" &&
          r.log[1] == now + " runs well and is kept");
    // From then on nothing is said or written.
    const auto writes = s.writes;
    bootloader();
    r = start(40);
    CHECK(r.start == Trial::Start::usual && s.running == 1);
    CHECK(s.marks == 1 && s.erases == 0 && s.writes == writes);
    REQUIRE(r.log.size() == 1);
    CHECK(r.log[0] == now && r.note.find("Updated") == std::string::npos);

    // Three starts that end early, whatever the reason, and it is called off.
    installed();
    for (unsigned n = 1; n <= 3; ++n) {
        REQUIRE(s.running == 1);
        r = start(14);
        CHECK(r.log.size() == 1 && r.log[0].back() == '3' &&
              r.log[0].find("start " + std::to_string(n)) != std::string::npos);
        CHECK(s.rows[1].ota_seq == 2 && s.good(1));
        bootloader();
    }
    CHECK(s.running == 0 && s.rows[1].ota_state == ESP_OTA_IMG_ABORTED && s.marks == 0);
    // A program that does not come that far is called off after one.
    installed();
    bootloader();
    CHECK(s.running == 0);

    // A bootloader from before this version does not begin the trial itself.
    installed();
    s.rows[1].ota_state = ESP_OTA_IMG_NEW;
    CHECK(start(40).start == Trial::Start::on_trial && s.rows[1].ota_state == ESP_OTA_IMG_VALID);
    // The screen counts, not the time since the power came on.
    installed();
    (void)start(30, 20000);
    CHECK(s.marks == 0);
    (void)start(30, 1000000);
    CHECK(s.marks == 0);
    (void)start(40, 20000);
    CHECK(s.marks == 1);
    // A record that cannot be written is said once and not tried in every loop.
    installed();
    s.fails = true;
    r = start(60);
    CHECK(s.marks == 1 && s.writes == 0);
    CHECK(r.log.size() == 3 && r.log[1] == "the bootloader's record cannot be written");
    // Somebody else's use of the label does no harm.
    installed();
    s.rows[1].seq_label[0] = 0;
    r = start(40);
    CHECK(r.log[0] == now + " on trial, start 3 of 3" && s.marks == 1);
}

static void the_old_version_says_so() {
    auto& s = sdk_ota_stub::state;
    const auto look = [&](std::uint32_t state, const char* other, const std::string& expected) {
        s = {};
        s.set(0, 1, ESP_OTA_IMG_VALID);
        s.set(1, 2, state);
        s.versions = {"0.1.257-pager", other};
        auto r = start(10);
        CHECK(r.start == Trial::Start::fell_back && s.erases == 0);
        REQUIRE(r.log.size() == 1);
        CHECK(r.log[0] == expected);
        CHECK(r.note.find(expected.substr(0, 12)) != std::string::npos);
        // Said while the user looks; then the row goes and the next start is
        // like any other. The own row stays.
        r = start(40);
        CHECK(s.erases == 1 && s.marks == 0 && !s.good(1) && s.good(0));
        CHECK(s.rows[0].ota_seq == 1 && s.rows[0].ota_state == ESP_OTA_IMG_VALID);
        r = start(40);
        CHECK(r.start == Trial::Start::usual && s.erases == 1);
    };
    const auto worse = "0.1.258 did not run well. Back on " + now + ".";
    look(ESP_OTA_IMG_ABORTED, "0.1.258-pager", worse);
    look(ESP_OTA_IMG_INVALID, "0.1.258-deck", worse);
    // The bootloader chose it and could not start it: the program is damaged.
    look(ESP_OTA_IMG_PENDING_VERIFY, "0.1.258", worse);
    look(ESP_OTA_IMG_PENDING_VERIFY, nullptr, "The update did not start. Back on " + now + ".");
    // What stands there is no version of this program.
    look(ESP_OTA_IMG_ABORTED, "v2.7-beta", "The update did not start. Back on " + now + ".");
    look(ESP_OTA_IMG_ABORTED, "", "The update did not start. Back on " + now + ".");
    look(ESP_OTA_IMG_ABORTED, "1.2.3.4.5.6.7.8.9.10.11",
         "The update did not start. Back on " + now + ".");
    look(ESP_OTA_IMG_ABORTED, "10.129.300.4005-deck",
         "10.129.300.4005 did not run well. Back on " + now + ".");  // as long as it may be
    look(ESP_OTA_IMG_ABORTED, "10.129.300.40056", "The update did not start. Back on " + now + ".");
    look(ESP_OTA_IMG_ABORTED, ".1.2", "The update did not start. Back on " + now + ".");

    // Updated from a version before the record existed: the old program has no
    // row, and with the failed one gone the record is blank, as at the start.
    s = {};
    s.blank(0);
    s.set(1, 2, ESP_OTA_IMG_ABORTED);
    s.versions = {"0.1.256-pager", "0.1.257-pager"};
    CHECK(start(40).start == Trial::Start::fell_back && !s.good(0) && !s.good(1));
    CHECK(start(40).start == Trial::Start::usual);
    // The other way round: the second place runs, the first one failed.
    s = {};
    s.running = 1;
    s.set(0, 3, ESP_OTA_IMG_ABORTED);
    s.set(1, 2, ESP_OTA_IMG_VALID);
    s.versions = {"0.1.258-pager", "0.1.257-pager"};
    CHECK(start(40).start == Trial::Start::fell_back);
    CHECK(!s.good(0) && s.rows[1].ota_seq == 2 && s.rows[1].ota_state == ESP_OTA_IMG_VALID);
    // An older program that ran well before is nothing to talk about.
    s.set(0, 1, ESP_OTA_IMG_VALID);
    s.erases = 0;
    CHECK(start(40).start == Trial::Start::usual && s.erases == 0);
    // Then the reason for the restart is what the first screen says.
    sdk_system_stub::reason = ESP_RST_BROWNOUT;
    CHECK(start(1).note.find("Restarted: power dropped.") != std::string::npos);
    s.set(0, 3, ESP_OTA_IMG_ABORTED);
    CHECK(start(1).note.find("did not run well.") != std::string::npos);
    s.set(0, 1, ESP_OTA_IMG_VALID);
    sdk_system_stub::reason = ESP_RST_POWERON;
    // Without a record, as when a layout before this one is still there.
    s.two = false;
    CHECK(start(40).start == Trial::Start::usual && s.erases == 0 && s.marks == 0);
    s = {};
}

int main() {
    the_log();
    a_new_version_is_kept();
    the_old_version_says_so();
    return meshable_test::summary("idf_boot");
}
