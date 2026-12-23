#include "../native-idf/main/idf_spi.hpp"
#include "../native-idf/main/idf_lr1121_probe.hpp"
#include "../native-idf/main/idf_panel.hpp"
#include "display/gated_panel.hpp"
#include "../native-idf/main/native_probe.hpp"
#include <cstdlib>
#include <vector>
#include <iostream>
#include "check.hpp"
using namespace meshable::pager_bus;
using namespace meshable::native_display;
using namespace meshable::pager_display;
struct PanelOwner final : PreparedPanelOwner {
    FakeSpiDevice dev;
    bool allowed = true, lit = false, dc = false;
    unsigned level = 0, dc_calls = 0, fail_dc = 0;
    std::uint64_t epoch = 1;
    bool change_on_light{}, change_on_level{};
    std::optional<std::uint64_t> continuity_epoch(spi_device_handle_t h) noexcept override {
        return allowed && h == &dev ? std::optional<std::uint64_t>(epoch) : std::nullopt;
    }
    bool data_mode(bool data) noexcept override {
        ++dc_calls;
        dc = data;
        return dc_calls != fail_dc;
    }
    bool light_visible(bool on) noexcept override {
        lit = on;
        if (on && change_on_light) ++epoch;
        return true;
    }
    bool light_level(unsigned p) noexcept override {
        level = p;
        if (change_on_level) ++epoch;
        return true;
    }
};
struct Clock final : PanelClock {
    std::uint64_t t{};
    unsigned calls{}, cut{}, kind{};
    std::optional<std::uint64_t> micros() noexcept override {
        ++calls;
        if (calls == cut) {
            if (kind == 0) return {};
            if (kind == 1) return t - 2;
            if (kind == 3) return UINT64_MAX;
            t += 200;
        }
        return t++;
    }
};
struct Transfer {
    bool data;
    std::vector<std::uint8_t> bytes;
};
static PanelOwner* active{};
static std::vector<Transfer> transfers;
static unsigned fail_at{}, lose_at{}, epoch_at{};
static esp_err_t panel_transfer(spi_device_handle_t h, spi_transaction_t* t) {
    if (h != &active->dev || !t->tx_buffer || !t->length || t->length % 8 || t->rx_buffer ||
        t->rxlength)
        return ESP_ERR_INVALID_STATE;
    auto* data = static_cast<const std::uint8_t*>(t->tx_buffer);
    transfers.push_back({active->dc, {data, data + t->length / 8}});
    if (transfers.size() == lose_at) active->allowed = false;
    if (transfers.size() == epoch_at) ++active->epoch;
    return transfers.size() == fail_at ? ESP_ERR_TIMEOUT : ESP_OK;
}
static int check_panel() {
    sdk_spi_stub::polling_hook = panel_transfer;
    Strip pixels{};
    pixels[0] = 0xf800;
    pixels[1] = 0x07e0;
    pixels[2] = 0x001f;
    pixels.back() = 0xabcd;
    PanelOwner owner;
    active = &owner;
    SpiGate gate;
    Clock clock;
    IdfPanel port(owner, &owner.dev, {0, 49, 480, 320}, gate, clock);
    GatedPanel panel(port, gate, clock, 100);
    CHECK(panel.visible(false) && panel.brightness(75) && owner.level == 75 && !owner.lit);
    gate.radio_pending(true);
    CHECK(panel.write(0, 4, pixels.data()) == PixelWrite::deferred && transfers.empty() &&
          !port.faulted());
    gate.radio_pending(false);
    CHECK(panel.write(0, 4, pixels.data()) == PixelWrite::complete && gate.may_suspend() &&
          transfers.size() == 6);
    const std::vector<Transfer> expected{{false, {0x2a}},
                                         {true, {0, 0, 1, 0xdf}},
                                         {false, {0x2b}},
                                         {true, {0, 49, 0, 52}},
                                         {false, {0x2c}}};
    for (unsigned i = 0; i < expected.size(); ++i)
        CHECK(transfers[i].data == expected[i].data && transfers[i].bytes == expected[i].bytes);
    CHECK(transfers[5].data && transfers[5].bytes.size() == 3840);
    for (std::size_t i = 0; i < pixels.size(); ++i)
        CHECK(transfers[5].bytes[2 * i] == (pixels[i] >> 8) &&
              transfers[5].bytes[2 * i + 1] == (pixels[i] & 255));
    transfers.clear();
    CHECK(panel.write(220, 2, pixels.data()) == PixelWrite::complete && transfers.size() == 6 &&
          transfers.back().bytes.size() == 1920);
    const std::vector<std::uint8_t> final_range{1, 13, 1, 14};
    CHECK(transfers[3].bytes == final_range);
    CHECK(panel.visible(true) && owner.lit);
    // End-to-end logical frame -> presenter -> shared gate -> SDK-double wire.
    {
        PanelOwner o;
        active = &o;
        SpiGate g;
        Clock c;
        IdfPanel p(o, &o.dev, {0, 49, 480, 320}, g, c);
        GatedPanel gp(p, g, c, 100);
        Presenter presenter(gp);
        meshable::pager_app::Frame frame{};
        frame.brightness = 75;
        frame.lines[0][0] = 'A';
        frame.lines[3][0] = '>';
        frame.lines[3][1] = 'Z';
        frame.focused[3] = true;
        transfers.clear();
        for (unsigned i = 0; i < Presenter::full_refresh_writes + 1; ++i)
            CHECK(presenter.service(frame));
        CHECK(o.lit && presenter.visible() &&
              transfers.size() == Presenter::full_refresh_writes * 6);
        for (std::size_t i = 0; i < transfers.size(); i += 6) {
            const auto& range = transfers[i + 3].bytes;
            CHECK(range.size() == 4);
            auto y = (static_cast<unsigned>(range[0]) * 256 + range[1]) - 49;
            auto end = (static_cast<unsigned>(range[2]) * 256 + range[3]) - 49;
            CHECK(y <= end && end < meshable::pager_app::Frame::height);
            const auto& data = transfers[i + 5].bytes;
            CHECK(data.size() == (end - y + 1) * meshable::pager_app::Frame::width * 2);
            Tile tile{};
            if (y < frame.rows * 16)
                raster(frame.lines[y / 16], y / 16, tile, frame.focused[y / 16]);
            else
                raster_footer(y, end - y + 1, tile.data());
            const auto offset = y < frame.rows * 16 ? (y % 16) * frame.width : 0;
            for (std::size_t j = 0; j < data.size() / 2; ++j)
                CHECK((static_cast<unsigned>(data[2 * j]) * 256 + data[2 * j + 1]) ==
                      tile[offset + j]);
        }
        transfers.clear();
        frame.blank = true;
        CHECK(presenter.service(frame) && !o.lit && transfers.empty());
        frame.blank = false;
        g.radio_pending(true);
        CHECK(presenter.service(frame) && transfers.empty() && !o.lit);
        g.radio_pending(false);
        for (unsigned i = 0; i < Presenter::full_refresh_writes + 1; ++i)
            CHECK(presenter.service(frame));
        CHECK(o.lit && transfers.size() == Presenter::full_refresh_writes * 6);
        g.inhibit();
        const auto count = transfers.size();
        CHECK(!presenter.service(frame) && presenter.fault() && !o.lit &&
              transfers.size() == count);
    }
    // Each command/data phase has independent transport, D/C and authority-loss injection.
    for (unsigned kind = 0; kind < 3; ++kind)
        for (unsigned cut = 1; cut <= 6; ++cut) {
            PanelOwner o;
            active = &o;
            SpiGate g;
            Clock c;
            IdfPanel p(o, &o.dev, {0, 49, 480, 320}, g, c);
            GatedPanel gp(p, g, c, 100);
            transfers.clear();
            fail_at = kind == 0 ? cut : 0;
            lose_at = kind == 1 ? cut : 0;
            o.fail_dc = kind == 2 ? cut : 0;
            CHECK(gp.write(0, 4, pixels.data()) == PixelWrite::fault && p.faulted() &&
                  g.faulted() && g.busy());
            const auto n = transfers.size();
            CHECK(n == cut - (kind == 2 ? 1 : 0));
            CHECK(gp.write(0, 4, pixels.data()) == PixelWrite::fault && transfers.size() == n);
            CHECK(gp.visible(false) && !o.lit && !gp.visible(true));
        }
    fail_at = lose_at = 0;
    // One outer preflight, three observations per command/data phase, then
    // outer release. Missing/backward/late samples must stop further phases.
    for (unsigned kind = 0; kind < 4; ++kind)
        for (unsigned cut = 2; cut <= 20; ++cut) {
            PanelOwner o;
            active = &o;
            SpiGate g;
            Clock c;
            c.t = 100;
            c.cut = cut;
            c.kind = kind;
            IdfPanel p(o, &o.dev, {0, 49, 480, 320}, g, c);
            GatedPanel gp(p, g, c, 100);
            transfers.clear();
            CHECK(gp.write(0, 4, pixels.data()) == PixelWrite::fault && g.faulted());
            const unsigned expected = cut == 20 ? 6 : (cut - 2) / 3 + ((cut - 2) % 3 == 2 ? 1 : 0);
            CHECK(transfers.size() == expected);
            CHECK(!gp.visible(true) && !gp.brightness(75) && gp.visible(false) && !o.lit);
            CHECK(gp.write(0, 4, pixels.data()) == PixelWrite::fault &&
                  transfers.size() == expected);
        }
    // Same-handle restoration cannot reuse a cached panel frame. Check every
    // transfer boundary plus independently controlled backlight operations.
    for (unsigned cut = 1; cut <= 6; ++cut) {
        PanelOwner o;
        active = &o;
        SpiGate g;
        Clock c;
        IdfPanel p(o, &o.dev, {0, 49, 480, 320}, g, c);
        GatedPanel gp(p, g, c, 100);
        transfers.clear();
        epoch_at = cut;
        CHECK(gp.write(0, 4, pixels.data()) == PixelWrite::fault && g.faulted() && p.faulted() &&
              transfers.size() == cut);
        CHECK(!gp.visible(true) && gp.visible(false) && !o.lit);
    }
    epoch_at = 0;
    for (unsigned kind = 0; kind < 3; ++kind) {
        PanelOwner o;
        active = &o;
        SpiGate g;
        Clock c;
        IdfPanel p(o, &o.dev, {0, 49, 480, 320}, g, c);
        GatedPanel gp(p, g, c, 100);
        Presenter presenter(gp);
        meshable::pager_app::Frame frame{};
        frame.brightness = 75;
        transfers.clear();
        for (unsigned i = 0; i < Presenter::full_refresh_writes + 1; ++i)
            CHECK(presenter.service(frame));
        CHECK(o.lit);
        const auto count = transfers.size();
        if (kind == 0) {
            ++o.epoch;
            CHECK(!presenter.service(frame) && presenter.fault());
        }
        if (kind == 1) {
            o.change_on_light = true;
            CHECK(!gp.visible(true));
        }
        if (kind == 2) {
            o.change_on_level = true;
            CHECK(!gp.brightness(80));
        }
        CHECK(g.faulted() && p.faulted() && !o.lit && transfers.size() == count &&
              !gp.visible(true));
    }
    {
        PanelOwner o;
        active = &o;
        o.epoch = 0;
        SpiGate g;
        Clock c;
        IdfPanel p(o, &o.dev, {0, 49, 480, 320}, g, c);
        GatedPanel gp(p, g, c, 100);
        transfers.clear();
        CHECK(gp.write(0, 4, pixels.data()) == PixelWrite::fault && g.faulted() &&
              transfers.empty());
    }
    // A configured port is not itself authority to transmit.
    {
        PanelOwner o;
        active = &o;
        SpiGate g;
        Clock c;
        IdfPanel p(o, &o.dev, {0, 49, 480, 320}, g, c);
        transfers.clear();
        CHECK(p.write(0, 4, pixels.data()) == PixelWrite::fault && g.faulted() &&
              transfers.empty());
    }
    fail_at = lose_at = 0;
    transfers.clear();
    PanelOwner o;
    active = &o;
    for (auto w :
         {PanelWindow{1, 0, 480, 320}, PanelWindow{0, 99, 480, 320}, PanelWindow{0, 0, 0, 0}}) {
        SpiGate g;
        Clock c;
        IdfPanel p(o, &o.dev, w, g, c);
        CHECK(p.write(0, 1, pixels.data()) == PixelWrite::fault && transfers.empty());
    }
    IdfPanel detached;
    CHECK(detached.write(0, 1, pixels.data()) == PixelWrite::fault && transfers.empty() &&
          !detached.visible(false));
    sdk_spi_stub::polling_hook = nullptr;
    return EXIT_SUCCESS;
}
using namespace meshable::native_radio;
struct RadioOwner final : PreparedRadioOwner {
    FakeSpiDevice dev;
    bool allowed = true;
    std::optional<bool> busy_value = false;
    unsigned reads{}, snapshots{}, change_at{};
    std::uint64_t generation = 17, epoch = 1;
    unsigned invalid_condition{};
    bool change_on_busy{};
    PreparedRadioConditions snapshot() noexcept override {
        if (++snapshots == change_at) ++epoch;
        return {invalid_condition == 1 ? nullptr : &dev,
                generation,
                invalid_condition == 2 ? 0 : epoch,
                invalid_condition != 3 && allowed,
                invalid_condition != 4,
                invalid_condition != 5,
                invalid_condition != 6,
                invalid_condition != 7,
                invalid_condition != 8,
                invalid_condition != 9};
    }
    std::optional<bool> busy() noexcept override {
        ++reads;
        if (change_on_busy) ++epoch;
        return busy_value;
    }
};
static int check_radio_probe() {
    using State = IdfLr1121Probe::State;
    const std::uint8_t version[] = {0x9a, 0x22, 3, 1, 4};
    {
        RadioOwner o;
        SpiGate g;
        Clock c;
        IdfLr1121Probe p(o, &o.dev, g, c, 17);
        CHECK(!p.start(0) && !p.version() && p.state() == State::ready);
        const auto display = g.begin(SpiClient::display, 1, 1, 0, 100);
        CHECK(display.id && !p.start(1000));
        CHECK(g.complete(display, true, 0));
        CHECK(p.start(1000) && !g.may_suspend() && !g.reserve_sd(99) && !g.reserve_radio());
        PanelOwner display_owner;
        active = &display_owner;
        IdfPanel panel_port(display_owner, &display_owner.dev, {0, 49, 480, 320}, g, c);
        GatedPanel panel(panel_port, g, c, 100);
        Strip pixels{};
        sdk_spi_stub::polling_hook = panel_transfer;
        transfers.clear();
        o.busy_value = true;
        for (int i = 0; i < 3; ++i)
            CHECK(p.step() == State::wait_command && !o.dev.queues);
        CHECK(panel.write(0, 4, pixels.data()) == PixelWrite::deferred && transfers.empty());
        CHECK(!g.begin(SpiClient::display, 1, 1, c.t, 100).id &&
              !g.begin(SpiClient::radio, 1, 1, c.t, 100).id);
        o.busy_value = false;
        CHECK(p.step() == State::command && o.dev.queues == 1);
        const auto* cmd = static_cast<const std::uint8_t*>(o.dev.pending->tx_buffer);
        CHECK(o.dev.pending->length == 16 && cmd[0] == 1 && cmd[1] == 1);
        CHECK(p.step() == State::command && !p.version());
        o.dev.ready = true;
        CHECK(p.step() == State::wait_response && !g.busy() && !g.may_suspend() && !p.version());
        o.busy_value = true;
        CHECK(p.step() == State::wait_response && o.dev.queues == 1);
        CHECK(panel.write(0, 4, pixels.data()) == PixelWrite::deferred && transfers.empty());
        CHECK(!g.begin(SpiClient::sd, 1, 1, c.t, 100).id && !g.reserve_sd(12));
        o.busy_value = false;
        CHECK(p.step() == State::response && o.dev.queues == 2);
        const auto* tx = static_cast<const std::uint8_t*>(o.dev.pending->tx_buffer);
        CHECK(o.dev.pending->length == 40);
        for (unsigned i = 0; i < 5; ++i)
            CHECK(tx[i] == 0);
        o.dev.response = version;
        o.dev.response_size = sizeof(version);
        CHECK(p.step() == State::complete && g.may_suspend() && !p.queued());
        const auto v = p.version();
        CHECK(v && v->hardware == 0x22 && v->type == 3 && v->firmware == 0x0104);
        CHECK(!p.start(1000) && p.step() == State::complete && o.dev.queues == 2);
        CHECK(panel.write(0, 4, pixels.data()) == PixelWrite::complete && transfers.size() == 6);
        sdk_spi_stub::polling_hook = nullptr;
    }
    // Explicit second inspection: raw status/IRQ, then GetErrors. Publish
    // the pair only after the last exact descriptor and release.
    for (unsigned fault = 0; fault <= 6; ++fault) {
        RadioOwner o;
        SpiGate g;
        Clock c;
        IdfLr1121Probe p(o, &o.dev, g, c, 17);
        CHECK(!p.start_diagnostics(1000));
        CHECK(p.start(1000));
        o.dev.ready = true;
        o.dev.response = version;
        o.dev.response_size = sizeof(version);
        for (unsigned i = 0; i < 4; ++i)
            p.step();
        CHECK(p.version() && !p.status_errors() && p.start_diagnostics(1000));
        const std::uint8_t status[]{0x42, 0x53, 0x81, 0x23, 0x45, 0x67}, errors[]{0xaa, 0x12, 0x34};
        const State expected[]{State::status,         State::wait_errors,
                               State::errors,         State::wait_error_response,
                               State::error_response, State::complete};
        for (unsigned i = 0; i < 6; ++i) {
            if (fault == i + 1) {
                o.allowed = false;
                CHECK(p.step() == State::fault && !p.status_errors() && !p.version() &&
                      g.faulted());
                p.step();
                CHECK(!p.queued());
                break;
            }
            if (i == 1) {
                o.dev.response = status;
                o.dev.response_size = sizeof(status);
            }
            if (i == 5) {
                o.dev.response = errors;
                o.dev.response_size = sizeof(errors);
            }
            CHECK(p.step() == expected[i]);
            if (i == 0 || i == 2 || i == 4) {
                const auto* tx = static_cast<const std::uint8_t*>(o.dev.pending->tx_buffer);
                CHECK(o.dev.pending->length == (i == 0 ? 48u : (i == 2 ? 16u : 24u)));
                if (i == 2)
                    CHECK(tx[0] == 1 && tx[1] == 0x0d);
                else
                    for (unsigned k = 0; k < (i == 0 ? 6u : 3u); ++k)
                        CHECK(tx[k] == 0);
            }
            if (i < 5) CHECK(!p.status_errors() && !g.may_suspend());
        }
        if (!fault) {
            const auto d = p.status_errors();
            CHECK(d && d->stat1 == 0x42 && d->stat2 == 0x53 && d->irq == 0x81234567 &&
                  d->errors == 0x1234 && p.version() && g.may_suspend() &&
                  !p.start_diagnostics(1000));
        }
    }
    // Faults during BUSY wait, accepted command, between phases, accepted response.
    for (unsigned stage = 0; stage < 4; ++stage)
        for (unsigned kind = 0; kind < 4; ++kind) {
            RadioOwner o;
            SpiGate g;
            Clock c;
            c.t = 100;
            IdfLr1121Probe p(o, &o.dev, g, c, 17);
            CHECK(p.start(1000));
            if (stage >= 1) CHECK(p.step() == State::command);
            if (stage >= 2) {
                o.dev.ready = true;
                CHECK(p.step() == State::wait_response);
            }
            if (stage >= 3) CHECK(p.step() == State::response);
            if (kind == 0)
                o.allowed = false;
            else if (kind == 1) {
                c.cut = c.calls + 1;
                c.kind = 0;
            } else if (kind == 2) {
                c.cut = c.calls + 1;
                c.kind = 1;
            } else
                c.t += 1001;
            o.dev.ready = false;
            const auto n = o.dev.queues;
            CHECK(p.step() == State::fault && g.faulted() && !p.version() && o.dev.queues == n);
            o.dev.ready = true;
            CHECK(p.step() == State::fault && !p.queued() && !o.dev.pending && !p.version() &&
                  !g.may_suspend());
            CHECK(!p.start(1000) && o.dev.queues == n);
        }
    {
        RadioOwner o;
        SpiGate g;
        Clock c;
        IdfLr1121Probe p(o, &o.dev, g, c, 17);
        CHECK(p.start(100));
        o.busy_value.reset();
        CHECK(p.step() == State::fault && !o.dev.queues);
    }
    {
        RadioOwner o;
        SpiGate g;
        Clock c;
        IdfLr1121Probe p(o, &o.dev, g, c, 17);
        CHECK(p.start(100));
        o.dev.queue_error = ESP_ERR_TIMEOUT;
        CHECK(p.step() == State::fault && !p.queued() && g.busy());
        const auto n = o.dev.polls;
        CHECK(p.step() == State::fault && o.dev.polls == n);
    }
    {
        RadioOwner o;
        SpiGate g;
        Clock c;
        IdfLr1121Probe p(o, &o.dev, g, c, 17);
        CHECK(p.start(1000) && p.step() == State::command);
        o.dev.ready = true;
        o.dev.wrong_descriptor = true;
        CHECK(p.step() == State::fault && p.queued() && g.busy());
        o.dev.wrong_descriptor = false;
        CHECK(p.step() == State::fault && !p.queued() && !g.busy() && !p.version());
    }
    {
        RadioOwner o;
        SpiGate g;
        Clock c;
        IdfLr1121Probe p(o, &o.dev, g, c, 17);
        CHECK(p.start(1000) && p.step() == State::command);
        o.dev.ready = true;
        CHECK(p.step() == State::wait_response && p.step() == State::response);
        CHECK(p.step() == State::incompatible && !p.version() && g.may_suspend());
    }
    // A fresh transport sample beyond the absolute deadline must not queue.
    {
        SpiGate g;
        Clock c;
        c.t = 100;
        FakeSpiDevice d;
        IdfSpi t;
        std::uint8_t tx = 0;
        const auto lease = g.reserve_radio();
        CHECK(lease &&
              t.start(g, SpiClient::radio, &d, &tx, 1, c, 100, lease, 100) ==
                  IdfSpi::Result::fault &&
              !d.queues && !t.queued());
    }
    // Exhaustively inject a clock fault at each observation in a clean two-phase
    // operation. A pending accepted descriptor may drain, never publish.
    unsigned observations = 0;
    {
        RadioOwner o;
        SpiGate g;
        Clock c;
        c.t = 100;
        IdfLr1121Probe p(o, &o.dev, g, c, 17);
        CHECK(p.start(1000));
        o.dev.ready = true;
        o.dev.response = version;
        o.dev.response_size = sizeof(version);
        for (unsigned i = 0; i < 4; ++i)
            p.step();
        CHECK(p.state() == State::complete);
        observations = c.calls;
    }
    for (unsigned kind = 0; kind < 4; ++kind)
        for (unsigned cut = 1; cut <= observations; ++cut) {
            RadioOwner o;
            SpiGate g;
            Clock c;
            c.t = 100;
            c.cut = cut;
            c.kind = kind;
            IdfLr1121Probe p(o, &o.dev, g, c, 17);
            o.dev.ready = true;
            o.dev.response = version;
            o.dev.response_size = sizeof(version);
            // A late first observation sets the initial baseline, not a missed deadline.
            if (cut == 1 && (kind == 1 || kind == 2)) continue;
            if (kind == 2) c.t = 950;  // the test clock's late jump is 200 us; use 100 us budget
            (void)p.start(kind == 2 ? 100 : 1000);
            for (unsigned i = 0; i < 6; ++i)
                p.step();
            CHECK(p.state() == State::fault && !p.version() && g.faulted() && !p.queued() &&
                  !o.dev.pending);
        }
    // Explicit retirement is terminal. No SDK result lookup for unaccepted
    // submissions, and no hidden reactivation after clean or interrupted close.
    {
        RadioOwner o;
        SpiGate g;
        Clock c;
        IdfLr1121Probe p(o, &o.dev, g, c, 17);
        CHECK(p.retire() && p.retire() && p.step() == State::retired && g.may_suspend());
        CHECK(!p.start(1000) && !p.start_diagnostics(1000) && !p.version() && !o.dev.queues &&
              !o.dev.polls);
    }
    for (unsigned stage = 0; stage < 4; ++stage) {
        RadioOwner o;
        SpiGate g;
        Clock c;
        IdfLr1121Probe p(o, &o.dev, g, c, 17);
        CHECK(p.start(1000));
        if (stage >= 1) CHECK(p.step() == State::command);
        if (stage >= 2) {
            o.dev.ready = true;
            CHECK(p.step() == State::wait_response);
        }
        if (stage >= 3) CHECK(p.step() == State::response);
        const auto queues = o.dev.queues;
        const auto polls = o.dev.polls;
        CHECK(!p.retire() && p.state() == State::fault && g.faulted() && !g.may_suspend() &&
              !p.version());
        CHECK(o.dev.queues == queues && o.dev.polls == polls && !p.start(1000));
        o.dev.ready = true;
        CHECK(p.step() == State::fault && !p.queued() && !o.dev.pending);
        CHECK(o.dev.queues == queues &&
              o.dev.polls == polls + ((stage == 1 || stage == 3) ? 1u : 0u));
    }
    // Serviced owner loss after release revokes the cached observation. Clean
    // retirement clears the observation without unnecessarily faulting the bus.
    for (unsigned kind = 0; kind < 5; ++kind) {
        RadioOwner o;
        SpiGate g;
        Clock c;
        c.t = 100;
        IdfLr1121Probe p(o, &o.dev, g, c, 17);
        CHECK(p.start(1000));
        o.dev.ready = true;
        o.dev.response = version;
        o.dev.response_size = sizeof(version);
        for (unsigned i = 0; i < 4; ++i) {
            p.step();
        }
        CHECK(p.version());
        const auto queues = o.dev.queues;
        const auto polls = o.dev.polls;
        if (kind == 0) {
            CHECK(p.retire() && p.state() == State::retired && g.may_suspend());
        } else {
            if (kind == 1) o.allowed = false;
            if (kind == 2) {
                c.cut = c.calls + 1;
                c.kind = 0;
            }
            if (kind == 3) {
                c.cut = c.calls + 1;
                c.kind = 1;
            }
            if (kind == 4) g.inhibit();
            CHECK(p.step() == State::fault && g.faulted() && !p.retire());
        }
        CHECK(!p.version() && !p.status_errors() && !p.start_diagnostics(1000) &&
              o.dev.queues == queues && o.dev.polls == polls);
    }
    // Retire at each status/error phase: no partial observations survive and
    // only a known accepted descriptor can be drained after retirement.
    for (unsigned stage = 0; stage < 6; ++stage) {
        RadioOwner o;
        SpiGate g;
        Clock c;
        IdfLr1121Probe p(o, &o.dev, g, c, 17);
        CHECK(p.start(1000));
        o.dev.ready = true;
        o.dev.response = version;
        o.dev.response_size = sizeof(version);
        for (unsigned i = 0; i < 4; ++i) {
            p.step();
        }
        CHECK(p.version() && p.start_diagnostics(1000));
        for (unsigned i = 0; i < stage; ++i) {
            p.step();
        }
        const auto polls = o.dev.polls;
        const auto queues = o.dev.queues;
        CHECK(!p.retire() && p.state() == State::fault && !p.version() && !p.status_errors());
        CHECK(p.step() == State::fault && !p.queued() && !o.dev.pending && g.faulted());
        CHECK(o.dev.queues == queues && o.dev.polls == polls + (stage % 2));
    }
    // Inject clock loss/backward/expiry at every observation of the explicit
    // status/error inspection, including the newly checked idle boundary.
    unsigned diagnostic_observations = 0;
    for (unsigned kind = 0; kind < 5; ++kind) {
        for (unsigned cut = 1; cut <= (kind == 0 ? 1 : diagnostic_observations); ++cut) {
            RadioOwner o;
            SpiGate g;
            Clock c;
            c.t = 100;
            IdfLr1121Probe p(o, &o.dev, g, c, 17);
            CHECK(p.start(1000));
            o.dev.ready = true;
            o.dev.response = version;
            o.dev.response_size = sizeof(version);
            for (unsigned i = 0; i < 4; ++i) {
                p.step();
            }
            CHECK(p.version());
            const auto before = c.calls;
            if (kind == 3 && cut <= 3) continue;  // deadline has not yet been established
            if (kind) {
                c.cut = before + cut;
                c.kind = kind - 1;
            }
            (void)p.start_diagnostics(100);
            for (unsigned i = 0; i < 6; ++i) {
                p.step();
            }
            if (kind == 0) {
                CHECK(p.status_errors());
                diagnostic_observations = c.calls - before;
            } else {
                CHECK(p.state() == State::fault && !p.status_errors() && !p.version() &&
                      !p.queued() && !o.dev.pending && g.faulted());
            }
        }
    }
    // Each independently required preparation condition must be present before
    // any SDK queue or BUSY read. A denied initial snapshot is not a bus fault.
    for (unsigned invalid = 1; invalid <= 9; ++invalid) {
        RadioOwner o;
        SpiGate g;
        Clock c;
        IdfLr1121Probe p(o, &o.dev, g, c, 17);
        o.invalid_condition = invalid;
        CHECK(!p.start(1000) && p.state() == State::ready && !o.dev.queues && !o.reads &&
              g.may_suspend());
    }
    {
        RadioOwner o;
        SpiGate g;
        Clock c;
        IdfLr1121Probe p(o, &o.dev, g, c, 17);
        o.generation = 18;
        CHECK(!p.start(1000) && !o.dev.queues && g.may_suspend());
    }
    // An epoch change models even a transient loss and restoration of the same
    // handle/generation. Inject it at every snapshot of both read operations.
    unsigned snapshot_count = 0;
    auto run_inspection = [&](unsigned change_at) -> bool {
        RadioOwner o;
        SpiGate g;
        Clock c;
        IdfLr1121Probe p(o, &o.dev, g, c, 17);
        o.change_at = change_at;
        o.dev.ready = true;
        o.dev.response = version;
        o.dev.response_size = sizeof(version);
        bool started = p.start(1000);
        if (started)
            for (unsigned i = 0; i < 4; ++i)
                p.step();
        if (p.version() && p.start_diagnostics(1000)) {
            const std::uint8_t status[]{0x42, 0x53, 0, 0, 0, 1}, errors[]{0xaa, 0, 0};
            for (unsigned i = 0; i < 6; ++i) {
                if (i == 1) {
                    o.dev.response = status;
                    o.dev.response_size = sizeof(status);
                }
                if (i == 5) {
                    o.dev.response = errors;
                    o.dev.response_size = sizeof(errors);
                }
                p.step();
            }
        }
        if (!change_at) {
            snapshot_count = o.snapshots;
            return p.version().has_value() && p.status_errors().has_value() && g.may_suspend();
        }
        // The first snapshot establishes the baseline, rather than detecting
        // a prior transition before this probe existed.
        for (unsigned i = 0; i < 3; ++i)
            p.step();
        return p.state() == State::fault && !p.version() && !p.status_errors() && g.faulted() &&
               !p.queued() && !o.dev.pending;
    };
    CHECK(run_inspection(0) && snapshot_count > 2);
    for (unsigned cut = 2; cut <= snapshot_count; ++cut)
        CHECK(run_inspection(cut));
    // BUSY read itself may observe a continuity change, despite an unchanged
    // device handle and a valid level. It must not lead to command submission.
    {
        RadioOwner o;
        SpiGate g;
        Clock c;
        IdfLr1121Probe p(o, &o.dev, g, c, 17);
        CHECK(p.start(1000));
        o.change_on_busy = true;
        CHECK(p.step() == State::fault && !o.dev.queues && g.faulted());
    }
    // Revocation after a clean release is still terminal, and invalidates both
    // previously published observations on the next dispatcher service step.
    {
        RadioOwner o;
        SpiGate g;
        Clock c;
        IdfLr1121Probe p(o, &o.dev, g, c, 17);
        CHECK(p.start(1000));
        o.dev.ready = true;
        o.dev.response = version;
        o.dev.response_size = sizeof(version);
        for (unsigned i = 0; i < 4; ++i)
            p.step();
        CHECK(p.version() && g.may_suspend());
        ++o.epoch;
        CHECK(p.step() == State::fault && !p.version() && g.faulted());
    }
    // Reservation must not clear an independent radio-pending flag.
    {
        SpiGate g;
        g.radio_pending(true);
        const auto a = g.reserve_radio();
        CHECK(a && g.release_radio(a) && !g.may_suspend());
        g.radio_pending(false);
        const auto b = g.reserve_radio();
        CHECK(b && a != b && !g.release_radio(a) && g.faulted());
    }
    return EXIT_SUCCESS;
}
// Run the real presentation loop with the native radio and display candidates
// on SDK doubles. The protocol/audio remain synthetic: no physical RX claim.
struct SilentPcm final : meshable::pager_audio::PcmPort {
    bool begin() noexcept override { return true; }
    meshable::pager_audio::Io offer(const std::int16_t*, std::size_t n,
                                    std::size_t& used) noexcept override {
        used = n;
        return meshable::pager_audio::Io::ready;
    }
    meshable::pager_audio::Io drain() noexcept override { return meshable::pager_audio::Io::ready; }
    bool abort() noexcept override { return true; }
};
static int check_dispatcher() {
    using namespace meshable;
    using namespace pager_app;
    using namespace dualmesh;
    native_probe::Adapter mt(Network::meshtastic), mc(Network::meshcore);
    MessagingService messages(mt, mc);
    Inbox inbox;
    native_probe::UnattachedPower power;
    pager_monitor::Monitor monitor(power, power);
    Shell shell(messages, inbox, monitor);
    Controller controls(shell);
    native_probe::Alert alert;
    Runtime runtime(shell, controls, messages, inbox, alert);
    SilentPcm pcm;
    pager_audio::PcmAlert tone(pcm);
    RadioOwner owner;
    PanelOwner display;
    active = &display;
    SpiGate gate;
    Clock clock;
    IdfLr1121Probe probe(owner, &owner.dev, gate, clock, 17);
    IdfPanel port(display, &display.dev, {0, 49, 480, 320}, gate, clock);
    GatedPanel gp(port, gate, clock, 100);
    Presenter presenter(gp);
    Frame frame{};
    PresentationLoop loop(runtime, shell, controls, presenter, tone, frame);
    sdk_spi_stub::polling_hook = panel_transfer;
    transfers.clear();
    CHECK(messages.activate(Network::meshcore) == Error::none);
    controls.sleep();
    CHECK(probe.start(1000));
    owner.busy_value = true;
    std::uint64_t ms = 100;
    auto sample = [&]() noexcept { return std::optional<pager_monitor::Millis>{ms++}; };
    auto tick = [&]() {
        return loop.tick_with_service(sample(), sample, [&]() noexcept {
            return probe.step() != IdfLr1121Probe::State::fault;
        });
    };
    mc.incoming = true;
    auto first = tick();
    CHECK(first.runtime.protocol == ServiceState::received && first.peripheral_ok &&
          alert.requests == 1 && frame.blank && transfers.empty() && !owner.dev.queues);
    controls.key(2, true, Action::select);
    controls.key(2, false, Action::select);
    CHECK(tick().peripheral_ok && transfers.empty());
    owner.busy_value = false;
    CHECK(tick().peripheral_ok && probe.queued() && transfers.empty());
    ++owner.epoch;
    owner.dev.ready = false;
    mc.incoming = true;
    const auto fail = tick();
    CHECK(!fail.peripheral_ok && !fail.panel_ok &&
          fail.runtime.protocol == ServiceState::received && alert.requests == 2 &&
          probe.queued() && !display.lit);
    owner.dev.ready = true;
    mc.incoming = true;
    controls.sleep();
    const auto drain = tick();
    CHECK(!drain.peripheral_ok && drain.runtime.protocol == ServiceState::received &&
          alert.requests == 3 && !probe.queued() && !owner.dev.pending && inbox.pending() == 3);
    CHECK(owner.dev.queues == 1 && transfers.empty() && gate.faulted() && !probe.version());
    sdk_spi_stub::polling_hook = nullptr;
    return EXIT_SUCCESS;
}
int main() {
    using Result = IdfSpi::Result;
    IdfSpi transport;
    SpiGate gate;
    Clock clock;
    FakeSpiDevice dev;
    std::uint8_t tx[] = {1, 2, 3}, rx[] = {0, 0, 0};
    CHECK(transport.poll(rx, 3) == Result::rejected);
    CHECK(transport.start(gate, SpiClient::sd, &dev, tx, 3, clock, 100) == Result::rejected &&
          dev.queues == 0);
    CHECK(transport.start(gate, SpiClient::radio, &dev, tx, 3, clock, 100) == Result::pending &&
          gate.busy());
    CHECK(dev.pending && dev.pending->tx_buffer != tx && dev.pending->rx_buffer != rx);
    tx[0] = 99;
    CHECK(transport.poll(rx, 3) == Result::pending && rx[0] == 0);
    CHECK(transport.start(gate, SpiClient::display, &dev, tx, 3, clock, 100) == Result::rejected);
    dev.ready = true;
    CHECK(transport.poll(rx, 3) == Result::complete && rx[0] == 254 && rx[1] == 253 &&
          rx[2] == 252 && gate.may_suspend());
    CHECK(transport.start(gate, SpiClient::radio, &dev, tx, 3, clock, 10) == Result::pending);
    dev.ready = false;
    clock.t += 11;
    CHECK(transport.poll(rx, 3) == Result::fault && gate.busy() && dev.pending);
    dev.ready = true;
    CHECK(transport.poll(rx, 3) == Result::fault && !gate.busy() && !dev.pending && gate.faulted());
    CHECK(transport.start(gate, SpiClient::radio, &dev, tx, 3, clock, 100) == Result::rejected);
    IdfSpi fail;
    SpiGate fail_gate;
    Clock fail_clock;
    FakeSpiDevice bad;
    bad.queue_error = ESP_ERR_TIMEOUT;
    CHECK(fail.start(fail_gate, SpiClient::radio, &bad, tx, 3, fail_clock, 10) == Result::fault &&
          fail_gate.busy() && fail_gate.faulted());
    CHECK(fail.start(fail_gate, SpiClient::radio, &bad, tx, 3, fail_clock, 10) == Result::rejected);
    CHECK(fail.poll(rx, 3) == Result::rejected && !bad.polls);
    IdfSpi wrong;
    SpiGate wrong_gate;
    Clock wrong_clock;
    FakeSpiDevice wrong_dev;
    CHECK(wrong.start(wrong_gate, SpiClient::nfc, &wrong_dev, tx, 3, wrong_clock, 10) ==
          Result::pending);
    wrong_dev.ready = true;
    wrong_dev.wrong_descriptor = true;
    CHECK(wrong.poll(rx, 3) == Result::fault && wrong_gate.busy() && wrong_dev.pending);
    // Every post-submit/result observation can fail. The exact descriptor is
    // drained when returned, but its uncertain RX bytes are never published.
    for (unsigned kind = 0; kind < 4; ++kind)
        for (unsigned cut = 2; cut <= 4; ++cut) {
            IdfSpi t;
            SpiGate g;
            Clock c;
            c.t = 100;
            c.cut = cut;
            c.kind = kind;
            FakeSpiDevice d;
            std::uint8_t out[] = {7, 8, 9};
            CHECK(t.start(g, SpiClient::radio, &d, tx, 3, c, 100) ==
                  (cut == 2 ? Result::fault : Result::pending));
            CHECK(g.busy() && d.pending);
            d.ready = true;
            CHECK(t.poll(out, 3) == Result::fault && g.faulted() && !g.busy() && !d.pending);
            CHECK(out[0] == 7 && out[1] == 8 && out[2] == 9);
            CHECK(t.start(g, SpiClient::radio, &d, tx, 3, c, 100) == Result::rejected &&
                  d.queues == 1);
        }
    // Invalid output custody never unlocks a successful-looking bus grant,
    // including when the accepted descriptor is still pending at that call.
    for (unsigned kind = 0; kind < 2; ++kind) {
        IdfSpi t;
        SpiGate g;
        Clock c;
        FakeSpiDevice d;
        std::uint8_t out[] = {7, 8, 9};
        CHECK(t.start(g, SpiClient::radio, &d, tx, 3, c, 100) == Result::pending);
        d.ready = kind == 0;
        CHECK(t.poll(kind == 0 ? nullptr : out, kind == 0 ? 3 : 2) == Result::fault && g.faulted());
        d.ready = true;
        if (t.queued()) CHECK(t.poll(out, 3) == Result::fault);
        CHECK(!t.queued() && !g.busy() && !d.pending && out[0] == 7 && out[1] == 8 && out[2] == 9);
        CHECK(t.start(g, SpiClient::radio, &d, tx, 3, c, 100) == Result::rejected && d.queues == 1);
    }
    // Unknown initial samples must fault before any hardware submission, and
    // the reserved sentinel is never a representable absolute deadline.
    {
        IdfSpi t;
        SpiGate g;
        Clock c;
        c.cut = 1;
        c.kind = 3;
        FakeSpiDevice d;
        CHECK(t.start(g, SpiClient::radio, &d, tx, 3, c, 100) == Result::fault && g.faulted() &&
              !d.queues);
    }
    {
        IdfSpi t;
        SpiGate g;
        Clock c;
        FakeSpiDevice d;
        CHECK(t.start(g, SpiClient::radio, &d, tx, 3, c, 100, 0, UINT64_MAX) == Result::fault &&
              g.faulted() && !d.queues);
    }
    {
        RadioOwner o;
        SpiGate g;
        Clock c;
        c.cut = 1;
        c.kind = 3;
        IdfLr1121Probe p(o, &o.dev, g, c, 17);
        CHECK(!p.start(100) && g.faulted() && !o.dev.queues);
    }
    {
        RadioOwner o;
        SpiGate g;
        Clock c;
        c.t = UINT64_MAX - 100;
        IdfLr1121Probe p(o, &o.dev, g, c, 17);
        CHECK(!p.start(100) && g.may_suspend() && !o.dev.queues);
    }
    {
        PanelOwner o;
        active = &o;
        SpiGate g;
        Clock c;
        c.t = UINT64_MAX - 100;
        Strip pixels{};
        IdfPanel p(o, &o.dev, {0, 49, 480, 320}, g, c);
        GatedPanel gp(p, g, c, 100);
        transfers.clear();
        CHECK(gp.write(0, 4, pixels.data()) == PixelWrite::fault && g.faulted() &&
              transfers.empty());
    }
    CHECK(check_panel() == EXIT_SUCCESS);
    CHECK(check_radio_probe() == EXIT_SUCCESS);
    CHECK(check_dispatcher() == EXIT_SUCCESS);
    return meshable_test::summary("idf_spi");
}
