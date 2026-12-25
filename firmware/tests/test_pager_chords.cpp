// ALT chords on the Pager (v0.1.221). The Pager's 31 keys are all taken by
// letters, Enter, ALT, CAPS, backspace and space, so the actions that had no
// key (Confirm, Discard, Dismiss, Save draft, Resume draft, View network,
// Energy Saver, Screen off) are ALT held with a second key. ALT tapped alone
// is still Back, performed when it is released. Events come in as the
// keyboard's raw bytes, through the real native map. While text is typed, the
// same keys give symbols and capitals (v0.1.246).
#include "../native-idf/main/pager_panel_startup.hpp"
#include "check.hpp"
#include "contacts_sim.hpp"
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
static_assert(map[key_of('b')].chord == Action::toggle_keyboard_light);  // v0.1.245
static_assert(map[space].chord == Action::screen_off && map[space].character == ' ');
static_assert(!map[key_of('q')].chorded && !map[caps].chorded && !map[caps].modifier &&
              map[caps].capital);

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
// A paired Pager with the conversation open, typed on through raw key bytes.
struct Desk {
    sim::Air air;
    sim::Device pager{air, 0x10, contacts::Model::pager};
    sim::Device other{air, 0x20, contacts::Model::tdeck_plus, contacts::deck_keys};
    Bench b;
    std::uint64_t now{100000};
    Desk() {
        using K = contacts::Key;
        for (auto* d : {&pager, &other}) {
            d->app.show();
            d->tick();
            d->key(K::character, 'p');
        }
        for (int i = 0; i < 6; ++i) {
            pager.tick();
            other.tick();
        }
        pager.tick(contacts::App::settle_ms);
        other.tick();
        pager.tick();
        pager.key(K::select);
        other.tick();
        other.key(K::character, 'y');
        for (int i = 0; i < 4; ++i) {
            pager.tick();
            other.tick();
        }
        pager.key(K::select);
        pager.key(K::select);
        CHECK(pager.app.view() == contacts::App::View::chat);
        b.controls.bind_bluetooth(&pager.app, pager.now);
        at(0);
    }
    void at(std::uint64_t ms) { b.keys.time(now += ms); }
    // Keys one after the other, 60 ms down and 60 ms up each.
    void tap(unsigned index) {
        at(60);
        b.keys.keyboard(down(index));
        at(60);
        b.keys.keyboard(up(index));
    }
    void type(const char* letters) {
        for (; *letters; ++letters)
            tap(*letters == ' ' ? space : key_of(*letters));
    }
    void press(unsigned index) { b.keys.keyboard(down(index)); }
    void release(unsigned index) { b.keys.keyboard(up(index)); }
    std::string draft() {
        const std::string text(pager.app.draft().view());
        while (!pager.app.draft().empty())
            pager.key(contacts::Key::erase);
        return text;
    }
    bool shows(const char* text) const { return pager.shows(text); }
};
constexpr char letters[] = "qwertyuiopasdfghjklzxcvbnm";
constexpr char printed[] = "1234567890*/+-=:'\"@_$;?!,.";

void symbols_with_alt() {
    Desk d;
    CHECK(d.shows("ALT+key: 1 ? !  CAPS: Aa"));
    d.press(alt);
    d.type(letters);
    d.release(alt);
    // Every symbol once, none of the chords, and letting go of ALT is not Back.
    CHECK(d.pager.app.view() == contacts::App::View::chat && d.b.controls.awake());
    CHECK(!d.shows("CAPS: Aa") && d.draft() == printed);
    // The chords come back where nothing is typed, and Space keeps its own.
    d.type("at ");
    d.press(alt);
    d.type("euiuu");
    d.release(alt);
    d.type(" ok");
    CHECK(d.draft() == "at 37877 ok");
    d.press(alt);
    d.press(space);
    CHECK(!d.b.controls.awake());
    d.release(space);
    d.release(alt);
    d.tap(key_of('q'));  // wakes, types nothing
    CHECK(d.b.controls.awake() && d.draft().empty());
    const auto saver = d.b.controls.energy().mode;
    d.tap(alt);  // Back: the contact
    CHECK(d.pager.app.view() == contacts::App::View::contact);
    d.press(alt);
    d.tap(key_of('e'));
    d.release(alt);
    CHECK(d.b.controls.energy().mode != saver);
}

