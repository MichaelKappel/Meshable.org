#include "../native-idf/main/idf_board_review.hpp"
#include "prepared_i2c_fixture.hpp"
#include <cstdlib>
#include <iostream>
#include "check.hpp"
using namespace meshable;
using namespace native_board;
using State = IdfBoardReview::State;
using Reason = IdfBoardReview::Reason;
using Level = native_sd::IdfSdDetect::ActiveLevel;
struct Clock final : pager_bus::SpiClock {
    std::uint64_t t{};
    bool lost{};
    std::optional<std::uint64_t> micros() noexcept override {
        return lost ? std::nullopt : std::optional<std::uint64_t>{t};
    }
};
struct Review final : ReviewOwner {
    ReviewEvidence e{17, 1, true, true, true, true, true, true};
    unsigned latches{};
    FakePreparedI2c* i2c{};
    unsigned cut{};
    ReviewEvidence snapshot() noexcept override {
        auto v = e;
        if (cut && i2c->calls() >= cut) ++v.epoch;
        return v;
    }
    void latch_recovery() noexcept override { ++latches; }
};
struct Radio final : native_radio::PreparedRadioOwner {
    FakeSpiDevice dev;
    std::uint64_t epoch{1};
    bool allowed{true};
    unsigned reads{};
    bool busy_value{}, lose_on_busy{};
    native_radio::PreparedRadioConditions snapshot() noexcept override {
        return {&dev, 17, epoch, allowed, true, true, true, true, true, true};
    }
    std::optional<bool> busy() noexcept override {
        ++reads;
        if (lose_on_busy) ++epoch;
        return busy_value;
    }
};
struct Graph {
    FakeI2cDevice charger, gauge, expander;
    FakePreparedI2c i2c;
    Review owner;
    Radio radio;
    Clock clock;
    pager_bus::SpiGate gate;
    IdfBoardReview board{owner, i2c,        &charger, &gauge, &expander, Level::high,
                         radio, &radio.dev, gate,     clock,  17};
    const std::uint8_t version[5]{0x9a, 0x22, 3, 1, 4};
    Graph() {
        i2c.handles = {&charger, &gauge, &expander, nullptr};
        owner.i2c = &i2c;
        charger.power_registers = gauge.power_registers = true;
        charger.power_words[pager_power::identity_register] = 2;
        charger.power_words[pager_power::current_register] = pager_power::candidate_code;
        using namespace pager_gauge;
        gauge.power_words[battery_status] = 8;
        gauge.power_words[operation_status] = 0x20;
        gauge.power_words[voltage] = 3900;
        gauge.power_words[current] = 0xff9c;
        gauge.power_words[temperature] = 2981;
        gauge.power_words[remaining] = 750;
        gauge.power_words[full] = 1500;
        gauge.power_words[soc] = 50;
        gauge.power_words[design_capacity] = 1500;
        gauge.power_words[time_empty] = 420;
        gauge.power_words[time_full] = 0xffff;
        expander.registers[7] = pager_board::sd_detect.mask();
        expander.registers[1] = pager_board::sd_detect.mask();
        radio.dev.ready = true;
        radio.dev.response = version;
        radio.dev.response_size = sizeof(version);
    }
    State step() {
        ++clock.t;
        return board.step();
    }
    State run() {
        for (unsigned n = 0; n < 30; ++n) {
            const auto r = step();
            if (r == State::complete || r == State::fault || r == State::blocked) return r;
        }
        return board.state();
    }
    unsigned calls() { return i2c.calls(); }
};
int main() {
    {
        IdfBoardReview d;
        CHECK(!d.start(100) && d.step() == State::detached && !d.observation());
    }
    for (unsigned which = 0; which < 8; ++which) {
        Graph g;
        auto& e = g.owner.e;
        switch (which) {
            case 0:
                e.exact_board_reviewed = false;
                break;
            case 1:
                e.preboot_power_safe = false;
                break;
            case 2:
                e.recovery_reviewed = false;
                break;
            case 3:
                e.isolated_rf = false;
                break;
            case 4:
                e.exclusive_dispatcher = false;
                break;
            case 5:
                e.observation_authorized = false;
                break;
            case 6:
                e.generation = 18;
                break;
            case 7:
                e.epoch = 0;
                break;
        }
        CHECK(!g.board.start(1000) && g.board.state() == State::blocked && g.calls() == 0 &&
              g.radio.dev.queues == 0 && g.owner.latches == 0);
        e = {17, 1, true, true, true, true, true, true};
        CHECK(!g.board.start(1000));
    }
    {
        Graph g;
        CHECK(g.board.start(1000));
        for (unsigned i = 0; i < 3; ++i) {
            CHECK(!g.board.observation());
            g.step();
        }
        CHECK(g.board.state() == State::gauge && g.calls() == 3 && g.radio.dev.queues == 0);
        for (unsigned i = 0; i < pager_gauge::Capture::steps; ++i) {
            g.step();
        }
        CHECK(g.board.state() == State::sd_detect && g.calls() == 3 + pager_gauge::Capture::steps);
        for (unsigned i = 0; i < 4; ++i) {
            CHECK(g.step() == State::sd_detect &&
                  g.calls() == 4 + pager_gauge::Capture::steps + i && !g.board.observation());
        }
        CHECK(g.step() == State::radio_version && g.calls() == 8 + pager_gauge::Capture::steps &&
              g.radio.dev.queues == 0);
        CHECK(g.step() == State::radio_version && g.radio.dev.queues == 1);
        const auto* cmd = static_cast<const std::uint8_t*>(g.radio.dev.pending->tx_buffer);
        CHECK(g.radio.dev.pending->length == 16 && cmd[0] == 1 && cmd[1] == 1);
        CHECK(g.run() == State::complete && g.radio.dev.queues == 2 && g.radio.dev.polls == 2);
        const auto o = g.board.observation();
        CHECK(o && o->battery.percent == 50 &&
              o->card == native_sd::IdfSdDetect::Presence::present && o->radio.type == 3 &&
              o->radio.firmware == 0x0104);
        CHECK(!g.board.start(1000));
        ++g.owner.e.epoch;
        CHECK(!g.board.observation() && g.board.state() == State::fault && g.owner.latches == 1 &&
              g.gate.faulted());
    }
    // External review revocation at every I2C transfer; no partial publication or later reads.
    for (unsigned cut = 1; cut <= 8 + pager_gauge::Capture::steps; ++cut) {
        Graph g;
        g.owner.cut = cut;
        CHECK(g.board.start(1000));
        CHECK(g.run() == State::fault && g.calls() == cut && g.radio.dev.queues == 0 &&
              !g.board.observation());
        g.owner.cut = 0;
        g.i2c.latched = false;
        CHECK(g.step() == State::fault && !g.board.start(1000) && g.calls() == cut &&
              g.owner.latches == 1);
    }
    // Unexpected charger state blocks before the gauge, detector or radio.
    for (unsigned which = 0; which < 3; ++which) {
        Graph g;
        const unsigned regs[]{pager_power::identity_register, pager_power::control_register,
                              pager_power::current_register};
        g.charger.power_words[regs[which]] = 0xff;
        CHECK(g.board.start(1000) && g.run() == State::fault &&
              g.board.reason() == Reason::charger && g.calls() == which + 1 &&
              g.radio.dev.queues == 0);
    }
    {
        Graph g;
        g.gauge.power_words[pager_gauge::battery_status] = 0x408;
        CHECK(g.board.start(1000) && g.run() == State::fault && g.board.reason() == Reason::gauge &&
              g.calls() == 3 + pager_gauge::Capture::steps && g.radio.dev.queues == 0);
    }
    {
        Graph g;
        g.expander.registers[7] = 0;
        CHECK(g.board.start(1000) && g.run() == State::fault &&
              g.board.reason() == Reason::sd_detect && g.radio.dev.queues == 0);
    }
    {
        Graph g;
        g.expander.registers[1] = 0;
        CHECK(g.board.start(1000) && g.run() == State::complete &&
              g.board.observation()->card == native_sd::IdfSdDetect::Presence::absent);
    }
    {
        Graph g;
        CHECK(g.board.start(1000));
        ++g.i2c.epoch;
        CHECK(g.step() == State::fault && g.calls() == 0);
    }
    {
        Graph g;
        CHECK(g.board.start(1000));
        g.clock.lost = true;
        CHECK(g.step() == State::fault && g.board.reason() == Reason::clock && g.calls() == 0);
    }
    {
        Graph g;
        CHECK(g.board.start(10));
        g.clock.t = 10;
        CHECK(g.step() == State::fault && g.calls() == 0);
    }
    {
        Graph g;
        CHECK(g.board.start(1000));
        while (g.board.state() != State::radio_version)
            g.step();
        g.radio.lose_on_busy = true;
        CHECK(g.step() == State::fault && g.radio.dev.queues == 0);
    }
    {
        Graph g;
        CHECK(g.board.start(1000));
        while (g.board.state() != State::radio_version)
            g.step();
        g.radio.dev.ready = false;
        CHECK(g.step() == State::radio_version && g.board.queued());
        ++g.owner.e.epoch;
        CHECK(g.step() == State::fault && g.board.queued() && g.radio.dev.queues == 1 &&
              !g.board.observation());
        g.radio.dev.ready = true;
        CHECK(g.step() == State::fault && !g.board.queued() && g.radio.dev.queues == 1 &&
              g.owner.latches == 1);
    }
    {
        Graph g;
        CHECK(g.board.start(1000));
        g.board.abandon();
        CHECK(g.board.state() == State::fault && g.calls() == 0 && !g.board.start(1000));
    }
    {
        Graph g;
        const std::uint8_t other[5]{0x9a, 0x22, 2, 1, 4};
        g.radio.dev.response = other;
        CHECK(g.board.start(1000) && g.run() == State::fault && !g.board.observation());
    }
    CHECK(sdk_bus_stub::starts == 0 && sdk_bus_stub::frees == 0 &&
          sdk_spi_stub::polling_calls == 0);
    std::cout << "Board review: exact externally reviewed window, complete read-only SDK-double "
                 "capture, every I2C revocation boundary, no replay or unsafe publication\n";
    return meshable_test::summary("idf_board_review");
}
