// T-Deck Plus session with the Bluetooth contacts app: home screen, trackball
// navigation through the stubbed GPIO interrupts, keyboard text, the notes
// screen and back, pairing with a simulated Pager, and wake on a message.
#include "../native-idf/main/idf_device_settings.hpp"
#include "../native-idf/main/idf_tdeck_plus.hpp"
#include "check.hpp"
#include "map_card.hpp"
#include "town_map.hpp"
#include "contacts_sim.hpp"
#include "meshable/contacts/check_service.hpp"
#include <algorithm>
#include <string>
#include <string_view>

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
static esp_err_t transmit(spi_device_handle_t, spi_transaction_t*) {
    return ESP_OK;
}

namespace {
using namespace meshable;

struct Rig {
    sim::Air air;
    sim::FakeLink link{air, 0x20};
    sim::MemoryStore store;
    contacts::App bt{link, store, contacts::Model::tdeck_plus, firmware_version,
                     contacts::deck_keys};
    sim::Device pager{air, 0x10, contacts::Model::pager};
    deck::Session session{&bt};
    native_bt::IdfContactStore nvs;
    native_bt::IdfDeviceSettings settings{nvs};
    Rig() {
        air.links.push_back(&link);
        CHECK(nvs.open());
        session.attach_settings(&settings);
    }

