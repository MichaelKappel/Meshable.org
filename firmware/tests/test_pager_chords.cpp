// ALT chords on the Pager (v0.1.221). The Pager's 31 keys are all taken by
// letters, Enter, ALT, CAPS, backspace and space, so the actions that had no
// key (Confirm, Discard, Dismiss, Save draft, Resume draft, View network,
// Energy Saver, Screen off) are ALT held with a second key. ALT tapped alone
// is still Back, performed when it is released. Events come in as the
// keyboard's raw bytes, through the real native map.
#include "../native-idf/main/pager_panel_startup.hpp"
#include "check.hpp"
#include <string>

using namespace meshable;
using pager_app::Action;
using pager_app::Screen;

namespace {
constexpr auto map = native_pager::pager_base_map();
// Raw TCA8418 bytes: event code is index + 1, bit 7 set on press.
constexpr std::uint8_t down(unsigned index) {
    return static_cast<std::uint8_t>(0x80u | (index + 1));
}
constexpr std::uint8_t up(unsigned index) {
    return static_cast<std::uint8_t>(index + 1);
}
constexpr unsigned enter = 19, alt = 20, caps = 28, space = 30;
constexpr unsigned key_of(char c) {
    for (unsigned i = 0; i < 31; ++i)
        if (map[i].action == Action::character && map[i].character == c) return i;
    return 99;
}
static_assert(map[alt].modifier && map[alt].action == Action::back && !map[alt].chorded);
static_assert(map[enter].chorded && map[enter].chord == Action::confirm &&
              map[enter].action == Action::select);
static_assert(map[key_of('x')].chord == Action::discard &&
              map[key_of('d')].chord == Action::dismiss);
static_assert(map[key_of('s')].chord == Action::save_draft &&
              map[key_of('r')].chord == Action::resume_draft);
static_assert(map[key_of('n')].chord == Action::view_network &&
              map[key_of('e')].chord == Action::toggle_saver);
static_assert(map[space].chord == Action::screen_off && map[space].character == ' ');
static_assert(!map[key_of('q')].chorded && !map[caps].chorded && !map[caps].modifier);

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
    pager_input::Events keys{controls, map};
    Screen screen() const { return shell.status().screen; }
    void tap(unsigned index) {
        keys.keyboard(down(index));
        keys.keyboard(up(index));
    }
    void chord(unsigned index) {
        keys.keyboard(down(alt));
        tap(index);
        keys.keyboard(up(alt));
    }
    void open(std::size_t home_item) {
        for (std::size_t i = 0; i < home_item; ++i)
            controls.rotate(true);
        tap(enter);
    }
};

void alt_alone_is_back_on_release() {
    Bench b;
    b.open(6);
    CHECK(b.screen() == Screen::settings);
    b.keys.keyboard(down(alt));
    CHECK(b.screen() == Screen::settings && b.keys.modifier_held());  // nothing yet
    b.keys.keyboard(up(alt));
    CHECK(b.screen() == Screen::home && !b.keys.modifier_held());
    // A repeated press event while held does not double the Back.
    b.open(6);
    b.keys.keyboard(down(alt));
    b.keys.keyboard(down(alt));
    b.keys.keyboard(up(alt));
    CHECK(b.screen() == Screen::home);
}

void alt_enter_and_wheel_confirm() {
    Bench b;
    b.open(8);
    CHECK(b.screen() == Screen::countdown);
    b.tap(enter);  // start
    CHECK(b.controls.countdown().state() != pager_app::CountdownState::ready);
    b.chord(enter);  // Confirm: cancel
    CHECK(b.controls.countdown().state() == pager_app::CountdownState::ready);
    CHECK(b.screen() == Screen::countdown);  // ALT's release did not go back
    // ALT + wheel press is Confirm too; the wheel alone still selects.
    b.tap(enter);
    CHECK(b.controls.countdown().state() != pager_app::CountdownState::ready);
    b.keys.keyboard(down(alt));
    b.keys.encoder_button(true);
    b.keys.encoder_button(false);
    b.keys.keyboard(up(alt));
    CHECK(b.controls.countdown().state() == pager_app::CountdownState::ready &&
          b.screen() == Screen::countdown);
    b.keys.encoder_button(true);
    b.keys.encoder_button(false);
    CHECK(b.controls.countdown().state() != pager_app::CountdownState::ready);
}

