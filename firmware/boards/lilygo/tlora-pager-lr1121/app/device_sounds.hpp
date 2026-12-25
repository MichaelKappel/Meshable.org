#pragma once
// Joins the messaging app, the sound settings, the speaker and the vibration
// motor (v0.1.246), the same on both devices. Call on every pass of the main loop, screen on or
// off: a message is heard in the dark and in Energy Saver too.
#include "preferences.hpp"
#include "meshable/contacts/app.hpp"
#include "meshable/sound/player.hpp"
#include "meshable/sound/vibration.hpp"

namespace meshable::pager_app {

inline void service_sounds(sound::Player& player, sound::Vibration& motor, DeviceSettings& settings,
                           contacts::App* app, std::uint64_t now) noexcept {
    player.volume(settings.value().sound());
    motor.enable(settings.value().vibrate);
    if (app) {
        if (const auto chime = app->take_chime()) {
            (void)player.play(*chime);
            motor.play(*chime);
        }
        if (app->take_sound() && settings.replace(settings.value().louder())) {
            player.volume(settings.value().sound());
            (void)player.play(sound::Chime::message);  // this loud
        }
        if (app->take_vibration()) {
            auto next = settings.value();
            next.vibrate = !next.vibrate;
            (void)settings.replace(next);
            motor.enable(next.vibrate);
            motor.play(sound::Chime::message);  // this is what it feels like
        }
        using Toggle = contacts::App::Toggle;
        app->set_vibration(!motor.present()           ? Toggle::absent
                           : settings.value().vibrate ? Toggle::on
                                                      : Toggle::off);
        using Sound = contacts::App::Sound;
        const auto volume = settings.value().sound();
        app->set_sound(!player.present()            ? Sound::absent
                       : volume && player.failing() ? Sound::failed
                                                    : Sound::ready,
                       volume);
    }
    player.step(now);
    motor.step(now);
}

}  // namespace meshable::pager_app