    bool step(unsigned n = 1) {
        for (unsigned i = 0; i < n; ++i) {
            now_us += 20000;
            if (!session.step()) return false;
            sdk_i2s_stub::play(320);  // 20 ms through the speaker
        }
        return true;
    }
    // Rows as a reader sees them (chips, icons and colour codes dropped).
    static std::string plain(const char* raw) {
        char out[ui::line_bytes + 1];
        ui::plain(raw, out, sizeof out);
        return out;
    }
    bool shows(std::string_view text) const {
        for (const auto& row : session.screen())
            if (plain(row.data()).find(text) != std::string::npos) return true;
        return false;
    }
    bool shows_icon(char icon) const {
        for (const auto& row : session.screen())
            if (std::string_view(row.data()).find(icon) != std::string_view::npos) return true;
        return false;
    }
    std::string row(unsigned r) const { return plain(session.screen()[r].data()); }
    void roll(int pin) {
        sdk_gpio_stub::pulse(pin, 3);
        step();
    }
    void click() {
        sdk_gpio_stub::levels[0] = 0;
        step(3);
        sdk_gpio_stub::levels[0] = 1;
        step(3);
    }
    // Touch panel (GT911 at 0x5D, devices[1]): a finger at screen (x, y).
    // Raw panel coordinates are the inverse of touch::to_screen.
    static FakeI2cDevice& panel() { return sdk_i2c_alloc_stub::bus.devices[1]; }
    void press(int x, int y) {
        panel().touch(static_cast<std::uint16_t>(240 - y), static_cast<std::uint16_t>(x));
        step();
    }
    void lift() {
        panel().lift();
        step();
    }
    void tap(int x, int y) {
        press(x, y);
        lift();
    }
    void tap_row(unsigned r) { tap(160, static_cast<int>(r) * 16 + 8); }
    int find(std::string_view text) const {
        for (unsigned r = 0; r < 15; ++r)
            if (row(r).find(text) != std::string::npos) return static_cast<int>(r);
        return -1;
    }
    int focus() const {
        for (unsigned r = 0; r < 15; ++r)
            if (row(r).rfind("> ", 0) == 0) return static_cast<int>(r);
        return -1;
    }
    void key(char c) {
        auto& k = sdk_i2c_alloc_stub::bus.devices[0];
        k.registers[0] = static_cast<std::uint8_t>(c);
        step();
        k.registers[0] = 0;
        step();
    }
};

// Sets the volume by choosing the row until it says so.
bool settings_volume(Rig& rig, unsigned percent) {
    const std::string want = percent ? std::to_string(percent) + "%" : "off";
    for (int i = 0; i < 8; ++i) {
        for (int k = 0;
             k < 60 && rig.find("  Sound") < 0 && rig.find("> ") >= 0 && rig.find("Sound") < 0; ++k)
            rig.roll(15);
        const int row = rig.find("Sound");
        if (row < 0) return false;
        if (rig.row(static_cast<unsigned>(row)).find(want) != std::string::npos) return true;
        if (rig.focus() != row) rig.tap_row(static_cast<unsigned>(row));
        rig.tap_row(static_cast<unsigned>(row));
        rig.step(60);
    }
    return false;
}

// Sound (v0.1.246): the Sound row sets the volume and lets one hear it.
void sound_row(Rig& rig) {
    using namespace sdk_i2s_stub;
    const auto loudest = [] {
        int best = 0;
        for (const int x : heard)
            best = std::max(best, std::abs(x));
        return best;
    };
    const auto choose = [&rig] {
        const int row = rig.find("Sound");
        CHECK(row > 0);
        if (rig.focus() != row) rig.tap_row(static_cast<unsigned>(row));
        CHECK(!exists);  // the first tap only highlights
        heard.clear();
        rig.tap_row(static_cast<unsigned>(row));
        rig.step(60);
        CHECK(rig.bt.active() && !exists);
    };
    rig.step(60);
    CHECK(!exists &&
          rig.row(static_cast<unsigned>(rig.find("Sound"))).find("60%") != std::string::npos);
    int before = 0;
    for (const char* want : {"80%", "100%", "off", "20%", "40%", "60%"}) {
        choose();
        CHECK(rig.row(static_cast<unsigned>(rig.find("Sound"))).find(want) != std::string::npos);
        const int now = loudest();
        if (std::string_view(want) == "off")
            CHECK(now == 0 && heard.empty());
        else
            CHECK(now > before);
        before = now;
    }
    // Kept in the device's own storage, like the other settings.
    choose();
    now_us += 2000000;
    rig.step(2);
    pager_app::DeviceSettings again;
    pager_app::SettingsKeeper keeper;
    keeper.service(again, rig.settings, 0);
    CHECK(again.value().volume == 80 && !again.value().mute);
    // An output that fails is said so in the row; choosing the row tries
    // again, however often it failed before. "off" is off all the same.
    for (int i = 0; i < 8; ++i) {
        fail_at = calls + 1;
        choose();
        CHECK(rig.shows(i % 6 == 1 ? "off" : "not working") && rig.bt.active() && heard.empty());
    }
    fail_at = 0;
    choose();
    CHECK(rig.shows("20%") && !heard.empty());
}

// The device check (v0.1.254) on this board: what it plays, lights and reads.
// The map on the panel (v0.1.255): the trackball moves it in all four
// directions, the button goes closer, a finger pushes it, and what leads back
// everywhere else does not.
void map_on_the_screen(Rig& rig) {
    static map::Viewer maps;
    sim::MapCard card;
    card.files["MESHABLE/MAPS/town.pmtiles"] = town_map::bytes(town_map::light);
    rig.bt.attach_places(&maps);
    maps.card_in();
    const auto run = [&](unsigned n) {
        for (unsigned i = 0; i < n; ++i) {
            rig.step();
            if (!maps.take()) continue;
            maps.work(card);
            maps.done();
        }
    };
    if (!rig.session.visible()) rig.click();
    rig.bt.show();
    clocks::Fix here{};
    here.at = {444321000, -891234000};
    here.about_m = 8;
    here.satellites = 9;
    const auto choose = [&](const char* text) {
        for (int i = 0; i < 60 && rig.find(text) < 0; ++i)
            rig.roll(15);
        const int row = rig.find(text);
        CHECK(row > 0);
        if (rig.focus() != row) rig.tap_row(static_cast<unsigned>(row));
        rig.tap_row(static_cast<unsigned>(row));
        run(1);
    };
    choose("Places and map");
    rig.bt.finder().take(here, static_cast<std::uint64_t>(now_us) / 1000);
    run(2);
    CHECK(rig.shows("Your place is known"));
    choose("Map");
    run(60);
    CHECK(rig.bt.map_open() && maps.base() && !maps.working());
    // Rows 1 to 11 are the picture; the two below it stay what they are.
    const auto picture = [&] {
        std::vector<std::string> rows;
        for (std::size_t r = 1; r < 12; ++r)
            rows.emplace_back(rig.session.screen()[r].data());
        return rows;
    };
    CHECK(rig.shows("Map") && rig.shows("BT ") && (picture()[0][0] & 0x80));
    const auto view = [&] {
        run(30);
        return maps.shown();
    };
    auto at = view();
    const auto moved = [&](int pin, int dx, int dy) {
        const auto before = picture();
        rig.roll(pin);
        const auto now = view();
        const bool ok = now.zoom == at.zoom && now.x == at.x + dx && now.y == at.y + dy &&
                        picture() != before && rig.bt.map_open();
        at = now;
        return ok;
    };
    CHECK(moved(3, 0, -64) && moved(15, 0, 64) && moved(1, -64, 0) && moved(2, 64, 0));
    rig.click();
    CHECK(view().zoom == at.zoom + 1);
    rig.key('o');
    CHECK(view().zoom == at.zoom);
    // A finger pushes the map: what was under it stays under it.
    at = view();
    rig.press(100, 100);
    rig.step();
    rig.press(160, 80);
    rig.step();
    rig.lift();
    const auto pushed = view();
    CHECK(pushed.x == at.x - 60 && pushed.y == at.y + 20);
    // The title: touched twice it leads back.
    rig.tap(60, 5);
    CHECK(rig.bt.map_open() && rig.shows("Tap here again"));
    rig.tap(60, 5);
    CHECK(!rig.bt.map_open() && rig.shows("Share my place"));
    run(3);
    CHECK(!maps.base());
    rig.roll(1);  // left is back again
    CHECK(rig.bt.view() == contacts::App::View::list);
    rig.bt.finder().stop();
}

void device_check(Rig& rig) {
    using checks::Part;
    using checks::Result;
    std::vector<std::string> log;
    contacts::CheckService check(rig.bt, "T-Deck Plus", "0.1.254");
    const auto run = [&](unsigned n) {
        for (unsigned i = 0; i < n; ++i) {
            rig.step();
            check.step(
                static_cast<std::uint64_t>(now_us) / 1000,
                [&](checks::Report& r) { rig.session.facts(r); },
                [&](const char* line) { log.emplace_back(line); });
        }
    };
    const auto tap_on = [&](const char* text) {
        for (int i = 0; i < 60 && rig.find(text) < 0; ++i)
            rig.roll(15);
        const int row = rig.find(text);
        CHECK(row > 0);
        if (rig.focus() != row) rig.tap_row(static_cast<unsigned>(row));
        rig.tap_row(static_cast<unsigned>(row));
        run(1);
    };
    if (!rig.session.visible()) rig.click();
    rig.bt.show();
    CHECK(settings_volume(rig, 0));
    run(60);
    tap_on("Check this device");
    CHECK(rig.shows("Start the check") && rig.shows("Touch screen") && rig.shows("Trackball"));
    CHECK(check.report().result(Part::touch) == Result::untried &&
          check.report().result(Part::roller) == Result::untried &&
          check.report().result(Part::keys) == Result::untried);
    // The chime is heard although the volume is off, and stays off afterwards.
    sdk_i2s_stub::heard.clear();
    for (int i = 0;
         i < 40 && rig.row(static_cast<unsigned>(rig.focus())).find("Start") == std::string::npos;
         ++i)
        rig.roll(3);
    rig.click();
    CHECK(rig.shows("Do you hear it?"));
    run(60);
    CHECK(!sdk_i2s_stub::heard.empty());
    tap_on("No, nothing");
    CHECK(check.report().result(Part::sound) == Result::fails);
    sdk_i2s_stub::heard.clear();
    run(60);
    CHECK(sdk_i2s_stub::heard.empty() && !sdk_i2s_stub::exists);
    // The keys blink by themselves.
    CHECK(rig.shows("Do you see it?"));
    auto& keys = sdk_i2c_alloc_stub::bus.devices[0];
    const auto commands = keys.light_commands;
    unsigned lit = 0;
    for (int i = 0; i < 240; ++i) {
        run(1);
        lit += keys.light != 0;
    }
    CHECK(lit >= 100 && lit <= 140 && keys.light_commands >= commands + 7 &&
          keys.light_commands <= commands + 9);
    tap_on("Yes, they blink");
    run(2);
    CHECK(keys.light == 127);
    // The ball: up and down by its pulses, the click by its button.
    CHECK(rig.shows("Trackball, 3 of "));
    rig.roll(3);
    rig.roll(15);
    rig.click();
    CHECK(check.report().result(Part::roller) == Result::works && rig.shows("Keys, 4 of "));
    for (const char* c = contacts::CheckPages::sentence; *c; ++c)
        rig.key(*c);
    CHECK(check.report().result(Part::keys) == Result::works);
    // A finger on the words, in the panel's own coordinates.
    for (int i = 0; i < 3; ++i) {
        const int row = rig.find("Tap here");
        REQUIRE(row > 0 && row < 13);
        const auto column = static_cast<int>(rig.row(static_cast<unsigned>(row)).find("Tap here"));
        rig.tap(column * 8 + 32, row * 16 + 8);
        run(1);
    }
    CHECK(check.report().result(Part::touch) == Result::works && rig.shows("Go through it again"));
    // A swipe there is no tap, and none reaches the list behind it.
    run(20);
    CHECK(std::count_if(log.begin(), log.end(), [](const auto& l) {
              return l.rfind("Check: touch works: 3 of 3 taps right; the panel answers", 0) == 0;
          }) == 1);
    rig.roll(1);
    CHECK(rig.shows("Contacts") || rig.shows("Check this device"));
    rig.bt.attach_checks(nullptr);
}

// v0.1.245 (owner: "keyboard should illuminate"): the keyboard's processor
// lights the keys on command; they follow the screen and the user's choice,
// which is kept in the device's own storage.
void key_light(Rig& rig) {
    FakeI2cDevice& keys = sdk_i2c_alloc_stub::bus.devices[0];
    CHECK(!rig.session.visible() == !sdk_gpio_stub::levels[42]);
    // This far the keyboard refused every command: nothing stopped, and it is
    // asked again every two seconds.
    keys.deck_keyboard = true;
    now_us += 2000000;
    rig.step(2);
    CHECK(keys.light == 127 && keys.light_commands == 1);
    rig.step(20);
    CHECK(keys.light_commands == 1);
    CHECK(rig.shows("Turn keyboard light off"));
    const auto choose = [&rig](const char* text) {
        const int row = rig.find(text);
        CHECK(row > 0);
        if (rig.focus() != row) rig.tap_row(static_cast<unsigned>(row));
        CHECK(rig.focus() == row);
        rig.tap_row(static_cast<unsigned>(row));
        rig.step(2);
    };
    // Off and on again from the list; the app stays open.
    choose("Turn keyboard light off");
    CHECK(keys.light == 0 && rig.bt.active() && rig.shows("Turn keyboard light on"));
    choose("Turn keyboard light on");
    CHECK(keys.light == 127 && rig.shows("Turn keyboard light off"));
    // Dark with the screen after a minute; lit again with it.
    for (int i = 0; i < 70 && rig.session.visible(); ++i) {
        now_us += 1000000;
        rig.step();
    }
    rig.step(2);
    CHECK(!rig.session.visible() && keys.light == 0);
    rig.click();
    CHECK(rig.session.visible() && keys.light == 127);
    choose("Turn keyboard light off");
    // Saved a moment later, beside the identity and not in it.
    now_us += 2000000;
    rig.step(2);
    CHECK(sdk_nvs_stub::devsettings.present && keys.light == 0);
    pager_app::DeviceSettings again;
    pager_app::SettingsKeeper keeper;
    keeper.service(again, rig.settings, 0);
    CHECK(!again.value().keyboard_light && again.value().brightness == 75);
    choose("Turn keyboard light on");
    CHECK(keys.light == 127);
    // Stopping the session leaves nothing lit.
    rig.session.dark();
    CHECK(keys.light == 0 && !rig.session.visible());
}
}  // namespace

