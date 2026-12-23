#include "../boards/lilygo/tlora-pager-lr1121/app/presentation.hpp"
#include "../boards/lilygo/tlora-pager-lr1121/display/gated_panel.hpp"
#include "../boards/lilygo/tlora-pager-lr1121/audio/pcm_alert.hpp"
#include "../boards/lilygo/tlora-pager-lr1121/input/key_events.hpp"
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <vector>
#include "check.hpp"
using namespace dualmesh;
using namespace meshable;
using namespace pager_app;
class Adapter final : public IProtocol {
public:
    // Explicit synthetic admission: this adapter cannot emit RF.
    std::uint32_t tx_epoch() const noexcept override { return 1; }
    Error admit_tx(const Message&) noexcept override { return Error::none; }

    Network n_;

public:
    explicit Adapter(Network n) : n_(n) {}
    bool active{}, stop_fails{};
    Error submit_result{Error::none};
    unsigned calls{}, tx{};
    ServiceState next{ServiceState::idle};
    bool malformed{};
    Network network() const noexcept override { return n_; }
    bool start() noexcept override {
        active = true;
        return true;
    }
    bool stop() noexcept override {
        if (stop_fails) return false;
        active = false;
        return true;
    }
    Error submit(const Message&) noexcept override {
        ++tx;
        return active ? submit_result : Error::offline;
    }
    ServiceState service(DecodedMessage& d) noexcept override {
        ++calls;
        const auto result = next;
        next = ServiceState::idle;
        if (result == ServiceState::received) {
            d.sender.assign("peer");
            d.text.assign("Test message");
            if (malformed) d.text.length = max_text + 1;
        }
        return result;
    }
};
class Power final : public pager_power::RegisterIo, public pager_gauge::WordReader {
public:
    bool read(std::uint8_t, std::uint8_t&) noexcept override { return false; }
    bool write(std::uint8_t, std::uint8_t) noexcept override { return false; }
    bool read(std::uint8_t, std::uint8_t&, std::uint8_t&) noexcept override { return false; }
};
class Panel final : public pager_display::PanelPort {
public:
    std::array<pager_display::Pixel, 480 * 222> pixels{};
    unsigned writes{}, lights{};
    bool shown{}, fail{}, defer{}, write_fail{};
    bool brightness(unsigned percent) noexcept override { return percent >= 25 && percent <= 100; }
    bool visible(bool on) noexcept override {
        ++lights;
        if (fail) return false;
        shown = on;
        return true;
    }
    pager_display::PixelWrite write(std::size_t y, std::size_t h,
                                    const pager_display::Pixel* p) noexcept override {
        using R = pager_display::PixelWrite;
        if (defer) return R::deferred;
        ++writes;
        if (fail || write_fail || !h || h > pager_display::Presenter::max_write_rows || y + h > 222)
            return R::fault;
        std::copy_n(p, h * 480, pixels.begin() + y * 480);
        return R::complete;
    }
};
class Clock final : public pager_display::PanelClock {
public:
    std::uint64_t now{}, step{1};
    unsigned calls{}, missing_at{};
    std::optional<std::uint64_t> micros() noexcept override {
        if (++calls == missing_at) return {};
        const auto v = now;
        now += step;
        return v;
    }
};
class Audio final : public pager_audio::PcmPort {
public:
    std::array<std::int16_t, 3200> data{};
    std::size_t samples{}, limit{128};
    unsigned starts{}, aborts{}, drains{};
    bool busy{}, bad{}, abort_fail{}, drain_busy{}, begin_fail{}, unknown_offer{}, unknown_drain{};
    bool begin() noexcept override {
        ++starts;
        samples = 0;
        return !begin_fail;
    }
    pager_audio::Io offer(const std::int16_t* p, std::size_t n,
                          std::size_t& used) noexcept override {
        if (unknown_offer) {
            used = 1;
            return static_cast<pager_audio::Io>(99);
        }
        if (busy) {
            used = 0;
            return pager_audio::Io::busy;
        }
        if (bad) {
            used = n + 1;
            return pager_audio::Io::ready;
        }
        used = std::min(n, limit);
        if (samples + used > data.size()) return pager_audio::Io::failed;
        std::copy_n(p, used, data.begin() + samples);
        samples += used;
        return pager_audio::Io::ready;
    }
    pager_audio::Io drain() noexcept override {
        ++drains;
        if (unknown_drain) return static_cast<pager_audio::Io>(99);
        return drain_busy ? pager_audio::Io::busy : pager_audio::Io::ready;
    }
    bool abort() noexcept override {
        ++aborts;
        return !abort_fail;
    }
};
int main(int argc, char** argv) {
    static Panel panel;
    static Clock panel_clock;
    static pager_bus::SpiGate panel_gate;
    static pager_display::GatedPanel panel_port(panel, panel_gate, panel_clock, 10);
    static pager_display::Presenter presenter(panel_port);
    Frame frame{};
    frame.put(0, "meshable. | ENERGY SAVER ON | MeshCore");
    frame.put(1, "Battery 64% | MT:0 MC:0 Inbox:1");
    frame.put(3, "> Networks", true);
    frame.put(4, "  Compose Meshtastic");
    frame.put(5, "  Compose MeshCore");
    frame.put(6, "  Inbox");
    frame.put(7, "  Power");
    frame.put(8, "  Diagnostics");
    frame.put(9, "  Energy Saver: ON (select to disable)");
    frame.put(11, "Saver shortcut: toggle | Screen off: shortcut");
    frame.put(12, "Messaging + message alerts independent of display");
    CHECK(presenter.service(frame) && !panel.shown);
    for (unsigned i = 0; i < pager_display::Presenter::full_refresh_writes; ++i)
        CHECK(presenter.service(frame));
    CHECK(panel.shown && panel.writes == pager_display::Presenter::full_refresh_writes);
    CHECK(std::count(panel.pixels.begin(), panel.pixels.end(), pager_display::amber) > 0);
    CHECK(panel.pixels.back() == pager_display::background);
    // Independent packed-pixel fingerprint from the source conversion, plus all surrounding footer
    // pixels.
    {
        std::uint32_t checksum = 2166136261u;
        for (std::size_t y = 0; y < 14; ++y)
            for (std::size_t x = 0; x < 480; ++x) {
                const auto value = panel.pixels[(208 + y) * 480 + x];
                if (y < 13 && x >= pager_display::brand_x && x < pager_display::brand_x + 13) {
                    const auto lx = x - pager_display::brand_x;
                    if (pager_display::brand::index(lx, y) == 0)
                        CHECK(value == pager_display::background);
                    checksum = (checksum ^ (value >> 8)) * 16777619u;
                    checksum = (checksum ^ (value & 255)) * 16777619u;
                } else
                    CHECK(value == pager_display::background);
            }
        CHECK(checksum == 0x97d81af1u);
        CHECK(pager_display::brand::asset_bytes == 97);
        CHECK(pager_display::brand::pixel(0, 0, 0x1234) == 0x1234);
        CHECK(pager_display::brand::pixel(6, 0, 0x1234) != 0x1234);
    }
    if (argc == 2) {
        std::ofstream file(argv[1], std::ios::binary);
        file << "P6\n480 222\n255\n";
        for (auto p : panel.pixels) {
            char rgb[3] = {static_cast<char>(((p >> 11) & 31) * 255 / 31),
                           static_cast<char>(((p >> 5) & 63) * 255 / 63),
                           static_cast<char>((p & 31) * 255 / 31)};
            file.write(rgb, 3);
        }
        CHECK(file.good());
    }
    const auto writes = panel.writes;
    CHECK(presenter.service(frame) && panel.writes == writes);
    frame.put(1, "Battery unknown");
    CHECK(presenter.service(frame) && panel.writes == writes + 1);
    frame.blank = true;
    CHECK(presenter.service(frame) && !panel.shown);
    CHECK(presenter.service(frame) && panel.writes == writes + 1);
    frame.blank = false;
    for (unsigned i = 0; i <= pager_display::Presenter::full_refresh_writes; ++i)
        CHECK(presenter.service(frame));
    CHECK(panel.shown);
    for (unsigned c = 33; c <= 126; ++c) {
        pager_display::Tile tile{};
        Frame f{};
        char ch = static_cast<char>(c);
        f.put(2, std::string_view(&ch, 1));
        pager_display::raster(f.lines[2], 2, tile, f.focused[2]);
        CHECK(std::count(tile.begin(), tile.end(), pager_display::foreground) > 0);
    }
    // Chunk equality across glyphs, styles and focus, including replacement glyphs.
    for (unsigned c = 1; c <= 255; ++c)
        for (std::size_t row : {0u, 2u, 12u})
            for (bool focused : {false, true}) {
                pager_display::Line line{};
                line[0] = '>';
                line[1] = static_cast<char>(c);
                pager_display::Tile whole{};
                pager_display::Strip part{};
                pager_display::raster(line, row, whole, focused);
                for (std::size_t y = 0; y < 16; y += pager_display::strip_rows) {
                    pager_display::raster_rows(line, row, part, y, focused);
                    CHECK(std::equal(part.begin(), part.end(), whole.begin() + y * 480));
                }
            }
    // Preserve one coherent captured row across changes, abort partial work on sleep.
    {
        static Panel partial_panel;
        pager_display::Presenter p(partial_panel);
        Frame f{};
        f.put(2, "Old text", true);
        for (unsigned i = 0; i <= p.full_refresh_writes; ++i)
            CHECK(p.service(f));
        CHECK(partial_panel.shown);
        f.put(2, "Captured text", true);
        const auto captured = f.lines[2];
        CHECK(p.service(f));
        f.put(2, "New text", false);
        for (unsigned i = 0; i < 3; ++i)
            CHECK(p.service(f));
        pager_display::Tile expected{};
        pager_display::raster(captured, 2, expected, true);
        CHECK(std::equal(expected.begin(), expected.end(),
                         partial_panel.pixels.begin() + 2 * 16 * 480));
        for (unsigned i = 0; i < 4; ++i)
            CHECK(p.service(f));
        pager_display::raster(f.lines[2], 2, expected, false);
        CHECK(std::equal(expected.begin(), expected.end(),
                         partial_panel.pixels.begin() + 2 * 16 * 480));
        f.put(2, "Interrupted", true);
        CHECK(p.service(f));
        const auto before = partial_panel.writes;
        f.blank = true;
        CHECK(p.service(f) && !partial_panel.shown && partial_panel.writes == before);
        CHECK(p.service(f) && partial_panel.writes == before);
        f.blank = false;
        f.put(2, "Wake", false);
        for (unsigned i = 0; i < p.full_refresh_writes; ++i) {
            CHECK(p.service(f) && !partial_panel.shown);
        }
        CHECK(p.service(f) && partial_panel.shown);
        pager_display::raster(f.lines[2], 2, expected, false);
        CHECK(std::equal(expected.begin(), expected.end(),
                         partial_panel.pixels.begin() + 2 * 16 * 480));
    }
    // Shared-bus admission: contention is a retry, not a permanent panel fault.
    {
        using namespace pager_bus;
        using namespace pager_display;
        static Panel sink;
        Clock clock;
        SpiGate gate;
        GatedPanel gated(sink, gate, clock, 10);
        Presenter p(gated);
        Frame f{};
        f.put(2, "Old text", true);
        gate.radio_pending(true);
        for (unsigned i = 0; i < 80; ++i)
            CHECK(p.service(f) && !p.fault() && !sink.shown && sink.writes == 0);
        gate.radio_pending(false);
        CHECK(gate.reserve_sd(1));
        CHECK(p.service(f) && sink.writes == 0 && !p.fault());
        CHECK(gate.release_sd(1));
        CHECK(p.service(f) && sink.writes == 1);
        sink.defer = true;
        CHECK(p.service(f) && sink.writes == 1 && !gate.busy());
        sink.defer = false;
        for (unsigned i = 1; i < p.full_refresh_writes; ++i)
            CHECK(p.service(f));
        CHECK(p.service(f) && sink.shown && sink.writes == p.full_refresh_writes);
        f.put(2, "Captured text", true);
        CHECK(p.service(f));
        const auto captured = f.lines[2];
        gate.radio_pending(true);
        f.put(2, "Later text", false);
        auto before = sink.writes;
        for (unsigned i = 0; i < 10; ++i)
            CHECK(p.service(f) && sink.writes == before);
        gate.radio_pending(false);
        for (unsigned i = 0; i < 3; ++i)
            CHECK(p.service(f));
        Tile expected{};
        raster(captured, 2, expected, true);
        CHECK(std::equal(expected.begin(), expected.end(), sink.pixels.begin() + 2 * 16 * 480));
        CHECK(p.service(f));
        gate.radio_pending(true);
        before = sink.writes;
        f.blank = true;
        CHECK(p.service(f) && !sink.shown && sink.writes == before);
        gate.radio_pending(false);
        f.blank = false;
        for (unsigned i = 0; i <= p.full_refresh_writes; ++i)
            CHECK(p.service(f));
        CHECK(sink.shown && !p.fault());
        raster(f.lines[2], 2, expected, false);
        CHECK(std::equal(expected.begin(), expected.end(), sink.pixels.begin() + 2 * 16 * 480));
    }
    // Bad clocks, overdue synchronous writes and uncertain release fail closed.
    for (unsigned mode = 0; mode < 5; ++mode) {
        using namespace pager_bus;
        using namespace pager_display;
        static Panel sink;
        sink.fail = false;
        sink.defer = false;
        sink.write_fail = false;
        sink.writes = 0;
        Clock clock;
        SpiGate gate;
        GatedPanel gated(sink, gate, clock, 10);
        Presenter p(gated);
        Frame f{};
        if (mode == 0) clock.missing_at = 1;
        if (mode == 1) clock.missing_at = 2;
        if (mode == 2) clock.step = 11;
        if (mode == 3) {
            CHECK(gate.observe(1));
            clock.now = 0;
        }
        if (mode == 4) sink.write_fail = true;
        CHECK(!p.service(f) && p.fault() && gate.faulted());
        const auto count = sink.writes;
        CHECK(!p.service(f) && sink.writes == count);
        if (mode == 1 || mode == 4)
            CHECK(gate.busy());
        else
            CHECK(!gate.busy());
    }
    // Mid-refresh fault latches; no further writes or light-on.
    {
        static Panel failed;
        pager_display::Presenter p(failed);
        Frame f{};
        CHECK(p.service(f) && !failed.shown);
        failed.fail = true;
        CHECK(!p.service(f) && p.fault() && !failed.shown);
        const auto count = failed.writes;
        CHECK(!p.service(f) && failed.writes == count);
    }
    // Untrusted text cannot gain focus styling; same text with changed semantic
    // focus invalidates the cached strip and receives a geometric cue.
    {
        Frame f{};
        pager_display::Tile tile{};
        f.put(3, "> spoof");
        pager_display::raster(f.lines[3], 3, tile, f.focused[3]);
        CHECK(tile[0] == pager_display::background &&
              std::count(tile.begin(), tile.end(), pager_display::accent) == 0);
        f.put(3, "> spoof", true);
        pager_display::raster(f.lines[3], 3, tile, f.focused[3]);
        CHECK(tile[0] == pager_display::accent && tile[480 + 3] == pager_display::accent &&
              tile[15 * 480 + 479] == ui::night.tint(ui::mint));
        f.wrap(3, 1, "> spoof");
        CHECK(!f.focused[3]);
    }
    // Full bounded bodies and addresses remain visible in the fixed row budgets.
    {
        Frame f{};
        const std::string text = std::string(50, 'a') + " " + std::string(20, 'b');
        CHECK(f.wrap(7, 3, text));
        CHECK(std::string_view(f.lines[7].data()) == text.substr(0, 51));
        CHECK(std::string_view(f.lines[8].data()) == text.substr(51));
        CHECK(!f.focused[7]);
    }
    for (std::size_t length = 0; length <= 180; ++length)
        for (std::size_t stride = 1; stride <= 65; ++stride) {
            std::string text(length, 'x');
            for (std::size_t j = stride - 1; j < length; j += stride)
                text[j] = ' ';
            Frame f{};
            CHECK(f.wrap(7, 3, text));
            std::string restored;
            for (std::size_t r = 7; r < 10; ++r) {
                restored += f.lines[r].data();
                CHECK(!f.focused[r]);
            }
            CHECK(restored == text && f.lines[10][0] == 0);
        }
    {
        Frame f{};
        const std::string long_token(160, 'Z');
        CHECK(f.wrap(7, 3, long_token));
        CHECK(std::string_view(f.lines[7].data()).size() == 60 &&
              std::string_view(f.lines[9].data()).size() == 40);
        CHECK(!f.wrap(12, 100, std::string(61, 'x')));
        CHECK(!f.wrap(13, 1, "x"));
        CHECK(f.wrap(13, 1, ""));
        CHECK(!f.wrap(0, 0, "x"));
    }
    {
        Frame f{};
        const char bytes[] = {'a', '\0', '\n', static_cast<char>(0xff), 'b'};
        CHECK(f.wrap(7, 3, std::string_view(bytes, sizeof(bytes))));
        CHECK(std::string_view(f.lines[7].data()) == "a???b");
    }
    {
        auto count = panel.writes;
        frame.put(3, "> Networks", false);
        for (unsigned i = 0; i < 4; ++i)
            CHECK(presenter.service(frame));
        CHECK(panel.writes == count + 4 && panel.pixels[3 * 16 * 480] == pager_display::background);
        frame.put(3, "> Networks", true);
        for (unsigned i = 0; i < 4; ++i)
            CHECK(presenter.service(frame));
        CHECK(panel.writes == count + 8 && panel.pixels[3 * 16 * 480] == pager_display::accent);
    }
    // The actual in-place renderer must clear all stale text and focus on reuse,
    // including the blank fast path, short fields and a later unrelated screen.
    {
        Adapter a(Network::meshtastic), b(Network::meshcore);
        MessagingService m(a, b);
        Inbox in;
        Power p;
        pager_monitor::Monitor mon(p, p);
        Shell sh(m, in, mon);
        Controller ctl(sh);
        Frame reused{}, independent{};
        for (std::size_t r = 0; r < Frame::rows; ++r)
            reused.put(r, std::string(Frame::cols, 'Z'), true);
        CHECK(sh.compose(Network::meshcore) && sh.set_destination("peer") &&
              sh.set_text(std::string(max_text, 'X')) && sh.review());
        render_frame(reused, sh, ctl, 0);
        const auto fresh = make_frame(sh, ctl, 0);
        CHECK(reused.lines == fresh.lines && reused.focused == fresh.focused &&
              reused.brightness == fresh.brightness && !reused.blank);
        CHECK(std::string_view(reused.lines[9].data()) == std::string(40, 'X'));
        CHECK(sh.edit() && sh.set_text("short") && sh.review());
        render_frame(reused, sh, ctl, 0);
        CHECK(std::string_view(reused.lines[7].data()) == "short" && reused.lines[8][0] == 0 &&
              reused.lines[9][0] == 0);
        ctl.sleep();
        render_frame(reused, sh, ctl, 0);
        CHECK(reused.blank);
        for (const auto& line : reused.lines)
            for (char c : line)
                CHECK(c == 0);
        for (bool f : reused.focused)
            CHECK(!f);
        independent.put(12, "independent scratch", true);
        ctl.key(5, true, Action::select);
        ctl.key(5, false, Action::select);
        sh.discard();
        render_frame(reused, sh, ctl, 0);
        CHECK(!reused.blank &&
              std::string_view(independent.lines[12].data()) == "independent scratch" &&
              independent.focused[12]);
        const auto home = make_frame(sh, ctl, 0);
        CHECK(reused.lines == home.lines && reused.focused == home.focused);
    }
    // Last attempt is global volatile history, never the selected pending item.
    for (auto n : {Network::meshtastic, Network::meshcore}) {
        Adapter a(Network::meshtastic), b(Network::meshcore);
        MessagingService m(a, b);
        Inbox in;
        Power p;
        pager_monitor::Monitor mon(p, p);
        Shell sh(m, in, mon);
        Controller ctl(sh);
        auto& active = n == Network::meshtastic ? a : b;
        auto other = n == Network::meshtastic ? Network::meshcore : Network::meshtastic;
        CHECK(sh.open(Screen::outbox));
        auto render = [&]() { return make_frame(sh, ctl, 0); };
        auto f = render();
        CHECK(std::string_view(f.lines[12].data()) == "Last attempt: none this session");
        auto unrelated = m.enqueue(other, "other", "untouched");
        CHECK(unrelated.error == Error::none);
        auto first = m.enqueue(n, "peer", "defer");
        CHECK(first.error == Error::none);
        CHECK(m.activate(n) == Error::none);
        CHECK(sh.browse_outbox(true));
        Outcome outcome{};
        active.submit_result = Error::busy;
        CHECK(m.pump_step(outcome) == PumpState::deferred && outcome.id == first.id);
        f = render();
        CHECK(std::string_view(f.lines[12].data()) == "Last attempt #2: deferred; not accepted" &&
              !f.focused[12]);
        CHECK(m.cancel(first.id));
        f = render();
        CHECK(std::string_view(f.lines[12].data()) == "Last attempt #2: deferred; not accepted");
        CHECK(m.pending() == 1);
        CHECK(sh.browse_outbox(true));
        f = render();
        CHECK(std::string_view(f.lines[3].data()).find("#1 ") == 0);
        for (auto e : {Error::none, Error::invalid, Error::uncertain}) {
            auto queued = m.enqueue(n, "peer", "next");
            CHECK(queued.error == Error::none);
            active.submit_result = e;
            CHECK(m.pump_step(outcome) == PumpState::completed && outcome.id == queued.id);
            const std::string expected = "Last attempt #" + std::to_string(queued.id) + ": " +
                                         (e == Error::none      ? "submitted; not delivered"
                                          : e == Error::invalid ? "rejected"
                                                                : "uncertain; not retried");
            f = render();
            CHECK(std::string_view(f.lines[12].data()) == expected && !f.focused[12]);
            CHECK(std::string_view(f.lines[3].data()).find("#1 ") == 0 && m.pending() == 1);
        }
        CHECK(!m.online() && m.cancel(unrelated.id));
        f = render();
        CHECK(std::string_view(f.lines[4].data()) == "No queued messages");
        CHECK(std::string_view(f.lines[12].data()) == "Last attempt #5: uncertain; not retried");
        ctl.sleep();
        f = render();
        CHECK(f.blank && f.lines[12][0] == 0);
    }
    Adapter mt(Network::meshtastic), mc(Network::meshcore);
    MessagingService messages(mt, mc);
    Inbox inbox;
    Power power;
    pager_monitor::Monitor monitor(power, power);
    Shell shell(messages, inbox, monitor);
    Controller controls(shell);
    Audio audio;
    pager_audio::PcmAlert tone(audio);
    AlertQueue alert(tone);
    Runtime runtime(shell, controls, messages, inbox, alert);
    PresentationLoop loop(runtime, shell, controls, presenter, tone, frame);
    for (auto n : {Network::meshtastic, Network::meshcore}) {
        auto& adapter = n == Network::meshtastic ? mt : mc;
        auto& other = n == Network::meshtastic ? mc : mt;
        CHECK(messages.activate(n) == Error::none);
        controls.key(1, true, Action::toggle_saver);
        controls.key(1, false, Action::toggle_saver);
        controls.sleep();
        adapter.next = ServiceState::received;
        const auto count = other.calls;
        const auto queued = messages.enqueue(n, "peer", "out");
        CHECK(queued.error == Error::none);
        auto result = loop.tick(n == Network::meshtastic ? 1000 : 2000);
        CHECK(result.runtime.protocol == ServiceState::received &&
              result.runtime.receive_error == Error::none && result.runtime.processed &&
              other.calls == count && alert.active() && !panel.shown);
        audio.limit = 37;
        audio.busy = true;
        loop.tick(n == Network::meshtastic ? 1000 : 2000);
        CHECK(audio.samples == 0);
        audio.busy = false;
        for (unsigned i = 0; i < 100; ++i)
            loop.tick(n == Network::meshtastic ? 1000 : 2000);
        CHECK(audio.samples == 3200 && !alert.active());
        CHECK(*std::min_element(audio.data.begin(), audio.data.end()) < 0 &&
              *std::max_element(audio.data.begin(), audio.data.end()) > 0);
        CHECK(audio.data.front() == 0);
        IncomingMessage incoming{};
        CHECK(inbox.pop(incoming) && incoming.network == n);
        controls.key(2, true, Action::select);
        controls.key(2, false, Action::select);
    }
    // Adapter-driven RX and complete PCM drain in all eight network/mode/display combinations.
    for (auto n : {Network::meshtastic, Network::meshcore})
        for (auto mode : {EnergyMode::normal, EnergyMode::saver})
            for (bool screen : {false, true}) {
                auto& active = n == Network::meshtastic ? mt : mc;
                auto& inactive = n == Network::meshtastic ? mc : mt;
                CHECK(messages.activate(n) == Error::none);
                if (!controls.awake()) {
                    controls.key(2, true, Action::select);
                    controls.key(2, false, Action::select);
                }
                if (controls.energy().mode != mode) {
                    controls.key(1, true, Action::toggle_saver);
                    controls.key(1, false, Action::toggle_saver);
                }
                if (!screen) controls.sleep();
                CHECK(controls.energy().screen == screen && controls.energy().mode == mode);
                active.next = ServiceState::received;
                auto inactive_calls = inactive.calls;
                auto starts = audio.starts;
                panel_gate.radio_pending(true);
                const auto writes_before = panel.writes;
                const auto step = loop.tick(2500);
                CHECK(step.runtime.protocol == ServiceState::received &&
                      step.runtime.receive_error == Error::none && audio.starts == starts + 1);
                for (unsigned i = 0; i < 100; ++i)
                    loop.tick(2500);
                CHECK(inactive.calls == inactive_calls && audio.samples == 3200 &&
                      !alert.active() && controls.awake() == screen);
                CHECK(panel.writes == writes_before && !presenter.fault());
                panel_gate.radio_pending(false);
                IncomingMessage rx{};
                CHECK(inbox.pop(rx) && rx.network == n);
            }
    for (unsigned i = 0; i < inbox_capacity; ++i)
        CHECK(inbox.receive(Network::meshcore, "peer", "full") == Error::none);
    const auto starts = audio.starts;
    mc.next = ServiceState::received;
    const auto overflow = loop.tick(2500);
    CHECK(overflow.runtime.receive_error == Error::full &&
          overflow.runtime.receive_alert_accepted && inbox.pending() == inbox_capacity &&
          inbox.rejected() == 1 && audio.starts == starts + 1);
    for (unsigned i = 0; i < 100; ++i)
        loop.tick(2500);
    CHECK(audio.samples == 3200 && !alert.active());
    IncomingMessage removed{};
    while (inbox.pop(removed)) {
    }
    // Explicit mute affects audio only; it does not depend on Saver or suppress RX.
    auto prefs = controls.settings().value();
    prefs.mute = true;
    prefs.volume = 80;
    prefs.brightness = 25;
    prefs.keyboard_light = false;
    CHECK(controls.settings().replace(prefs));
    const auto muted_starts = audio.starts;
    mc.next = ServiceState::received;
    CHECK(loop.tick(2500).runtime.receive_error == Error::none);
    for (unsigned i = 0; i < 3; ++i)
        loop.tick(2500);
    CHECK(!alert.active() && audio.starts == muted_starts && inbox.pending() == 1 &&
          !controls.energy().message_sound && !controls.energy().keyboard_light);
    CHECK(inbox.pop(removed));
    for (unsigned i = 0; i < inbox_capacity; ++i)
        CHECK(inbox.receive(Network::meshcore, "peer", "fill muted") == Error::none);
    mc.next = ServiceState::received;
    const auto muted_full = loop.tick(2500);
    CHECK(muted_full.runtime.receive_error == Error::full &&
          !muted_full.runtime.receive_alert_accepted &&
          muted_full.runtime.receive_alert_suppressed && inbox.rejected() == 2);
    for (unsigned i = 0; i < 100; ++i)
        loop.tick(2500);
    CHECK(audio.starts == muted_starts && !alert.active());
    while (inbox.pop(removed)) {
    }
    prefs.mute = false;
    CHECK(controls.settings().replace(prefs));
    CHECK(controls.energy().message_sound);
    mc.next = ServiceState::received;
    CHECK(loop.tick(2500).runtime.receive_error == Error::none);
    for (unsigned i = 0; i < 100; ++i)
        loop.tick(2500);
    CHECK(audio.starts == muted_starts + 1 && audio.samples == 3200 && !alert.active() &&
          inbox.pop(removed));
    // Mute cancels an in-progress PCM lease, discards queued alerts, and
    // never replays suppressed messages after unmute. RX still retained.
    mc.next = ServiceState::received;
    CHECK(loop.tick(2500).runtime.receive_alert_accepted && alert.active());
    loop.tick(2500);
    CHECK(audio.samples > 0);
    mc.next = ServiceState::received;
    CHECK(loop.tick(2500).runtime.receive_alert_accepted && alert.pending() == 1);
    auto before_abort = audio.aborts;
    auto before_start = audio.starts;
    auto before_failure = runtime.alert_failures();
    prefs.mute = true;
    CHECK(controls.settings().replace(prefs));
    mc.next = ServiceState::received;
    CHECK(loop.tick(2500).runtime.receive_alert_suppressed && audio.aborts == before_abort + 1 &&
          !alert.active() && !alert.pending());
    CHECK(runtime.suppressed_alerts() == 3 && runtime.alert_failures() == before_failure);
    prefs.mute = false;
    CHECK(controls.settings().replace(prefs));
    for (unsigned i = 0; i < 10; ++i)
        loop.tick(2500);
    CHECK(audio.starts == before_start);
    prefs.volume = 0;
    CHECK(controls.settings().replace(prefs));
    mc.next = ServiceState::received;
    CHECK(loop.tick(2500).runtime.receive_alert_suppressed && !alert.active() &&
          audio.starts == before_start);
    prefs.volume = 80;
    CHECK(controls.settings().replace(prefs));
    while (inbox.pop(removed)) {
    }
    {
        Audio a;
        pager_audio::PcmAlert t(a);
        AlertQueue q(t);
        CHECK(q.request(Network::meshcore));
        q.service();
        CHECK(q.active());
        CHECK(q.request(Network::meshtastic));
        a.abort_fail = true;
        q.set_muted(true);
        q.set_muted(false);
        q.service();
        CHECK(q.blocked() && q.failures() == 1 && t.fault() && a.aborts == 1 &&
              !q.request(Network::meshcore));
        q.service();
        CHECK(a.aborts == 1);
    }
    {
        Audio a;
        pager_audio::PcmAlert t(a);
        CHECK(t.start(Network::meshcore));
        for (unsigned i = 0; i < 25; ++i)
            CHECK(t.poll() == ToneState::playing);
        CHECK(a.samples == 3200);
        a.drain_busy = true;
        CHECK(t.poll() == ToneState::playing);
        t.mute(true);
        t.mute(false);
        CHECK(t.poll() == ToneState::finished && a.aborts == 1 && a.drains == 1 && !t.fault());
    }
    CHECK(shell.open(Screen::diagnostics));
    if (!controls.awake()) {
        controls.key(2, true, Action::select);
        controls.key(2, false, Action::select);
    }
    CHECK(std::string_view(make_frame(shell, controls, 2500, runtime.alert_failures(),
                                      alert.failures(), runtime.suppressed_alerts())
                               .lines[8]
                               .data()) == "RX alerts suppressed: 4");
    // Fresh checked presentation shares the runtime's monotonic clock domain.
    // A late missing/backward sample must not stop RX or notifications.
    for (bool missing : {false, true}) {
        Adapter a(Network::meshtastic), b(Network::meshcore);
        MessagingService m(a, b);
        Inbox i;
        Power pw;
        pager_monitor::Monitor mon(pw, pw);
        Shell sh(m, i, mon);
        Controller ctl(sh);
        Audio au;
        pager_audio::PcmAlert pcm(au);
        AlertQueue al(pcm);
        Runtime rt(sh, ctl, m, i, al);
        static Panel sink;
        pager_display::Presenter present(sink);
        Frame f{};
        PresentationLoop checked(rt, sh, ctl, present, pcm, f);
        CHECK(m.activate(Network::meshcore) == Error::none);
        b.next = ServiceState::received;
        pager_monitor::Millis time = 100;
        auto sample = [&]() -> std::optional<pager_monitor::Millis> { return ++time; };
        auto first = checked.tick_checked(time, sample);
        CHECK(first.runtime.local_clock_valid && first.runtime.receive_error == Error::none &&
              first.panel_ok && !ctl.energy_clock_fault());
        b.next = ServiceState::received;
        unsigned samples = 0;
        // The power read uses two fresh observations; fail at presentation.
        auto late = [&]() -> std::optional<pager_monitor::Millis> {
            if (++samples == 3) {
                if (missing) return {};
                return 1;
            }
            return ++time;
        };
        auto lost = checked.tick_checked(++time, late);
        CHECK(samples == 3 && !lost.runtime.local_clock_valid &&
              lost.runtime.power == pager_monitor::Poll::clock_error &&
              lost.runtime.receive_error == Error::none && ctl.energy_clock_fault());
        CHECK(std::string_view(f.lines[1].data()).find("unknown") != std::string_view::npos);
        b.next = ServiceState::received;
        ctl.sleep();
        auto next = checked.tick_checked(++time, sample);
        CHECK(!next.runtime.local_clock_valid && next.runtime.receive_error == Error::none &&
              next.runtime.receive_alert_accepted && f.blank && i.pending() == 3);
    }
    // Renderer failure is isolated from RX/alert processing.
    controls.sleep();
    panel.fail = true;
    mc.next = ServiceState::received;
    auto result = loop.tick(3000);
    CHECK(!result.panel_ok && result.runtime.protocol == ServiceState::received &&
          inbox.pending() == 1);
    for (unsigned i = 0; i < 100; ++i)
        loop.tick(3000);
    CHECK(audio.samples == 3200 && !alert.active());
    mc.next = ServiceState::received;
    mc.malformed = true;
    mc.stop_fails = true;
    const auto q = messages.enqueue(Network::meshcore, "peer", "keep");
    CHECK(q.error == Error::none);
    result = loop.tick(3000);
    CHECK(result.runtime.protocol == ServiceState::fault && messages.release_pending() &&
          messages.pending() == 1);
    const auto calls = mc.calls;
    loop.tick(3000);
    CHECK(mc.calls == calls);
    mc.stop_fails = false;
    CHECK(messages.shutdown() == Error::none);
    CHECK(!tone.volume(101) && tone.volume(0));
    CHECK(tone.start(Network::meshcore));
    for (unsigned i = 0; i < 100; ++i) {
        if (tone.poll() != ToneState::playing) break;
    }
    CHECK(audio.samples == 3200 &&
          std::all_of(audio.data.begin(), audio.data.end(), [](auto x) { return x == 0; }));
    CHECK(tone.volume(60));
    CHECK(tone.start(Network::meshcore));
    audio.busy = true;
    for (unsigned i = 0; i < 255; ++i)
        CHECK(tone.poll() == ToneState::playing);
    CHECK(tone.poll() == ToneState::failed && audio.aborts == before_abort + 2);
    audio.busy = false;
    CHECK(tone.start(Network::meshcore));
    audio.bad = true;
    audio.abort_fail = true;
    CHECK(tone.poll() == ToneState::uncertain && tone.fault() && !tone.start(Network::meshcore));
    // Poll failures with unconfirmed release quarantine the whole queue, not just PCM.
    for (bool drain : {false, true}) {
        Audio a;
        pager_audio::PcmAlert t(a);
        AlertQueue q(t);
        CHECK(q.request_timer());
        q.service();
        CHECK(q.active());
        CHECK(q.request(Network::meshcore));
        if (drain) {
            for (unsigned i = 0; i < 25; ++i)
                q.service();
            a.unknown_drain = true;
        } else
            a.unknown_offer = true;
        a.abort_fail = true;
        q.service();
        CHECK(q.blocked() && !q.active() && !q.pending() && q.failures() == 1 && t.fault() &&
              a.aborts == 1);
        q.set_muted(true);
        q.set_muted(false);
        CHECK(!q.request_timer() && !q.request(Network::meshtastic));
        for (unsigned i = 0; i < 20; ++i) {
            q.service();
        }
        CHECK(a.starts == 1 && a.aborts == 1 && q.failures() == 1);
    }
    // An unknown offer with confirmed abort is a definite failure, not success;
    // the next independent alert may still start.
    {
        Audio a;
        pager_audio::PcmAlert t(a);
        AlertQueue q(t);
        CHECK(q.request_timer());
        q.service();
        CHECK(q.request(Network::meshcore));
        a.unknown_offer = true;
        q.service();
        CHECK(!q.blocked() && !q.active() && q.pending() == 1 && q.failures() == 1 &&
              a.aborts == 1);
        a.unknown_offer = false;
        q.service();
        CHECK(q.active() && a.starts == 2);
    }
    // Direct mute cancellation with unknown release must propagate uncertainty.
    {
        Audio a;
        pager_audio::PcmAlert t(a);
        CHECK(t.start_timer());
        t.mute(true);
        a.abort_fail = true;
        CHECK(t.poll() == ToneState::uncertain && t.poll() == ToneState::uncertain &&
              a.aborts == 1);
    }
    // Unknown TonePort result cannot be treated as a successful release.
    {
        struct UnknownTone final : TonePort {
            unsigned starts{};
            bool start(Network) noexcept override {
                ++starts;
                return true;
            }
            ToneState poll() noexcept override { return static_cast<ToneState>(99); }
            bool cancel() noexcept override { return false; }
        } t;
        AlertQueue q(t);
        CHECK(q.request(Network::meshcore));
        q.service();
        CHECK(q.request_timer());
        q.service();
        CHECK(q.blocked() && !q.pending() && q.failures() == 1 && !q.request_timer());
        q.service();
        CHECK(t.starts == 1);
    }
    // Countdown tone is a distinct generated PCM waveform, not RF or a fake network.
    {
        Audio a;
        pager_audio::PcmAlert t(a);
        CHECK(t.start_timer());
        for (unsigned i = 0; i < 25; ++i)
            CHECK(t.poll() == ToneState::playing);
        CHECK(t.poll() == ToneState::finished && a.samples == 3200 && a.drains == 1);
        const auto timer_pcm = a.data;
        CHECK(t.start(Network::meshcore));
        for (unsigned i = 0; i < 25; ++i)
            CHECK(t.poll() == ToneState::playing);
        CHECK(t.poll() == ToneState::finished && a.data != timer_pcm);
    }
    // Live RAM byte budgets, not an encoded packet size or RF admission claim.
    {
        Adapter a(Network::meshtastic), b(Network::meshcore);
        MessagingService m(a, b);
        Inbox i;
        Power p;
        pager_monitor::Monitor mon(p, p);
        Shell sh(m, i, mon);
        Controller c(sh);
        for (auto network : {Network::meshcore, Network::meshtastic}) {
            CHECK(sh.compose(network));
            auto f = make_frame(sh, c, 0);
            CHECK(std::string_view(f.lines[2].data()).find("Wire limit unknown") !=
                  std::string_view::npos);
            CHECK(std::string_view(f.lines[3].data()) == "> Destination (0/80 bytes RAM)" &&
                  f.focused[3]);
            CHECK(std::string_view(f.lines[6].data()) == "Message (0/160 bytes RAM)" &&
                  !f.focused[6]);
            CHECK(sh.set_destination(std::string(max_address, 'a')) && !sh.type('x'));
            CHECK(sh.focus(Field::body));
            for (std::size_t n = 0; n < max_text; ++n) {
                CHECK(sh.type('b'));
                f = make_frame(sh, c, 0);
                CHECK(std::string_view(f.lines[6].data()) ==
                          "> Message (" + std::to_string(n + 1) + "/160 bytes RAM)" &&
                      f.focused[6] && !f.focused[3]);
            }
            CHECK(!sh.type('x') && !sh.set_text(std::string(max_text + 1, 'z')) &&
                  sh.text() == std::string(max_text, 'b'));
            CHECK(sh.backspace());
            f = make_frame(sh, c, 0);
            CHECK(std::string_view(f.lines[6].data()) == "> Message (159/160 bytes RAM)");
            CHECK(sh.type('b') && sh.review());
            f = make_frame(sh, c, 0);
            CHECK(std::string_view(f.lines[2].data()).find("Wire limit unknown") !=
                  std::string_view::npos);
            CHECK(std::string_view(f.lines[3].data()) == "Destination (80/80 bytes RAM)" &&
                  !f.focused[3]);
            CHECK(std::string_view(f.lines[6].data()) == "Message (160/160 bytes RAM)" &&
                  !f.focused[6]);
            CHECK(m.pending() == 0 && sh.edit());
            CHECK(sh.backspace());
            sh.discard();
        }
    }
    // Synthetic binding only; actual Pager matrix remains unverified.
    pager_input::KeyMap map{};
    map[0] = {true, Action::confirm, 0};
    map[1] = {true, Action::toggle_saver, 0};
    pager_input::Events keys(controls, map);
    CHECK(shell.compose(Network::meshcore) && shell.set_destination("peer") &&
          shell.set_text("review") && shell.review());
    const auto pending = messages.pending();
    controls.sleep();
    CHECK(keys.keyboard(0x81) == ActionResult::consumed && controls.awake());
    CHECK(keys.keyboard(1) == ActionResult::consumed && messages.pending() == pending);
    CHECK(keys.keyboard(0) == ActionResult::consumed && !keys.fault());
    CHECK(keys.keyboard(0xff) == ActionResult::rejected && keys.fault());
    CHECK(keys.keyboard(0x81) == ActionResult::consumed && !keys.recover(false) &&
          messages.pending() == pending);
    CHECK(keys.recover(true));
    CHECK(keys.keyboard(0x81) == ActionResult::accepted && messages.pending() == pending + 1);
    CHECK(keys.keyboard(0x81) == ActionResult::consumed);
    keys.keyboard(1);
    const auto mode = controls.energy().mode;
    CHECK(keys.keyboard(0x82) == ActionResult::accepted && controls.energy().mode != mode);
    keys.keyboard(2);
    // Raw phase input uses the same existing wake/navigation gates. No GPIO assumed.
    CHECK(shell.open(Screen::home));
    const auto focus = controls.focus_index();
    CHECK(!keys.attach_encoder(0, true, 0, 10, false) &&
          !keys.attach_encoder(0, true, 0, 0, true) && keys.attach_encoder(0, true, 0, 10, true));
    CHECK(keys.detent(true) == ActionResult::rejected && controls.focus_index() == focus);
    CHECK(keys.encoder_sample(1, 0) == ActionResult::consumed &&
          keys.encoder_sample(0, 0) == ActionResult::consumed && controls.focus_index() == focus);
    for (auto phase : {1, 3, 2})
        CHECK(keys.encoder_sample(static_cast<std::uint8_t>(phase), 0) == ActionResult::consumed);
    CHECK(keys.encoder_sample(0, 0) == ActionResult::accepted && controls.focus_index() != focus);
    const auto first = controls.focus_index();
    for (auto phase : {1, 3, 2})
        CHECK(keys.encoder_sample(static_cast<std::uint8_t>(phase), 0) == ActionResult::consumed);
    CHECK(keys.encoder_sample(0, 0) == ActionResult::accepted && controls.focus_index() != first);
    const auto second = controls.focus_index();
    CHECK(keys.encoder_sample(1, 0) == ActionResult::consumed);
    controls.sleep();
    for (auto phase : {3, 2, 0, 1, 3, 2, 0})
        CHECK(keys.encoder_sample(static_cast<std::uint8_t>(phase), 0) == ActionResult::consumed);
    CHECK(controls.awake() && controls.focus_index() == second);
    controls.sleep();
    CHECK(keys.encoder_button(true) == ActionResult::consumed && controls.awake());
    keys.encoder_button(false);
    CHECK(keys.encoder_sample(0, 0) == ActionResult::consumed);
    for (auto phase : {2, 3, 1})
        CHECK(keys.encoder_sample(static_cast<std::uint8_t>(phase), 0) == ActionResult::consumed);
    CHECK(keys.encoder_sample(0, 0) == ActionResult::accepted && controls.focus_index() == first);
    CHECK(keys.encoder_sample(7, 0) == ActionResult::rejected && keys.fault() &&
          !keys.recover(false));
    CHECK(keys.recover(true) && keys.encoder_sample(1, 0) == ActionResult::consumed &&
          keys.attach_encoder(0, true, 0, 10, true));
    // Raw button only wakes after a qualified press; bounce and legacy bypass
    // cannot select the focused item. Release remains mandatory.
    controls.sleep();
    CHECK(!keys.attach_button(0, 5, 10, false) && keys.attach_button(0, 5, 10, true));
    CHECK(keys.encoder_button(true) == ActionResult::rejected && !controls.awake());
    CHECK(keys.button_sample(true, 1) == ActionResult::consumed && !controls.awake());
    CHECK(keys.button_sample(false, 2) == ActionResult::consumed && !controls.awake());
    CHECK(keys.button_sample(true, 3) == ActionResult::consumed && !controls.awake());
    CHECK(keys.button_sample(true, 8) == ActionResult::consumed && controls.awake());
    CHECK(keys.button_sample(false, 9) == ActionResult::consumed);
    CHECK(keys.button_sample(false, 14) == ActionResult::consumed);
    CHECK(keys.button_sample(true, 15) == ActionResult::consumed);
    controls.sleep();
    CHECK(keys.button_sample(true, 20) == ActionResult::consumed && !controls.awake());
    CHECK(keys.button_sample(true, 25) == ActionResult::consumed && !controls.awake());
    CHECK(keys.button_sample(false, 26) == ActionResult::consumed);
    CHECK(keys.button_sample(false, 31) == ActionResult::consumed);
    CHECK(keys.button_sample(true, 32) == ActionResult::consumed);
    CHECK(keys.button_sample(true, 37) == ActionResult::consumed && controls.awake());
    CHECK(keys.button_sample(false, std::nullopt) == ActionResult::rejected && keys.fault());
    CHECK(keys.button_sample(false, 38) == ActionResult::consumed && !keys.recover(false));
    CHECK(keys.recover(true) && keys.attach_button(40, 5, 10, true));
    // Fault injection at each of four phase positions, including final anchor.
    // A fault in either raw stream quarantines both until verified recovery.
    for (unsigned cut = 0; cut < 4; ++cut)
        for (unsigned kind = 0; kind < 3; ++kind) {
            CHECK(keys.recover(true));
            CHECK(keys.attach_encoder(0, true, 100, 10, true));
            CHECK(keys.attach_button(100, 5, 10, true));
            const auto before = controls.focus_index();
            constexpr std::array<std::uint8_t, 4> path{1, 3, 2, 0};
            for (unsigned i = 0; i < cut; ++i)
                CHECK(keys.encoder_sample(path[i], 100 + i) == ActionResult::consumed);
            const auto last = cut ? 99 + cut : 100u;
            std::optional<std::uint64_t> bad;
            if (kind == 1) bad = last - 1;
            if (kind == 2) bad = last + 11;
            CHECK(keys.encoder_sample(path[cut], bad) == ActionResult::rejected && keys.fault());
            CHECK(keys.button_sample(true, 110) == ActionResult::consumed);
            CHECK(keys.detent(true) == ActionResult::consumed && controls.focus_index() == before);
            CHECK(!keys.recover(false));
        }
    CHECK(keys.recover(true) && keys.attach_encoder(0, true, UINT64_MAX - 40, 10, true));
    CHECK(keys.encoder_sample(1, UINT64_MAX - 30) == ActionResult::consumed);
    CHECK(keys.encoder_sample(3, UINT64_MAX - 20) == ActionResult::consumed);
    CHECK(keys.encoder_sample(2, UINT64_MAX - 10) == ActionResult::consumed);
    CHECK(keys.encoder_sample(0, UINT64_MAX) == ActionResult::accepted);
    std::cout << "Raster/PCM/adapter service integration passed\n";
    return meshable_test::summary("pager_io");
}
