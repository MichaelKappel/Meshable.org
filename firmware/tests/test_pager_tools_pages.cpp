// Device tools on the Pager's legible tier (v0.1.219 Home, v0.1.220 every
// other shell screen): words come from the shell's own frame, keycaps name
// the Pager's physical keys, filler is dropped, states that change what the
// device does become chips, and each screen has a reviewed pixel golden
// matching the screen gallery (tools/ui_gallery, pager-0N-tools-*.png).
// MESHABLE_SCREENSHOTS=<dir> writes each screen as a PPM for review.
#include "check.hpp"
#include "app/home_page.hpp"
#include "app/shell_page.hpp"
#include "meshable/ui/render.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace meshable;
using pager_app::Action;
using pager_app::Screen;

namespace {
struct NoRadio final : dualmesh::IProtocol {
    explicit NoRadio(dualmesh::Network n) : n_(n) {}
    dualmesh::Network n_;
    std::uint32_t tx_epoch() const noexcept override { return 1; }
    dualmesh::Error admit_tx(const dualmesh::Message&) noexcept override {
        return dualmesh::Error::none;
    }
    dualmesh::Network network() const noexcept override { return n_; }
    bool start() noexcept override { return true; }
    bool stop() noexcept override { return true; }
    dualmesh::Error submit(const dualmesh::Message&) noexcept override {
        return dualmesh::Error::offline;
    }
    dualmesh::ServiceState service(dualmesh::DecodedMessage&) noexcept override {
        return dualmesh::ServiceState::idle;
    }
};
struct NoPower final : pager_power::RegisterIo, pager_gauge::WordReader {
    bool read(std::uint8_t, std::uint8_t&) noexcept override { return false; }
    bool write(std::uint8_t, std::uint8_t) noexcept override { return false; }
    bool read(std::uint8_t, std::uint8_t&, std::uint8_t&) noexcept override { return false; }
};

struct Bench {
    NoRadio mt{dualmesh::Network::meshtastic}, mc{dualmesh::Network::meshcore};
    dualmesh::MessagingService messages{mt, mc};
    dualmesh::Inbox inbox;
    NoPower power;
    pager_monitor::Monitor monitor{power, power};
    pager_app::Shell shell{messages, inbox, monitor};
    pager_app::Controller controls{shell};
    void press(Action a) {
        controls.key(5, true, a);
        controls.key(5, false, a);
    }
    void open(std::size_t home_item) {
        for (std::size_t i = 0; i < home_item; ++i)
            controls.rotate(true);
        press(Action::select);
    }
    bool page(ui::Page& p) {
        const auto frame = pager_app::make_frame(shell, controls, 1000);
        return pager_app::legible_shell(frame, shell, controls, p);
    }
};

ui::Screen laid(const ui::Page& p) {
    ui::Screen s{};
    ui::layout(p, ui::pager_legible.rows, s);
    char left[ui::line_bytes + 1]{};
    std::memcpy(left, s.rows[0].text.data(), s.rows[0].size());
    ui::spread(s.rows[0], s.rows[0].role, left, "87% ");  // as the gallery
    return s;
}
std::string row(const ui::Screen& s, std::size_t r) {
    char out[ui::line_bytes + 1];
    ui::plain(s.rows[r].text.data(), out, sizeof out);
    return out;
}
bool shows(const ui::Screen& s, const char* text) {
    for (std::size_t r = 0; r < s.count; ++r)
        if (row(s, r).find(text) != std::string::npos) return true;
    return false;
}
std::uint32_t golden(const char* name, const ui::Screen& s, std::uint32_t expected) {
    const auto& tier = ui::pager_legible;
    std::vector<ui::Pixel> px(std::size_t{tier.width} * tier.height, ui::night.surface);
    for (std::size_t r = 0; r < s.count && r < tier.rows; ++r)
        ui::render_row(tier, ui::night, std::string_view(s.rows[r].text.data()), s.rows[r].role, 0,
                       tier.cell_h, px.data() + r * tier.cell_h * tier.width, s.tone);
    if (const char* dir = std::getenv("MESHABLE_SCREENSHOTS")) {
        const std::string path = std::string(dir) + "/" + name + ".ppm";
        if (FILE* f = std::fopen(path.c_str(), "wb")) {
            std::fprintf(f, "P6\n%u %u\n255\n", tier.width, tier.height);
            for (const auto p : px) {
                const unsigned char rgb[3] = {static_cast<unsigned char>((p >> 11) << 3),
                                              static_cast<unsigned char>(((p >> 5) & 63) << 2),
                                              static_cast<unsigned char>((p & 31) << 3)};
                std::fwrite(rgb, 1, 3, f);
            }
            std::fclose(f);
        }
    }
    std::uint32_t h = 2166136261u;
    for (const auto p : px) {
        h ^= p;
        h *= 16777619u;
    }
    if (h != expected) std::printf("screenshot %s: 0x%08x (expected 0x%08x)\n", name, h, expected);
    CHECK(h == expected);
    return h;
}

void hint_rows_name_physical_keys() {
    using pager_app::shell_page::as_hint;
    using pager_app::shell_page::translate;
    char t[ui::line_bytes + 1], out[ui::line_bytes + 1];
    auto hint = [&](const char* row) {
        translate(row, t, sizeof t);
        return as_hint(t, out, sizeof out);
    };
    CHECK(hint("Wheel: duration | Select: start") &&
          std::strcmp(out, "Wheel: duration  Enter: start") == 0);
    CHECK(hint("Wheel/Select: RX details | Back: home") &&
          std::strcmp(out, "Wheel or Enter: RX details  ALT: home") == 0);
    // v0.1.221: the actions with no key of their own are ALT chords.
    CHECK(hint("Confirm: cancel | Back: keep running") &&
          std::strcmp(out, "ALT+Enter: cancel  ALT: keep running") == 0);
    CHECK(hint("Back: pause | Discard: review | Save draft shortcut") &&
          std::strcmp(out, "ALT: pause  ALT+X: discard  ALT+S: save") == 0);
    CHECK(hint("Dismiss: review draft removal") &&
          std::strcmp(out, "ALT+D: review draft removal") == 0);
    CHECK(hint("Resume: saved draft") && std::strcmp(out, "ALT+R: saved draft") == 0);
    CHECK(!hint("Select opens review; one active network") &&
          std::strcmp(t, "Enter opens review; one active network") == 0);
    translate("Confirm queues only; Back edits", t, sizeof t);
    CHECK(std::strcmp(t, "ALT+Enter queues only; ALT edits") == 0);
    translate("Save draft key: review copy to RAM history", t, sizeof t);
    CHECK(std::strcmp(t, "ALT+S: review copy to RAM history") == 0);
    // Only whole words at a phrase start: "Background", "Selected" stay.
    translate("Background | Selected: 2 | Backup: OFF", t, sizeof t);
    CHECK(std::strcmp(t, "Background | Selected: 2 | Backup: OFF") == 0);
    CHECK(!hint("Wheel / Type filter | Confirm scope | Losses: 0"));
    char shown[ui::line_bytes + 1];
    pager_app::shell_page::decorate("Keyboard light: ON | Mute: OFF", shown, sizeof shown);
    char plain[ui::line_bytes + 1];
    ui::plain(shown, plain, sizeof plain);
    CHECK(std::string(plain) == "Keyboard light:  ON  - Mute:  OFF ");
    CHECK(std::strchr(shown, ui::mk::ok) && std::strchr(shown, ui::mk::key));
}

void screens() {
    struct Case {
        const char* name;
        std::size_t item;
        const char* title;
        const char* body;
        std::uint32_t hash;
    };
    // Reviewed renders (v0.1.220); settings here keeps focus on Brightness.
    const Case cases[] = {
        {"tools_networks", 0, "Networks", "Offline / Recover", 0xea6c858f},
        {"tools_compose", 1, "Compose", "Destination", 0x0e1e2f28},
        {"tools_inbox", 3, "Inbox", "Inbox empty", 0xd85d3beb},
        {"tools_power", 4, "Power monitor", "Charger not responding", 0xbf40ab69},
        {"tools_diagnostics", 5, "Diagnostics", "Tone failures: 0", 0x7dfa9aea},
        {"tools_settings", 6, "Device settings", "Keyboard light", 0x418b4869},
        {"tools_sd_workspace", 7, "SD workspace", "Workspace unavailable", 0x7cfdb1e5},
        {"tools_timer", 8, "Countdown", "1 minute", 0xcd69c53e},
    };
    for (const auto& c : cases) {
        Bench b;
        b.open(c.item);
        ui::Page p{};
        REQUIRE(b.page(p));
        const auto s = laid(p);
        CHECK(row(s, 0).find(c.title) != std::string::npos);
        CHECK(shows(s, c.body));
        // Never compact filler, never logical-only Back/Select keycaps.
        CHECK(!shows(s, "independent of display") && !shows(s, "Saver shortcut"));
        CHECK(row(s, s.count - 1).find("Back:") == std::string::npos);
        CHECK(row(s, s.count - 1).find("Select:") == std::string::npos);
        // Nothing reaches the scroll-cue column.
        for (std::size_t r = 1; r + 1 < s.count; ++r)
            CHECK(ui::visible(s.rows[r].text.data()) <= ui::page_cols);
        golden(c.name, s, c.hash);
    }
    CHECK(!shows(laid([] {
                     Bench b;
                     b.open(8);
                     ui::Page p{};
                     b.page(p);
                     return p;
                 }()),
                 "1 minutes"));
}

void focus_and_chips() {
    Bench b;
    b.open(6);  // settings
    b.controls.rotate(true);
    b.controls.rotate(true);
    ui::Page p{};
    REQUIRE(b.page(p));
    REQUIRE(p.anchor != ui::Page::none);
    char focus[ui::line_bytes + 1];
    ui::plain(p.body[p.anchor].text.data(), focus, sizeof focus);
    CHECK(std::string(focus).rfind("> Keyboard light", 0) == 0);
    CHECK(std::string(focus).find(" ON ") != std::string::npos);
    CHECK(!shows(laid(p), "MUTE"));
    // Explicit mute from Control Center shows as a chip on every tool screen.
    Bench m;
    m.press(Action::control_center);
    ui::Page cc{};
    REQUIRE(m.page(cc));
    CHECK(row(laid(cc), 0).find("Control Center") != std::string::npos);
    m.controls.rotate(true);
    m.press(Action::select);
    m.press(Action::back);
    m.open(6);
    ui::Page muted{};
    REQUIRE(m.page(muted));
    CHECK(m.controls.settings().value().mute);
    CHECK(shows(laid(muted), "MUTE"));
    CHECK(shows(laid(muted), "Explicit mute:  ON"));
}

// v0.1.221: a running countdown offers Cancel as the ALT+Enter chord.
void countdown_running_names_the_chord() {
    Bench b;
    b.open(8);
    b.press(Action::select);
    ui::Page p{};
    REQUIRE(b.page(p));
    const auto s = laid(p);
    const auto hint = row(s, s.count - 1);
    CHECK(hint.find("ALT+Enter") != std::string::npos && hint.find("cancel") != std::string::npos);
    CHECK(hint.find("Confirm") == std::string::npos);
    golden("tools_timer_running", s, 0x43255f04);
}

void blank_screen_draws_nothing() {
    Bench b;
    pager_app::Frame f{};
    f.blank = true;
    ui::Page p{};
    CHECK(!pager_app::legible_shell(f, b.shell, b.controls, p));
}
}  // namespace

int main() {
    hint_rows_name_physical_keys();
    screens();
    focus_and_chips();
    countdown_running_names_the_chord();
    blank_screen_draws_nothing();
    return meshable_test::summary("pager_tools_pages");
}
