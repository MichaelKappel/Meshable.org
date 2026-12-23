// T-Deck Plus session with the Bluetooth contacts app: home screen, trackball
// navigation through the stubbed GPIO interrupts, keyboard text, the notes
// screen and back, pairing with a simulated Pager, and wake on a message.
#include "../native-idf/main/idf_tdeck_plus.hpp"
#include "check.hpp"
#include "contacts_sim.hpp"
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
    Rig() { air.links.push_back(&link); }

    bool step(unsigned n = 1) {
        for (unsigned i = 0; i < n; ++i) {
            now_us += 20000;
            if (!session.step()) return false;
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
    rig.step(2);
    CHECK(levels[42]);
    CHECK(rig.shows("got it"));
    rig.session.dark();
    CHECK(!levels[42]);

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
    CHECK(g.feed(contacts::Touch{false, 0, 0}, 2040).kind ==
          contacts::Gestures::Kind::none);  // sideways drag
    return meshable_test::summary("tdeck_contacts");
}
