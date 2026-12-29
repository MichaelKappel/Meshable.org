// Not a test program: compiled by tools/stack_depth.py, which reads GCC's call
// graph and stack use for everything the devices' main task runs in portable
// code, and for the jobs of the crypto worker.
#include "app/device_sounds.hpp"
#include "app/settings_keeper.hpp"
#include "meshable/clock/keeper.hpp"
#include "meshable/contacts/app.hpp"
#include "meshable/contacts/check_service.hpp"
#include "meshable/contacts/identity_store.hpp"
#include "meshable/contacts/startup.hpp"
#include "meshable/contacts/touch.hpp"
#include "meshable/map/street_loader.hpp"
#include "meshable/map/viewer.hpp"
#include "meshable/place/way_file.hpp"
#include "meshable/ui/render.hpp"

using namespace meshable;

// Makes the compiler emit the nodes' own worker jobs.
void nodes(mesh::LoRaRadio& radio) {
    static mesh::Node meshtastic(radio);
    static mesh::CoreNode core(radio);
}

// Roots, by name: main_* run on the main task.
void main_service(contacts::App& app, std::uint64_t now) {
    app.service(now);
}
void main_input(contacts::App& app, contacts::Key key, std::uint64_t now) {
    app.input(key, 'a', now);
}
void main_draw(contacts::App& app, ui::Screen& out) {
    app.draw(out);
}
void main_show(contacts::App& app) {
    app.show();
    app.hide();
}
void main_touch(contacts::App& app, ui::Screen& s, contacts::Gestures::Result& g) {
    (void)contacts::tap(app, s, 3, 1);
    contacts::swipe(app, g, 1);
}
void main_map_touch(contacts::App& app, contacts::Gestures::Result& g) {
    (void)contacts::map_gesture(app, g);
}
void main_map(map::Viewer& viewer) {
    viewer.card_in();
    (void)viewer.take();
    viewer.done();
}
void main_paint(const ui::Picture& p, ui::Pixel* out) {
    ui::render_row(ui::deck, ui::night, "x", ui::Role::picture, 0, 4, out, 0, &p);
}
// On the card's own task, which has 8 KB for this, the file system and the bus.
void task_map(map::Viewer& viewer, map::Files& files) {
    viewer.work(files);
}
void task_share(map::Share& share, map::Files& files) {
    share.work(files);
}
void task_copy(map::Copy& copy, map::Files& files) {
    copy.work(files);
}
void main_ways(places::WayKeeper& ways, std::uint64_t now) {
    if (ways.take(now)) ways.done();
}
void task_ways(places::WayKeeper& ways, map::Files& files) {
    ways.work(files);
}
void task_streets(map::StreetLoader& streets, map::Files& files) {
    streets.work(files);
}
void main_clock(clocks::Keeper& keeper, std::uint64_t now) {
    keeper.start(now);
    keeper.step(now);
}
void main_check(contacts::CheckService& check, std::uint64_t now) {
    check.step(now, [](checks::Report&) {}, [](const char*) {});
}
void main_startup(contacts::Startup& s, std::uint64_t now) {
    (void)s.begin(RestartCause::crash);
    s.step(true, now);
}
void main_identity(contacts::IdentityStore& store, std::uint8_t* b, std::size_t n) {
    std::uint32_t serial{}, generation{};
    std::size_t size{};
    store.card_in(contacts::IdentityStore::CardRead::ok, b, n, 1);
    (void)store.take_write(b, n, size, serial, generation);
    (void)store.take_chats(b, n, size, serial, generation);
}
void main_sounds(sound::Player& player, sound::Vibration& motor, pager_app::DeviceSettings& s,
                 contacts::App& app, std::uint64_t now) {
    pager_app::service_sounds(player, motor, s, &app, now);
}
void main_settings(pager_app::SettingsKeeper& k, pager_app::DeviceSettings& s,
                   pager_app::SettingsPort& p) {
    k.service(s, p, 1);
}
