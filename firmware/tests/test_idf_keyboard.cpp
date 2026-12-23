#include "../native-idf/main/idf_sd_detect.hpp"
#include "../native-idf/main/idf_keyboard.hpp"
#include "../native-idf/main/native_probe.hpp"
#include "../native-idf/main/idf_power.hpp"
#include "prepared_i2c_fixture.hpp"
#include "app/frame.hpp"
#include <cstdlib>
#include <iostream>
#include <initializer_list>
#include "check.hpp"
using namespace meshable;
using namespace dualmesh;
using namespace pager_app;
using native_input::IdfKeyboard;
using Result = IdfKeyboard::Result;
struct Graph {
    native_probe::Adapter mt{Network::meshtastic}, mc{Network::meshcore};
    MessagingService messaging{mt, mc};
    Inbox inbox;
    native_probe::UnattachedPower power;
    pager_monitor::Monitor monitor{power, power};
    Shell shell{messaging, inbox, monitor};
    Controller controls{shell};
    native_probe::Alert alert;
    Runtime runtime{shell, controls, messaging, inbox, alert};
    static pager_input::KeyMap map() {
        pager_input::KeyMap m{};
        m[0] = {true, Action::toggle_saver, 0};
        m[1] = {true, Action::confirm, 0};
        return m;
    }
    pager_input::Events events{controls, map()};
    FakeI2cDevice dev;
    FakePreparedI2c owner;
    IdfKeyboard keys;
    Graph() {
        owner.handles = {&dev, nullptr, nullptr};
        dev.keyboard = true;
        dev.registers[1] = 0x28;
    }
    std::uint64_t time{};
    unsigned sample_calls{}, missing_at{}, backward_at{}, late_at{};
    std::optional<std::uint64_t> sample() {
        ++sample_calls;
        if (sample_calls == missing_at) return {};
        if (sample_calls == backward_at) return 0;
        if (sample_calls == late_at) time += 25;
        return ++time;
    }
    Result step() {
        const auto n = dev.calls;
        auto result = keys.poll_checked([&]() noexcept { return sample(); }, 20);
        if (dev.calls - n > 1) std::abort();
        return result;
    }
    bool init() {
        if (!keys.attach(owner, &dev, events, true)) return false;
        for (int i = 0; i < 4; ++i)
            if (step() != Result::pending) return false;
        return step() == Result::idle;
    }
    void load(std::initializer_list<std::uint8_t> bytes) {
        dev.head = 0;
        dev.count = bytes.size();
        std::copy(bytes.begin(), bytes.end(), dev.fifo.begin());
        dev.registers[2] = 1;
    }
    Result batch() {
        for (unsigned i = 0; i < 16; ++i) {
            auto r = step();
            if (r != Result::pending) return r;
        }
        return Result::pending;
    }
};
int main() {
    {
        Graph g;
        CHECK(g.step() == Result::detached && g.dev.calls == 0);
        CHECK(!g.keys.attach(g.owner, &g.dev, g.events, false));
        CHECK(g.init());
        const bool saver = g.controls.settings().value().saver;
        g.load({0x81, 1});
        for (auto reg : {1, 2, 3, 4, 4, 1}) {
            CHECK(g.step() == Result::pending && g.dev.last_reg == reg &&
                  g.controls.settings().value().saver == saver);
        }
        CHECK(g.step() == Result::delivered && g.dev.last_reg == 2 &&
              g.controls.settings().value().saver != saver && g.dev.count == 0);
        CHECK(g.batch() == Result::idle);
        CHECK(g.controls.settings().value().saver != saver);
        CHECK(g.messaging.activate(Network::meshcore) == Error::none);
        g.controls.sleep();
        // Sleep between batches is allowed; the first press only wakes.
        g.load({0x81, 1});
        CHECK(g.batch() == Result::delivered && g.controls.awake() && !g.events.fault());
        g.load({0x81, 1});
        for (int i = 0; i < 4; ++i)
            CHECK(g.step() == Result::pending);
        g.controls.sleep();
        CHECK(g.step() == Result::fault && g.events.fault());
        g.mc.incoming = true;
        CHECK(g.runtime.tick(1).receive_error == Error::none && g.alert.requests == 1);
    }
    {
        Graph g;
        g.controls.sleep();
        CHECK(g.init());
        const bool saver = g.controls.settings().value().saver;
        g.load({0x81, 1});
        CHECK(g.batch() == Result::delivered && g.controls.awake() &&
              g.controls.settings().value().saver == saver);
        g.load({0x81, 1});
        CHECK(g.batch() == Result::delivered && g.controls.settings().value().saver != saver);
    }
    {
        Graph g;
        CHECK(g.init());
        CHECK(g.step() == Result::pending);
        g.controls.sleep();
        CHECK(g.step() == Result::pending && !g.events.fault());
        CHECK(g.batch() == Result::idle);
        g.load({0x81, 1});
        CHECK(g.batch() == Result::delivered && g.controls.awake());
    }
    {
        Graph g;
        g.dev.registers[1] = 8;
        CHECK(g.keys.attach(g.owner, &g.dev, g.events, true) && g.step() == Result::fault &&
              g.events.fault());
    }
    {
        Graph g;
        g.load({0x81});
        CHECK(g.keys.attach(g.owner, &g.dev, g.events, true) && g.batch() == Result::fault &&
              g.events.fault());
    }
    for (auto bad : {0u, 0x80u, 0xe1u, 0x81u}) {
        Graph g;
        CHECK(g.init());
        const auto saver = g.controls.settings().value().saver;
        g.load({0x81, static_cast<std::uint8_t>(bad)});
        CHECK(g.batch() == Result::fault && g.controls.settings().value().saver == saver &&
              g.events.fault());
    }
    for (unsigned fail = 1; fail <= 7; ++fail) {
        Graph g;
        CHECK(g.init());
        const auto saver = g.controls.settings().value().saver;
        g.load({0x81, 1});
        g.dev.fail_at = g.dev.calls + fail;
        CHECK(g.batch() == Result::fault && g.events.fault() &&
              g.controls.settings().value().saver == saver);
        const auto n = g.dev.calls;
        CHECK(g.step() == Result::fault && g.dev.calls == n);
    }
    {
        Graph g;
        CHECK(g.init());
        const auto saver = g.controls.settings().value().saver;
        g.load({0x81, 1});
        for (int i = 0; i < 6; ++i)
            CHECK(g.step() == Result::pending);
        g.dev.registers[2] = 9;
        CHECK(g.step() == Result::fault && g.controls.settings().value().saver == saver);
    }
    {
        Graph g;
        CHECK(g.init());
        g.load({0x81, 1});
        for (int i = 0; i < 5; ++i)
            CHECK(g.step() == Result::pending);
        g.dev.registers[1] = 8;
        CHECK(g.step() == Result::fault && g.events.fault());
    }
    {
        Graph g;
        CHECK(g.init());
        g.load({0x81, 1});
        for (int i = 0; i < 4; ++i)
            CHECK(g.step() == Result::pending);
        g.events.detent(true);
        CHECK(g.step() == Result::fault && g.events.fault());
    }
    {
        Graph g;
        CHECK(g.init());
        g.dev.count = 11;
        CHECK(g.batch() == Result::fault);
    }
    {
        Graph g;
        CHECK(g.init());
        g.dev.registers[3] = 0x40;
        CHECK(g.batch() == Result::fault);
    }
    {
        Graph g;
        CHECK(g.init());
        g.load({0x81, 1, 0x81, 1, 0x81, 1, 0x81, 1, 0x81, 1});
        CHECK(g.batch() == Result::delivered && g.dev.count == 0);
    }
    {
        Graph g;
        CHECK(g.init());
        g.load({0x81});
        CHECK(g.batch() == Result::delivered);
        g.load({1});
        CHECK(g.batch() == Result::delivered);
        g.keys.invalidate();
        CHECK(g.events.fault() && g.step() == Result::fault);
    }
    // Each pre/post observation can fail; no staged key becomes a UI action.
    for (unsigned phase = 1; phase <= 14; ++phase)
        for (unsigned fault = 0; fault < 3; ++fault) {
            Graph g;
            CHECK(g.init());
            const auto saver = g.controls.settings().value().saver;
            g.load({0x81, 1});
            const auto at = g.sample_calls + phase;
            if (fault == 0)
                g.missing_at = at;
            else if (fault == 1)
                g.backward_at = at;
            else {
                if (phase % 2)
                    continue;  // late completion is measured during I/O, not between polls
                g.late_at = at;
            }
            CHECK(g.batch() == Result::fault && g.events.fault() &&
                  g.controls.settings().value().saver == saver);
            const auto calls = g.dev.calls;
            CHECK(g.step() == Result::fault && g.dev.calls == calls);
            CHECK(g.messaging.activate(Network::meshcore) == Error::none);
            g.mc.incoming = true;
            CHECK(g.runtime.tick(1).receive_error == Error::none && g.alert.requests == 1);
        }
    {
        Graph g;
        CHECK(g.init());
        auto calls = g.dev.calls;
        CHECK(g.keys.poll_checked([&]() noexcept { return g.sample(); }, 0) == Result::fault &&
              g.dev.calls == calls);
    }
    {
        Graph g;
        g.owner.unknown = true;
        CHECK(!g.keys.attach(g.owner, &g.dev, g.events, true));
        g.owner.unknown = false;
        g.owner.epoch = 0;
        CHECK(!g.keys.attach(g.owner, &g.dev, g.events, true) && g.dev.calls == 0);
    }
    for (unsigned phase = 1; phase <= 7; ++phase) {
        Graph g;
        CHECK(g.init());
        const auto saver = g.controls.settings().value().saver;
        g.load({0x81, 1});
        g.owner.change_at = g.dev.calls + phase;
        CHECK(g.batch() == Result::fault && g.events.fault() && g.owner.losses == 1);
        CHECK(g.controls.settings().value().saver == saver);
        const auto n = g.dev.calls;
        g.owner.change_at = 0;
        g.owner.latched = false;
        CHECK(g.step() == Result::fault && g.dev.calls == n);
    }
    {
        Graph g;
        CHECK(g.init());
        const auto n = g.dev.calls;
        ++g.owner.epoch;
        CHECK(g.step() == Result::fault && g.dev.calls == n && g.events.fault());
    }
    {
        // v0.1.239 (review C4): a late read is re-synchronised, never replayed.
        Graph g;
        CHECK(g.init());
        const bool saver = g.controls.settings().value().saver;
        CHECK(!g.keys.resync(g.events));  // only after a fault
        g.load({0x81, 1});
        g.late_at = g.sample_calls + 2;  // the first read returns after 25 ms
        CHECK(g.batch() == Result::fault && g.events.fault());
        CHECK(!g.keys.resync(g.events));  // the events must be re-anchored first
        CHECK(g.events.recover(true) && g.keys.resync(g.events) && g.keys.lenient());
        // What the FIFO still holds was captured before: read and dropped.
        CHECK(g.batch() == Result::idle && g.dev.count == 0 &&
              g.controls.settings().value().saver == saver && !g.events.fault());
        // New input works again.
        g.load({0x81, 1});
        CHECK(g.batch() == Result::delivered && g.controls.settings().value().saver != saver);
        // A release whose press was not seen is dropped, not a fault.
        g.load({0x01});
        CHECK(g.batch() == Result::idle && !g.events.fault());
        // A press of a key already held (a lost release) is still a fault.
        g.load({0x81});
        CHECK(g.batch() == Result::delivered);
        g.load({0x81});
        CHECK(g.batch() == Result::fault && g.events.fault());
    }
    for (unsigned phase = 1; phase <= 3; ++phase) {
        // A lost bus is never re-synchronised.
        Graph g;
        CHECK(g.init());
        g.load({0x81, 1});
        g.owner.change_at = g.dev.calls + phase;
        CHECK(g.batch() == Result::fault && g.events.recover(true) && !g.keys.resync(g.events));
    }
    // Shared-bus loss crosses both existing native adapters and portable
    // runtime/presentation data. Independent synthetic RX/audio still run.
    for (bool sd_first : {false, true}) {
        FakeI2cDevice keyboard, charger, gauge, expander;
        FakePreparedI2c owner;
        owner.handles = {&keyboard, &charger, &gauge, &expander};
        expander.registers[7] = 4;
        native_sd::IdfSdDetect sd(owner, &expander, native_sd::IdfSdDetect::ActiveLevel::low);
        using Presence = native_sd::IdfSdDetect::Presence;
        pager_bus::IdfPower power;
        pager_monitor::Monitor monitor(power, power);
        native_probe::Adapter mt{Network::meshtastic}, mc{Network::meshcore};
        MessagingService messages(mt, mc);
        Inbox inbox;
        Shell shell(messages, inbox, monitor);
        Controller controls(shell);
        native_probe::Alert alert;
        Runtime runtime(shell, controls, messages, inbox, alert);
        pager_input::Events events(controls, Graph::map());
        IdfKeyboard keys;
        keyboard.keyboard = true;
        keyboard.registers[1] = 0x28;
        charger.power_registers = gauge.power_registers = true;
        charger.power_words[pager_power::identity_register] = 2;
        charger.power_words[pager_power::current_register] = pager_power::candidate_code;
        using namespace pager_gauge;
        gauge.power_words[battery_status] = 8;
        gauge.power_words[operation_status] = 0x20;
        gauge.power_words[voltage] = 3900;
        gauge.power_words[temperature] = 2981;
        gauge.power_words[remaining] = 750;
        gauge.power_words[full] = 1500;
        gauge.power_words[soc] = 50;
        gauge.power_words[design_capacity] = 1500;
        CHECK(power.attach(owner, &charger, &gauge) && keys.attach(owner, &keyboard, events, true));
        std::uint64_t time = 0;
        auto step = [&] {
            return keys.poll_checked(
                [&]() noexcept -> std::optional<std::uint64_t> { return ++time; }, 20);
        };
        for (int i = 0; i < 4; ++i) {
            CHECK(step() == Result::pending);
        }
        CHECK(step() == Result::idle);
        for (unsigned i = 0; i < pager_monitor::capture_steps; ++i)
            CHECK(runtime.tick(i).power == (i == pager_monitor::capture_steps - 1
                                                ? pager_monitor::Poll::sampled
                                                : pager_monitor::Poll::sampling));
        Frame frame;
        CHECK(shell.open(Screen::power));
        render_frame(frame, shell, controls, 15);
        CHECK(std::string_view(frame.lines[1].data()).find("Battery 50%") !=
              std::string_view::npos);
        CHECK(sd.sample() == Presence::present);
        keyboard.count = 2;
        keyboard.fifo[0] = 0x81;
        keyboard.fifo[1] = 1;
        keyboard.registers[2] = 1;
        const auto saver = controls.settings().value().saver;
        if (sd_first) {
            owner.change_at = owner.calls() + 3;
            CHECK(sd.sample() == Presence::unknown && sd.faulted());
        } else {
            owner.change_at = owner.calls() + 4;
            for (int i = 0; i < 3; ++i) {
                CHECK(step() == Result::pending);
            }
        }
        CHECK(step() == Result::fault && events.fault() &&
              controls.settings().value().saver == saver);
        const auto sd_calls = expander.calls;
        CHECK(sd.sample() == Presence::unknown && sd.faulted() && expander.calls == sd_calls &&
              owner.losses == 1);
        const auto n = owner.calls();
        render_frame(frame, shell, controls, 16);
        CHECK(std::string_view(frame.lines[1].data()).find("Battery unknown") !=
              std::string_view::npos);
        CHECK(std::string_view(frame.lines[3].data()) ==
              "Power transport unavailable; battery unknown");
        CHECK(messages.activate(Network::meshcore) == dualmesh::Error::none);
        controls.sleep();
        mc.incoming = true;
        const auto result = runtime.tick(17);
        CHECK(result.power == pager_monitor::Poll::unavailable && result.local_clock_valid &&
              result.receive_error == dualmesh::Error::none && alert.requests == 1 &&
              owner.calls() == n);
    }
    std::cout
        << "Keyboard FIFO tests: detached, clean startup, verified dispatch, wake, "
           "config/status, invalid/duplicate edges, all 7 read faults, stale input, full "
           "FIFO, split edges, recovery inhibition and re-synchronisation without replay passed\n";
    return meshable_test::summary("idf_keyboard");
}
