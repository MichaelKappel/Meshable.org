#include "../native-idf/main/pager_panel_startup.hpp"
#include <cstdlib>
#include <cstdio>
#include <vector>
#include "check.hpp"
using namespace meshable::native_pager;
struct Owner final : PanelStartupOwner {
    FakeSpiDevice device;
    unsigned epoch = 1, hidden = 0, delays = 0, elapsed = 0, fail_at = 0, phases = 0;
    bool data{}, fault{};
    std::vector<std::pair<bool, std::vector<std::uint8_t>>> trace;
    std::optional<std::uint64_t> exclusive_epoch(spi_device_handle_t h) noexcept override {
        return h == &device && epoch ? std::optional<std::uint64_t>{epoch} : std::nullopt;
    }
    bool data_mode(bool value) noexcept override {
        data = value;
        return true;
    }
    bool hide() noexcept override {
        ++hidden;
        return true;
    }
    bool delay_ms(unsigned ms) noexcept override {
        ++delays;
        elapsed += ms;
        return true;
    }
    void latch_fault() noexcept override { fault = true; }
};
static Owner* active;
static esp_err_t send(spi_device_handle_t h, spi_transaction_t* t) {
    CHECK(h == &active->device);
    const auto bytes = static_cast<const std::uint8_t*>(t->tx_buffer);
    active->trace.push_back({active->data, {bytes, bytes + t->length / 8}});
    if (++active->phases == active->fail_at) {
        active->epoch = 0;
        return ESP_ERR_TIMEOUT;
    }
    return ESP_OK;
}
int main() {
    CHECK(pager_window.valid() && pager_window.y == 49);
    constexpr auto map = pager_base_map();
    static_assert(map[0].character == 'q' && map[18].character == 'l' && map[21].character == 'z' &&
                  map[27].character == 'm');
    static_assert(map[19].action == meshable::pager_app::Action::select &&
                  map[29].action == meshable::pager_app::Action::erase && map[30].character == ' ');
    static_assert(map[20].action == meshable::pager_app::Action::back &&
                  map[28].action == meshable::pager_app::Action::control_center && !map[39].mapped);
    sdk_spi_stub::polling_hook = send;
    Owner good;
    active = &good;
    IdfPagerPanelStartup start;
    CHECK(start.initialize(good, &good.device) && !good.fault && good.hidden == 1);
    unsigned i = 0;
    for (auto& cmd : panel_commands) {
        CHECK(!good.trace[i].first && good.trace[i].second == std::vector<std::uint8_t>{cmd.code});
        ++i;
        if (cmd.size) {
            CHECK(good.trace[i].first &&
                  good.trace[i].second ==
                      std::vector<std::uint8_t>(cmd.data.begin(), cmd.data.begin() + cmd.size));
            ++i;
        }
    }
    CHECK(i == good.phases && good.delays == 6 && good.elapsed == 900);
    CHECK(!start.initialize(good, &good.device) && good.phases == i);
    for (unsigned phase = 1; phase <= i; ++phase) {
        Owner bad;
        active = &bad;
        bad.fail_at = phase;
        IdfPagerPanelStartup failed;
        CHECK(!failed.initialize(bad, &bad.device) && bad.fault && bad.hidden == 2 &&
              bad.phases == phase);
        CHECK(!failed.initialize(bad, &bad.device) && bad.phases == phase);
    }
    Owner absent;
    active = &absent;
    absent.epoch = 0;
    IdfPagerPanelStartup denied;
    CHECK(!denied.initialize(absent, &absent.device) && !absent.phases);
    return meshable_test::summary("pager_panel_startup");
}