void symbols_with_space() {
    Desk d;
    // As in LilyGO's own firmware: the space bar held, then the key.
    d.type("room");
    d.tap(space);
    d.press(space);
    d.at(190);  // the first key comes 60 ms later: exactly long enough
    d.type("qwer");
    d.release(space);
    d.type("a");
    CHECK(d.draft() == "room 1234a");
    // Fast typing overlaps keys: still a space and a letter, in that order.
    d.type("on");
    d.press(space);
    d.at(120);
    d.press(key_of('m'));
    d.at(30);
    d.release(space);
    d.at(40);
    d.release(key_of('m'));
    d.type("y");
    CHECK(d.draft() == "on my");
    // Held on its own it is one space; held over a key without a symbol too.
    d.type("a");
    d.press(space);
    d.at(900);
    d.release(space);
    d.type("b");
    d.press(space);
    d.at(900);
    d.tap(enter);
    CHECK(d.pager.app.draft().empty());  // sent
    d.release(space);
    CHECK(d.pager.app.draft().empty());
    CHECK(std::string(d.pager.app.chat().at(0)->text.view()) == "a b ");
    // Where nothing is typed the bar is an ordinary key; a held bar that
    // outlives the chat types nothing elsewhere.
    d.type("x");
    d.press(space);
    d.at(20);
    d.b.keys.encoder_button(false);
    d.pager.key(contacts::Key::back);
    d.release(space);
    CHECK(d.pager.app.view() == contacts::App::View::contact && d.pager.app.draft().view() == "x");
}

void capitals() {
    Desk d;
    d.tap(caps);  // the next letter only
    CHECK(d.shows("> ^"));
    d.type("hello");
    CHECK(d.shows("> Hello_") && d.draft() == "Hello");
    d.tap(caps);
    d.tap(caps);  // until it is tapped again
    CHECK(d.shows("> ^^"));
    d.type("sos az");
    d.tap(caps);
    d.type("then");
    CHECK(d.draft() == "SOS AZthen");
    d.press(caps);  // held like Shift; letting go of it is no tap
    d.type("no");
    d.release(caps);
    d.type("rth");
    CHECK(d.draft() == "NOrth");
    // Symbols have no capital, and do not use up the one asked for.
    d.tap(caps);
    d.press(alt);
    d.type("v");
    d.release(alt);
    d.type("a");
    CHECK(d.draft() == "?A");
    // Leaving the text drops it, and CAPS keeps its meaning elsewhere.
    d.tap(caps);
    d.tap(alt);
    CHECK(d.pager.app.view() == contacts::App::View::contact);
    d.tap(enter);
    CHECK(d.pager.app.view() == contacts::App::View::chat);
    d.type("a");
    CHECK(d.draft() == "a");
    // A lost event forgets a held key, as with ALT.
    d.press(caps);
    d.b.keys.invalidate();
    CHECK(d.b.keys.recover(true));
    d.type("a");
    CHECK(d.draft() == "a");
    Bench shell;
    shell.tap(caps);
    CHECK(shell.controls.overlay() != pager_app::Overlay::none);  // Controls
}

// The other places that take text: a name, a channel, and an SD note.
void typed_names_and_notes() {
    sim::Air air;
    sim::Device fresh{air, 0x30, contacts::Model::pager};
    fresh.app.set_first_run_setup(true);
    fresh.app.show();
    fresh.tick();
    Bench b;
    b.controls.bind_bluetooth(&fresh.app, fresh.now);
    CHECK(!fresh.app.typing());
    b.tap(enter);
    CHECK(fresh.app.typing());
    b.tap(caps);
    b.tap(key_of('s'));
    b.tap(key_of('a'));
    b.tap(key_of('m'));
    b.keys.keyboard(down(alt));
    b.tap(key_of('w'));
    b.keys.keyboard(up(alt));
    CHECK(fresh.shows("> Sam2_"));
    b.tap(enter);
    CHECK(!fresh.app.typing() && std::string(fresh.app.state().name.chars.data()) == "Sam2");

    portable::Notebook book;
    portable::Profile p{};
    p.name[0] = 'a';
    book.open(portable::Read::ok, p);
    CHECK(!book.typing());
    book.show();
    CHECK(book.typing());
    Bench n;
    n.controls.bind_notebook(&book, 1000);
    n.tap(caps);
    n.tap(key_of('g'));
    n.keys.keyboard(down(alt));
    n.tap(key_of('t'));
    n.keys.keyboard(up(alt));
    n.tap(space);
    n.tap(key_of('x'));
    portable::Notebook::Rows rows{};
    book.draw(rows, true);
    bool written = false;
    for (const auto& row : rows)
        written |= std::string(row.data()).find("G5 x") != std::string::npos;
    CHECK(written);
}
}  // namespace

int main() {
    alt_alone_is_back_on_release();
    alt_enter_and_wheel_confirm();
    letters_type_and_chords_act();
    energy_and_screen_off();
    wheel_turn_cancels_tap_and_fault_clears();
    maps_without_a_modifier_keep_back_on_press();
    symbols_with_alt();
    symbols_with_space();
    capitals();
    typed_names_and_notes();
    return meshable_test::summary("pager_chords");
}