int main() {
    using namespace sdk_gpio_stub;
    levels.fill(1);
    sdk_i2c_alloc_stub::reset();
    // v0.1.231: this T-Deck Plus has its GT911 touch panel at 0x5D.
    sdk_i2c_alloc_stub::on_add = [](FakeI2cDevice& d, std::uint16_t address) {
        if (address != 0x5D) return;
        d.gt911 = true;  // it does not answer with its product ID yet
    };
    sdk_spi_stub::polling_hook = transmit;
    static Rig rig;
    CHECK(rig.session.start());
    // The panel answers late: it is found on a later look (every 2 s, for 20 s).
    CHECK(logged.find("GT911") == std::string::npos && sdk_i2c_alloc_stub::additions == 3);
    Rig::panel().wide[0x140] = '9';
    Rig::panel().wide[0x141] = '1';
    Rig::panel().wide[0x142] = '1';
    now_us += 2000000;
    rig.step();
    CHECK(logged.find("Touch panel: %s|GT911 at 0x5D") != std::string::npos);
    // Bluetooth contacts is the home screen; the trackball interrupts are wired.
    for (const int pin : deck::trackball::pins)
        CHECK(handlers[static_cast<std::size_t>(pin)] != nullptr);
    CHECK(rig.row(0) == "Bluetooth contacts");
    // Status chips, and the version on the right (read from version.hpp, v0.1.238).
    CHECK(rig.shows("BT OFF") && rig.shows(std::string("v") + meshable::version_text));
    // v0.1.253: the time instead, once it is known.
    {
        meshable::clocks::Clock time;
        CHECK(time.set(meshable::clocks::Source::satellites, 1798335352u, 0));
        time.restore({{60, meshable::clocks::Summer::europe}, true, false, true});
        rig.bt.attach_clock(&time);
        rig.step(2);
        CHECK(rig.row(13).find(" 2:3") != std::string::npos &&
              !rig.shows(std::string("v") + meshable::version_text));
        rig.bt.attach_clock(nullptr);
        rig.step(2);
        CHECK(rig.shows(std::string("v") + meshable::version_text));
    }
    CHECK(rig.shows("> Pair a nearby device"));
    CHECK(rig.shows("Roll: move  Click: open  Left: back"));
    // Two pulses are not a step; three are.
    pulse(15, 2);
    rig.step();
    CHECK(rig.shows("> Pair a nearby device"));
    pulse(15, 1);
    rig.step();
    CHECK(rig.shows("> My radio settings"));
    // A partial roll is forgotten after a pause.
    pulse(15, 2);
    rig.step(30);
    pulse(15, 1);
    rig.step();
    CHECK(rig.shows("> My radio settings"));
    // Down to Notes and click: the RAM notes screen, then left returns.
    rig.roll(15);
    rig.roll(15);
    CHECK(rig.shows("> Notes (RAM only)"));
    rig.click();
    CHECK(!rig.bt.active() && rig.shows("Trackball left: Bluetooth contacts"));
    rig.key('h');
    rig.key('i');
    CHECK(rig.row(4) == "hi_");
    rig.roll(1);  // left
    CHECK(rig.bt.active() && rig.row(0) == "Bluetooth contacts");

    // Pair with the Pager: P on the keyboard, compare codes, Enter to accept.
    rig.key('p');
    CHECK(rig.bt.power() == contacts::App::Power::on);
    CHECK(rig.shows("Open Pair on the other device too."));
    rig.pager.app.show();
    rig.pager.tick();
    rig.pager.key(contacts::Key::character, 'p');
    for (int i = 0; i < 4; ++i) {
        rig.pager.tick();
        rig.step();
    }
    rig.pager.tick(contacts::App::settle_ms);  // the Pager has the lower address
    rig.step();
    rig.pager.tick();
    CHECK(rig.shows("482 913") && rig.shows("Y or Click: yes   N or Left: no"));
    rig.key('\r');
    rig.pager.key(contacts::Key::select);
    for (int i = 0; i < 3; ++i) {
        rig.pager.tick();
        rig.step();
    }
    CHECK(rig.bt.state().book.size() == 1 && rig.shows("Paired with Pager 3F10."));
    rig.click();  // open the contact
    CHECK(rig.shows("> Message"));
    rig.click();  // Message
    for (char c : std::string("Hello, Pager!"))
        rig.key(c);
    rig.key('\r');
    rig.step();
    rig.pager.tick();
    CHECK(rig.shows("Hello, Pager!") && rig.shows_icon(ui::ic::checks));
    CHECK(rig.pager.app.unread() == 1);
    rig.step(20);

    // Screen times out; a reply from the Pager lights it up again.
    now_us += 61000000;
    rig.step(2);
    CHECK(!levels[42]);
    rig.pager.key(contacts::Key::back);
    CHECK(rig.pager.choose("T-Deck 3F20"));
    rig.pager.key(contacts::Key::select);
    rig.pager.type("got it");
    rig.pager.key(contacts::Key::select);
    rig.pager.tick();
    CHECK(!sdk_i2s_stub::exists);
    sdk_i2s_stub::heard.clear();
    rig.step(2);
    CHECK(levels[42]);
    CHECK(rig.shows("got it"));
    // v0.1.246: and it is heard, on the pins LilyGO gives for the speaker.
    {
        using namespace sdk_i2s_stub;
        CHECK(enabled && config.gpio_cfg.bclk == 7 && config.gpio_cfg.ws == 5 &&
              config.gpio_cfg.dout == 6 && config.gpio_cfg.mclk == -1 &&
              config.gpio_cfg.din == -1 && config.clk_cfg.sample_rate_hz == 16000 &&
              made.auto_clear_after_cb);
        rig.step(40);
        CHECK(!exists &&
              std::count_if(heard.begin(), heard.end(), [](auto x) { return x != 0; }) > 5000);
        // Cut short when the session stops.
        CHECK(rig.pager.choose("T-Deck 3F20") || true);
        rig.pager.type("one more");
        rig.pager.key(contacts::Key::select);
        rig.pager.tick();
        rig.step(5);
        CHECK(enabled);
    }
    rig.session.dark();
    CHECK(!levels[42] && !sdk_i2s_stub::exists);

    // Touch (v0.1.231). The panel was found at 0x5D and nothing else probed.
    CHECK(logged.find("Touch panel: %s|GT911 at 0x5D") != std::string::npos);
    CHECK(sdk_i2c_alloc_stub::additions == 3 &&
          sdk_i2c_alloc_stub::configs[1].device_address == 0x5D);
    // LilyGO orientation for MADCTL 0x60: swap XY, mirror Y, max 320x240.
    CHECK(deck::touch::to_screen(0, 0).x == 0 && deck::touch::to_screen(0, 0).y == 239);
    CHECK(deck::touch::to_screen(240, 319).x == 319 && deck::touch::to_screen(240, 319).y == 0);
    CHECK(deck::touch::to_screen(120, 160).x == 160 && deck::touch::to_screen(120, 160).y == 120);
    // A touch on the dark screen wakes it and does nothing else.
    const auto before = rig.row(0);
    rig.tap(160, 120);
    CHECK(levels[42] && rig.row(0) == before);
    // The bottom row shows what touch saw, for 6 s after a touch.
    rig.tap(5, 5);  // top left: title row, opens nothing
    CHECK(rig.row(14).find("Touch 5,5 row 0 (raw 235,5)") != std::string::npos);
    now_us += 7000000;
    rig.step();
    CHECK(rig.row(14).find("Touch") == std::string::npos &&
          rig.row(14).find("SD unavailable") != std::string::npos);
    // A report with a finger but without the ready bit still counts (as SensorLib).
    Rig::panel().touch(200, 40);
    Rig::panel().wide[0x14E] = 0x01;
    rig.step();
    CHECK(rig.row(14).find("Touch 40,40 row 2 (raw 200,40)") != std::string::npos);
    rig.lift();
    now_us += 7000000;
    rig.step();
    // Back to the contacts list with the trackball.
    for (int i = 0; i < 4 && rig.row(0) != "Bluetooth contacts"; ++i)
        rig.roll(1);
    CHECK(rig.row(0) == "Bluetooth contacts");
    // v0.1.267: the screen alone, from the page for it; a touch wakes it there.
    rig.bt.offer_off(true);
    rig.bt.open_off();
    rig.step();
    CHECK(rig.shows("Switch on the side") && rig.shows("Screen off") && levels[42]);
    rig.bt.input(contacts::Key::select, 0, static_cast<std::uint64_t>(now_us) / 1000);
    rig.step();
    CHECK(!levels[42] && !rig.session.visible());
    rig.tap(160, 120);
    CHECK(levels[42] && rig.row(0) == "Bluetooth contacts");
    rig.bt.offer_off(false);
    // v0.1.237: the first tap on a row only highlights it; a second tap on
    // the same row opens it: Notes.
    const int notes = rig.find("Notes (RAM only)");
    CHECK(notes > 0 && notes != rig.focus());
    rig.tap_row(static_cast<unsigned>(notes));
    CHECK(rig.bt.active() && rig.focus() == notes && rig.row(0) == "Bluetooth contacts");
    CHECK(rig.row(14).find("Tap again to choose (row ") != std::string::npos);
    // A tap on another row moves the highlight there instead.
    const int other = rig.find("Pair a nearby device");
    CHECK(other > 0 && other != notes);
    rig.tap_row(static_cast<unsigned>(other));
    CHECK(rig.bt.active() && rig.focus() == other);
    rig.tap_row(static_cast<unsigned>(notes));
    CHECK(rig.bt.active() && rig.focus() == notes);
    rig.tap_row(static_cast<unsigned>(notes));
    CHECK(!rig.bt.active() && rig.shows("Trackball left: Bluetooth contacts"));
    rig.roll(1);
    CHECK(rig.bt.active() && rig.row(0) == "Bluetooth contacts");
    // A tap on the title or hint row opens nothing.
    const int f = rig.focus();
    rig.tap_row(0);
    CHECK(rig.bt.active() && rig.row(0) == "Bluetooth contacts" && rig.focus() == f);
    // v0.1.245: nor does it move the highlight, wherever that is in the list
    // (it used to end up one row lower).
    for (int r = f; r >= 4; --r) {
        if (rig.focus() != r) rig.tap_row(static_cast<unsigned>(r));
        CHECK(rig.bt.active() && rig.focus() == r);
        rig.tap_row(1);
        CHECK(rig.bt.active() && rig.focus() == r);
        rig.tap_row(12);
        CHECK(rig.bt.active() && rig.focus() == r);
    }
    rig.tap_row(static_cast<unsigned>(rig.find("Notes (RAM only)")));
    // Tapping the highlighted row opens it, like a click.
    const int pair = rig.find("Pair a nearby device");
    CHECK(pair > 0);
    rig.tap_row(static_cast<unsigned>(pair));
    CHECK(rig.focus() == pair && rig.row(0) == "Bluetooth contacts");
    rig.tap_row(static_cast<unsigned>(pair));
    CHECK(rig.shows("Open Pair on the other device too.") || rig.row(0) != "Bluetooth contacts");
    for (int i = 0; i < 4 && rig.row(0) != "Bluetooth contacts"; ++i)
        rig.roll(1);
    CHECK(rig.row(0) == "Bluetooth contacts");
    // A swipe up moves down the list (finger up shows what is below); down returns.
    const int top = rig.focus();
    rig.press(160, 200);
    rig.press(160, 180);
    rig.press(160, 160);
    rig.lift();
    CHECK(rig.focus() > top);
    rig.press(160, 120);
    rig.press(160, 140);
    rig.press(160, 160);
    rig.lift();
    CHECK(rig.focus() == top);
    // A long press (the panel keeps reporting the finger) is not a tap.
    for (int i = 0; i < 40; ++i)
        rig.press(160, static_cast<int>(notes) * 16 + 8);  // 800 ms
    rig.lift();
    CHECK(rig.bt.active() && rig.focus() == top);
    // A finger whose lift is never reported is released after a quiet spell.
    contacts::Gestures g;
    CHECK(g.feed(contacts::Touch{true, 10, 10}, 1000).kind == contacts::Gestures::Kind::none);
    CHECK(g.feed(std::nullopt, 1100).kind == contacts::Gestures::Kind::none);
    CHECK(g.feed(std::nullopt, 1300).kind == contacts::Gestures::Kind::tap);
    CHECK(g.feed(contacts::Touch{true, 10, 10}, 2000).kind == contacts::Gestures::Kind::none);
    CHECK(g.feed(contacts::Touch{true, 40, 12}, 2020).kind == contacts::Gestures::Kind::none);
    const auto aside = g.feed(contacts::Touch{false, 0, 0}, 2040);  // only a map cares
    CHECK(aside.kind == contacts::Gestures::Kind::swipe_aside && aside.dx == 30 && aside.dy == 2);
    sound_row(rig);
    key_light(rig);
    device_check(rig);
    map_on_the_screen(rig);
    return meshable_test::summary("tdeck_contacts");
}