void letters_type_and_chords_act() {
    Bench b;
    b.open(1);  // Compose Meshtastic
    CHECK(b.screen() == Screen::compose);
    b.tap(enter);  // destination -> message field
    b.tap(key_of('h'));
    b.tap(key_of('x'));
    b.tap(key_of('s'));
    CHECK(b.shell.text() == "hxs");  // letters still type, chord letters included
    // ALT + an unchorded letter does nothing, and ALT's release is not Back.
    b.chord(key_of('q'));
    CHECK(b.shell.text() == "hxs" && b.screen() == Screen::compose &&
          b.controls.overlay() == pager_app::Overlay::none);
    b.chord(key_of('x'));  // Discard: review
    CHECK(b.controls.overlay() == pager_app::Overlay::draft_discard_review &&
          b.shell.text() == "hxs");
    b.tap(alt);  // ALT tapped leaves the review, keeps the text
    CHECK(b.controls.overlay() == pager_app::Overlay::none && b.shell.text() == "hxs");
}

void energy_and_screen_off() {
    Bench b;
    const auto before = b.controls.energy().mode;
    b.chord(key_of('e'));
    CHECK(b.controls.energy().mode != before);
    b.chord(key_of('e'));
    CHECK(b.controls.energy().mode == before);
    b.chord(space);
    CHECK(!b.controls.awake());
    // The key that wakes acts as no key: ALT pressed to wake is not Back.
    b.open(0);  // first press wakes; nothing opens
    CHECK(b.controls.awake() && b.screen() == Screen::home);
    b.open(6);
    b.chord(space);
    b.tap(alt);
    CHECK(b.controls.awake() && b.screen() == Screen::settings);
}

void wheel_turn_cancels_tap_and_fault_clears() {
    Bench b;
    b.open(6);
    b.keys.keyboard(down(alt));
    b.keys.detent(true);
    b.keys.keyboard(up(alt));
    CHECK(b.screen() == Screen::settings && b.controls.focus_index() == 1);
    // Lost events: the held ALT is forgotten and never fires later.
    b.keys.keyboard(down(alt));
    b.keys.invalidate();
    CHECK(!b.keys.modifier_held());
    CHECK(b.keys.recover(true));
    b.keys.keyboard(up(alt));
    CHECK(b.screen() == Screen::settings);
    b.tap(alt);
    CHECK(b.screen() == Screen::home);
}

void maps_without_a_modifier_keep_back_on_press() {
    pager_input::KeyMap plain{};
    plain[0] = {true, Action::back, 0};
    NoRadio mt{dualmesh::Network::meshtastic}, mc{dualmesh::Network::meshcore};
    dualmesh::MessagingService messages{mt, mc};
    dualmesh::Inbox inbox;
    NoPower power;
    pager_monitor::Monitor monitor{power, power};
    pager_app::Shell shell{messages, inbox, monitor};
    pager_app::Controller controls{shell};
    pager_input::Events keys{controls, plain};
    shell.open(Screen::settings);
    keys.keyboard(down(0));
    CHECK(shell.status().screen == Screen::home);
    keys.keyboard(up(0));
}
}  // namespace

int main() {
    alt_alone_is_back_on_release();
    alt_enter_and_wheel_confirm();
    letters_type_and_chords_act();
    energy_and_screen_off();
    wheel_turn_cancels_tap_and_fault_clears();
    maps_without_a_modifier_keep_back_on_press();
    return meshable_test::summary("pager_chords");
}
