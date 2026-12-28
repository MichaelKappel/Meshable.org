// The device's clock on its hardware (v0.1.253): the clock chip's bus, the
// T-Deck Plus's GPS receiver, the installer page's line on the USB port, what a
// restart leaves of it, and the lines in the boot log.
#include "check.hpp"
#include "esp_log.h"
#include "phone_sim.hpp"
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace {
std::vector<std::string> lines;
template <class... A>
void log_line(const char*, const char* format, A... args) {
    char text[200];
    std::snprintf(text, sizeof text, format, args...);
    lines.emplace_back(text);
}
std::int64_t clock_us = 0;
}  // namespace
#undef ESP_LOGI
#undef ESP_LOGW
#define ESP_LOGI(...) log_line(__VA_ARGS__)
#define ESP_LOGW(...) log_line(__VA_ARGS__)
#include "../native-idf/main/idf_check.hpp"
#include "../native-idf/main/idf_gps.hpp"

void stub_log(const char*, const char*, const char*) {}
extern "C" std::int64_t esp_timer_get_time() {
    return clock_us;
}

namespace {
using namespace meshable;
using namespace meshable::native_clock;
using clocks::Source;
constexpr std::uint32_t evening = 1798335352u;

struct Chip final : ChipBus {
    clocks::pcf85063::Registers r{};
    bool answers{true};
    bool clock_read(std::uint8_t first, std::uint8_t* out, std::size_t n) noexcept override {
        for (std::size_t i = 0; answers && i < n; ++i)
            out[i] = r.at(first + i);
        return answers;
    }
    bool clock_write(std::uint8_t first, const std::uint8_t* in, std::size_t n) noexcept override {
        for (std::size_t i = 0; answers && i < n; ++i)
            r.at(first + i) = in[i];
        return answers;
    }
};
struct Bench {
    sim::Air air;
    sim::FakeLink link{air, 0x10};
    sim::MemoryStore store;
    contacts::App app{link, store, contacts::Model::pager, contacts::Version{0, 1, 253},
                      contacts::pager_keys};
};
void run(IdfTime& t, std::uint64_t ms) {
    for (std::uint64_t i = 0; i < ms; i += 20) {
        clock_us += 20000;
        rtc_stub::us += 20000;
        t.step();
    }
}
std::string row_with(contacts::App& app, const char* words) {
    contacts::App::Rows rows{};
    app.draw(rows);
    for (const auto& r : rows)
        if (std::strstr(r.data(), words)) return r.data();
    return {};
}

// The device check (v0.1.254) in the boot log: asked for by the installer page
// with the line after the time, with what only the chip knows.
void the_report() {
    Bench b;
    Chip chip;
    lines.clear();
    kept = {};
    clock_us = 0;
    IdfTime t(b.app, b.store, &chip, nullptr);
    t.begin();
    native_check::IdfCheck check(b.app, "T-LoRa Pager");
    b.app.show();
    native_restart::Boot boot(b.app);
    sdk_system_stub::reason = ESP_RST_BROWNOUT;
    boot.begin();
    unsigned asked = 0;
    const auto go = [&](std::uint64_t ms) {
        for (std::uint64_t i = 0; i < ms; i += 20) {
            run(t, 20);
            b.app.service(static_cast<std::uint64_t>(clock_us) / 1000);
            check.step(boot, t, [&](checks::Report& r) {
                ++asked;
                r.measured(checks::Part::touch, checks::Result::fails, "no panel found");
            });
        }
    };
    const auto has = [](const char* line) {
        return std::count(lines.begin(), lines.end(), std::string(line)) == 1;
    };
    usb_stub::sent = "\nMESHABLE-TIME 1 1798335352 -360 1 12\nMESHABLE-CHECK 1\n";
    go(20000);
    CHECK(usb_stub::sent.empty() && asked >= 39 && asked <= 41);
    for (const auto& l : lines)
        CHECK(l.rfind("Check: ", 0) != 0);  // too early: parts are still starting
    go(5000);
    CHECK(lines.size() > 10);
    CHECK(has(
        (std::string("Check: Meshable ") + version_text + " on a T-LoRa Pager, running for 22 s")
            .c_str()));
    CHECK(has("Check: start look: the supply voltage dropped too low (brownout)"));
    CHECK(has("Check: memory works: at least 61440 and 4096 bytes free"));
    CHECK(has("Check: clock works: from your computer") &&
          has("Check: touch fails: no panel found"));
    CHECK(lines.back().rfind("Check: end, ", 0) == 0);
    for (const auto& l : lines)
        CHECK(l.find("Check: gps") == std::string::npos);  // the Pager's stays without power
    // Asked again later: again.
    const auto before = lines.size();
    go(60000);
    CHECK(lines.size() == before);
    usb_stub::sent = "MESHABLE-CHECK 1\n";
    go(1000);
    CHECK(lines.size() > before + 10 && lines.back().rfind("Check: end, ", 0) == 0);
    check.step(boot, t, [](checks::Report&) {});

    // An update says more than the reset that came with it (v0.1.257).
    auto& s = sdk_ota_stub::state;
    const auto started = [&](std::uint32_t mine, std::uint32_t other) {
        s = {};
        s.set(0, 1, mine);
        s.set(1, 2, other);
        s.versions[1] = "0.1.258-pager";
        boot.begin();
        usb_stub::sent = "MESHABLE-CHECK 1\n";
        go(1000);
        const auto at = std::find_if(lines.rbegin(), lines.rend(), [](const std::string& l) {
            return l.rfind("Check: start ", 0) == 0;
        });
        return at == lines.rend() ? std::string() : *at;
    };
    const std::string version = version_text;
    CHECK(started(ESP_OTA_IMG_VALID, ESP_OTA_IMG_ABORTED) ==
          "Check: start look: 0.1.258 did not run well. Back on " + version + ".");
    CHECK(started(ESP_OTA_IMG_PENDING_VERIFY, ESP_OTA_IMG_VALID) ==
          "Check: start works: " + version + " on trial, start 1 of 3");
    sdk_system_stub::reason = ESP_RST_POWERON;
    CHECK(started(ESP_OTA_IMG_VALID, ESP_OTA_IMG_VALID) ==
          "Check: start works: power on or RST button");
    s = {};
}

void from_a_computer() {
    Bench b;
    Chip chip;
    lines.clear();
    kept = {1, 2, 3, {4, 5}};  // what is there after a loss of power
    IdfTime t(b.app, b.store, &chip, nullptr);
    t.begin();
    REQUIRE(lines.size() == 1);
    CHECK(lines[0] == "Clock: not set (the clock chip is there)");
    b.app.show();
    b.app.service(1000);
    CHECK(row_with(b.app, "Time").find("set up") != std::string::npos);
    usb_stub::sent = "hello\r\nMESHABLE-TIME 1 1798335352 -360 1 12\n";
    run(t, 100);
    REQUIRE(lines.size() == 2);
    CHECK(lines[1] == "Clock: Sat 26 Dec 2026, 19:35:52, from your computer");
    CHECK(usb_stub::sent.empty() && clocks::pcf85063::decode(chip.r).utc == evening);
    CHECK(b.store.blobs.count("clock") == 1 && b.store.blobs["clock"].size() == clocks::look_size);
    b.app.service(static_cast<std::uint64_t>(clock_us) / 1000);
    CHECK(row_with(b.app, "Time").find("7:35 PM") != std::string::npos);

    // A restart five seconds later; the chip does not answer this time.
    run(t, 61000);
    rtc_stub::us += 5000000;
    clock_us = 300000;
    chip.answers = false;
    IdfTime again(b.app, b.store, &chip, nullptr);
    again.begin();
    REQUIRE(lines.size() == 3);
    CHECK(lines[2] == "Clock kept: Sat 26 Dec 2026, 19:36:58, from your computer");
    CHECK(again.clock().source() == Source::computer);
    run(again, 1000);

    // Nothing of that is believed when it cannot be right.
    const auto believes = [&](const char* where) {
        clock_us = 300000;
        IdfTime x(b.app, b.store, nullptr, nullptr);
        x.begin();
        if (!x.clock().known()) CHECK(lines.back() == "Clock: not set");
        (void)where;
        return x.clock().known();
    };
    const auto good = kept;
    CHECK(believes("as it was"));
    for (int i = 0; i < 5; ++i) {
        auto bad = good;
        (i == 0   ? bad.check
         : i == 1 ? bad.source
         : i == 2 ? bad.utc
         : i == 3 ? bad.counter[0]
                  : bad.counter[1]) ^= 0x10;
        kept = bad;
        CHECK(!believes("one bit wrong"));
    }
    kept = good;
    kept.source = 5;
    kept.check = kept.sum();
    CHECK(!believes("no such source"));
    kept = good;
    kept.utc = 5;
    kept.check = kept.sum();
    CHECK(!believes("a year that is long over"));
    kept = good;
    rtc_stub::us = 0;  // the counter began again
    CHECK(!believes("the counter went back"));
}

std::string rmc(const char* time) {
    char body[80], out[100];
    std::snprintf(body, sizeof body, "GNRMC,%s.00,A,4150.0,N,08738.0,W,0.0,,271226,,,A,V", time);
    unsigned sum = 0;
    for (const char* c = body; *c; ++c)
        sum ^= static_cast<unsigned char>(*c);
    std::snprintf(out, sizeof out, "$%s*%02X\r\n", body, sum);
    return out;
}
void from_satellites() {
    Bench b;
    auto& port = uart_stub::port;
    port = {};
    kept = {};
    lines.clear();
    clock_us = 0;
    IdfGps gps(44);
    IdfTime t(b.app, b.store, nullptr, &gps);
    t.begin();
    CHECK(!port.installed);  // not before the first loop: its power may not be up
    port.speaks_at = 9600;
    run(t, 100);
    CHECK(port.installed && port.baud == 38400 && port.rx == 44 && port.tx == -1);
    run(t, 4000);
    CHECK(port.installed && port.baud == 9600 && port.installs == 2 && port.deletes == 1);
    port.line = rmc("013552");
    run(t, 40);
    CHECK(t.clock().source() == Source::satellites && !port.installed);
    CHECK(lines.back() == "Clock: Sun 27 Dec 2026, 01:35:52 UTC, from GPS");
    const auto reads = port.reads;
    run(t, 60000);
    CHECK(port.reads == reads);  // nothing more to do for hours

    // A Pager (v0.1.255): its clock chip keeps the time, so the receiver has
    // power only while somebody wants to know the place.
    struct Switch final : GpsPower {
        bool on{}, works{true};
        unsigned turns{};
        bool gps_power(bool wanted) noexcept override {
            if (!works) return false;
            CHECK(wanted != on);
            on = wanted;
            ++turns;
            // Power first, then the port; and the port away before the power.
            CHECK(!uart_stub::port.installed);
            return true;
        }
    } power;
    struct Chip final : ChipBus {
        bool clock_read(std::uint8_t, std::uint8_t*, std::size_t) noexcept override {
            return false;
        }
        bool clock_write(std::uint8_t, const std::uint8_t*, std::size_t) noexcept override {
            return false;
        }
    } chip;
    port = {};
    kept = {};
    clock_us = 0;
    IdfGps switched(4, &power);
    IdfTime pager(b.app, b.store, &chip, &switched);
    pager.begin();
    run(pager, 30000);
    CHECK(!power.turns && !port.installs && pager.gps() == meshable::clocks::Keeper::Gps::idle);
    b.app.finder().need(clock_us / 1000);
    run(pager, 100);
    CHECK(power.on && port.installed && port.rx == 4 && port.tx == -1 &&
          pager.gps() == meshable::clocks::Keeper::Gps::looking);
    run(pager, meshable::places::Finder::linger_ms);
    CHECK(!power.on && !port.installed && port.installs == port.deletes);
    // No power, or no port: neither is left behind.
    for (int i = 0; i < 2; ++i) {
        power.works = i;
        port = {};
        port.install = ESP_ERR_TIMEOUT;
        CHECK(!switched.open(9600) && !power.on && !port.installed);
    }

    // A port that cannot be had, or set up: no GPS, and no harm.
    for (int i = 0; i < 3; ++i) {
        port = {};
        kept = {};
        (i == 0 ? port.install : i == 1 ? port.config : port.pins) = ESP_ERR_TIMEOUT;
        clock_us = 0;
        IdfTime none(b.app, b.store, nullptr, &gps);
        none.begin();
        run(none, 10000);
        CHECK(!none.clock().known() && !port.installed && port.installs == port.deletes &&
              port.installs <= 1);
    }
}
}  // namespace

int main() {
    from_a_computer();
    the_report();
    from_satellites();
    return meshable_test::summary("idf_time");
}
