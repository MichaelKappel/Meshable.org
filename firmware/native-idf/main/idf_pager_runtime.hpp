#pragma once
#include "idf_charger_inhibit.hpp"
#include "idf_keyboard.hpp"
#include "idf_panel.hpp"
#include "idf_power.hpp"
#include "idf_portable.hpp"
#include "app/chime_tone.hpp"
#include "app/device_sounds.hpp"
#include "app/presentation.hpp"
#include "app/home_page.hpp"
#include "app/shell_page.hpp"
#include "app/settings_keeper.hpp"
#include "display/panel_care.hpp"
#include "meshable/hold_button.hpp"

// First physical UI runtime composition. No fake RF or persistence.
// A prepared board owner controls actual GPIO/rail/bus initialization and
// either separate fixture inhibition or stock software power policy;
// this graph cannot attest physical protection through reset.
namespace meshable::native_pager {
class OfflineProtocol final : public dualmesh::IProtocol {
public:
    explicit OfflineProtocol(dualmesh::Network n) noexcept : network_(n) {}
    dualmesh::Network network() const noexcept override { return network_; }
    bool start() noexcept override { return false; }
    bool stop() noexcept override { return true; }
    dualmesh::Error admit_tx(const dualmesh::Message&) noexcept override {
        return dualmesh::Error::offline;
    }
    dualmesh::Error submit(const dualmesh::Message&) noexcept override {
        return dualmesh::Error::offline;
    }
    dualmesh::ServiceState service(dualmesh::DecodedMessage&) noexcept override {
        return dualmesh::ServiceState::idle;
    }

private:
    dualmesh::Network network_;
};

struct EncoderSample {
    std::uint8_t phase{};
    bool pressed{};
};
class BoardOwner : public pager_bus::InhibitOwner, public native_display::PreparedPanelOwner {
public:
    using pager_bus::InhibitOwner::continuity_epoch;
    using native_display::PreparedPanelOwner::continuity_epoch;
    // Nonzero only for the prepared board session: RF isolated by configured
    // rails, screen initially dark, checked panel/key setup, one dispatcher.
    // Stock software custody does not attest independent preboot power.
    virtual std::optional<std::uint64_t> runtime_epoch() noexcept = 0;
    // Independent, verified physical release; an empty FIFO is not enough.
    virtual bool keys_released() noexcept = 0;
    // Software-managed stock boot remains distinct from the fixture.
    virtual bool software_power_ready() noexcept { return false; }
    virtual bool service_power() noexcept { return true; }
    virtual bool verify_power_now() noexcept { return service_power(); }
    // Short header warning from the power policy owner, or null when healthy.
    virtual const char* power_note() noexcept { return nullptr; }
    virtual portable::Service* notebook() noexcept { return nullptr; }
    // Keyboard light, and where device settings are kept (v0.1.245).
    virtual bool keyboard_light(bool) noexcept { return true; }
    // Sets the keyboard's chip up once more. False: not now.
    virtual bool revive_keys() noexcept { return false; }
    // The speaker, when the board has one (v0.1.246).
    virtual sound::Speaker* speaker() noexcept { return nullptr; }
    virtual sound::Motor* motor() noexcept { return nullptr; }
    virtual pager_app::SettingsPort* settings_port() noexcept { return nullptr; }
    // Bluetooth contacts app, when the build has a Bluetooth link.
    virtual contacts::App* bluetooth() noexcept { return nullptr; }
    virtual bool has_encoder() const noexcept { return false; }
    virtual std::optional<EncoderSample> encoder_sample() noexcept { return {}; }
    virtual bool encoder_forward() const noexcept { return true; }
    // A button beside the keys and the wheel: whether it is down.
    virtual bool side_button() noexcept { return false; }
};
struct Handles {
    i2c_master_dev_handle_t charger{}, gauge{}, keyboard{};
    spi_device_handle_t panel{};
    bool valid() const noexcept {
        return charger && gauge && keyboard && panel && charger != gauge && charger != keyboard &&
               gauge != keyboard;
    }
};

// Keep in static storage on target, not the app_main stack. Only caller-owned
// prepared SDK handles are used. No retry, firmware marker, hardware approval,
// detached synthetic traffic, flash writes, or claim of electrical safety.
class IdfPagerRuntime final {
public:
    enum class State { detached, initial_power, waiting_keys, running, fault, retired };
    enum class Fault { none, admission, continuity, charger, power, clock, input, display };
    IdfPagerRuntime(BoardOwner& owner, Handles handles, native_display::PanelWindow window,
                    const pager_input::KeyMap& map, pager_bus::SpiClock& clock,
                    std::uint64_t strip_budget_us) noexcept
        : owner_(owner),
          handles_(handles),
          window_(window),
          clock_(clock),
          budget_(strip_budget_us),
          events_(controls_, map),
          panel_(owner, handles.panel, window, gate_, clock),
          gated_(panel_, gate_, clock, strip_budget_us),
          presenter_(gated_) {}
    IdfPagerRuntime(const IdfPagerRuntime&) = delete;
    IdfPagerRuntime& operator=(const IdfPagerRuntime&) = delete;
    State state() const noexcept { return state_; }
    const char* power_detail() const noexcept { return detail_; }
    Fault fault() const noexcept { return fault_; }
    const pager_app::Frame& frame() const noexcept { return frame_; }
    pager_app::DeviceSettings& settings() noexcept { return controls_.settings(); }
    // What the panel shows: the shell frame, or the legible contacts page.
    const pager_display::Grid& shown() const noexcept { return shown_; }
    bool visible() const noexcept { return state_ == State::running && presenter_.visible(); }
    bool start() noexcept {
        if (state_ != State::detached) return false;
        const auto e = owner_.runtime_epoch();
        if (!handles_.valid() || !window_.valid() || !budget_ || !e || !*e)
            return reject(Fault::admission);
        const auto i = owner_.continuity_epoch(handles_.charger),
                   p = owner_.continuity_epoch(handles_.panel);
        if (!i || !*i || !p || !*p) return reject(Fault::admission);
        epoch_ = *e;
        i2c_epoch_ = *i;
        panel_epoch_ = *p;
        if (!current()) return fail(Fault::continuity);
        player_.attach(owner_.speaker());
        motor_.attach(owner_.motor());
        // Apply the existing narrow, read-back-verified charger inhibition
        // contract BEFORE admitting the power observer, keypad or pixels.
        if (!owner_.software_power_ready() &&
            inhibit_.prepare(owner_, handles_.charger) != pager_power::Result::observed_inhibited)
            return fail(Fault::charger);
        if (!current() || !power_.attach(owner_, handles_.charger, handles_.gauge) || !current())
            return fail(Fault::continuity);
        state_ = State::initial_power;
        return true;
    }
    State step() noexcept {
        if (state_ != State::initial_power && state_ != State::waiting_keys &&
            state_ != State::running)
            return state_;
        if (!current()) {
            fail(Fault::continuity);
            return state_;
        }
        if (!owner_.service_power() || !current()) {
            fail(Fault::power);
            return state_;
        }
        auto sample = [&]() noexcept { return millis(); };
        const auto now = sample();
        if (!now) {
            fail(Fault::clock);
            return state_;
        }
        const auto tick = runtime_.tick_checked(now, sample);
        if (!current()) {
            fail(Fault::continuity);
            return state_;
        }
        if (!tick.local_clock_valid || tick.power == pager_monitor::Poll::clock_error) {
            fail(Fault::clock);
            return state_;
        }
        // Losing the shared I2C session is structural. Everything else about
        // battery and charger telemetry is shown on screen, never fatal: a dark
        // screen protects nothing and hides the warning from the user.
        if (tick.power == pager_monitor::Poll::unavailable) {
            detail_ = "power transport lost";
            fail(Fault::power);
            return state_;
        }
        // Fixture boards (independent CE inhibition) keep their register-level
        // inhibition check on every completed sample; the stock policy owner
        // verifies its own registers in service_power().
        if (tick.power == pager_monitor::Poll::sampled && !owner_.software_power_ready() &&
            pager_power::inspect(power_) != pager_power::Result::observed_inhibited) {
            detail_ = "BQ25896 inhibition changed";
            fail(Fault::charger);
            return state_;
        }
        // Passing on for others rests while the battery is nearly empty. This
        // runs with the screen dark as well.
        // The monitor takes no time older than its last one, so ask the clock.
        auto* contacts_app = owner_.bluetooth();
        const auto sampled_at =
            contacts_app && tick.power == pager_monitor::Poll::sampled ? sample() : std::nullopt;
        if (sampled_at) {
            const auto view = monitor_.view(*sampled_at);
            const auto level = view.level();
            const auto charger = view.charger_display();
            if (level)
                contacts_app->set_battery(level->percent, charger && charger->external_power());
        }
        // The first completed attempt, good or not, admits the keypad and
        // pixels. A missing or unprovisioned battery must not block the UI.
        if ((tick.power == pager_monitor::Poll::sampled ||
             tick.power == pager_monitor::Poll::timed_out) &&
            state_ == State::initial_power)
            state_ = State::waiting_keys;
        if (state_ == State::waiting_keys) {
            if (!owner_.keys_released()) return state_;
            if (!current() || !keyboard_.attach(owner_, handles_.keyboard, events_, true) ||
                !current()) {
                fail(Fault::input);
                return state_;
            }
            if (owner_.has_encoder()) {
                const auto e = owner_.encoder_sample();
                const auto t = sample();
                if (!e || e->pressed || !t || !current() ||
                    !events_.attach_encoder(e->phase, owner_.encoder_forward(), *t, 100, true) ||
                    !events_.attach_button(*t, 25, 100, true)) {
                    fail(Fault::input);
                    return state_;
                }
            }
            state_ = State::running;
        }
        if (state_ != State::running) return state_;
        if (auto* port = owner_.settings_port())
            keeper_.service(controls_.settings(), *port, *now,
                            [this](const pager_app::SettingsRequest& r, pager_app::StorageRead read,
                                   const pager_app::SettingsBlob& blob) noexcept {
                                return controls_.complete_settings_load(r, read, blob);
                            });
        // Bluetooth runs every loop, screen on or off: messages keep arriving.
        auto* bt = owner_.bluetooth();
        if (bt) {
            bt->service(*now);
            // A slow app step is named in the boot log, once per 10 s at most.
            if (const auto after = sample();
                after && *after > *now + 80 && *after >= slow_logged_ + 10000) {
                slow_logged_ = *after;
                ESP_LOGW("meshable", "Slow app step: %u ms", static_cast<unsigned>(*after - *now));
            }
            controls_.bind_bluetooth(bt, *now);
            if (bt->attention() != bt_attention_) {
                bt_attention_ = bt->attention();
                (void)controls_.wake_for_message();
            }
        }
        pager_app::service_sounds(player_, motor_, controls_.settings(), bt, *now);
        sound_ms_ = *now;
        // BOOT (v0.1.267): the screen off or on; held, the page about all of that.
        const auto side = side_.feed(owner_.side_button(), *now);
        if (side == HoldButton::Event::press) controls_.toggle_screen();
        if (side == HoldButton::Event::hold) controls_.open_off();
        if (bt && bt->take_dark()) controls_.sleep();
        auto* storage = owner_.notebook();
        if (storage) {
            storage->poll(*now);
            if (storage->boundary()) controls_.drain_profile_input();
            controls_.bind_notebook(storage->present() ? &storage->book : nullptr, *now);
        }
        bool released = true;
        if (owner_.has_encoder()) {
            const auto e = owner_.encoder_sample();
            const auto t = sample();
            if (!e || !t || !current()) {
                fail(Fault::input);
                return state_;
            }
            released = !e->pressed;
            // What the wheel did while this loop was away (a radio that starts, a
            // card) is not known; that is no trouble of the wheel.
            const bool away = wheel_seen_ && *t > wheel_seen_ + wheel_gap_ms;
            wheel_seen_ = *t;
            if (away && !input_lost_) {
                events_.invalidate();
                input_lost_ = true;
            } else if (!input_lost_) {
                (void)events_.encoder_sample(e->phase, t);
                (void)events_.button_sample(e->pressed, t);
                if (events_.fault()) {
                    ++wheel_recoveries_;
                    lose_input(*t);
                }
            }
        }
        events_.time(*now);
        if (!input_lost_) {
            using Result = native_input::IdfKeyboard::Result;
            const auto input = keyboard_.poll_checked(sample, 20);
            if (input == Result::idle || input == Result::delivered) keys_bad_ = 0;
            if (input == Result::idle && released && keyboard_.released())
                controls_.profile_input_idle();
            if (input == Result::fault) {
                ++keyboard_recoveries_;
                ++keys_bad_;
                ESP_LOGW("meshable", "Keyboard out of step (%u); keys pressed now are dropped",
                         keyboard_recoveries_);
                lose_input(*now);
            }
        }
        if (!current()) {
            fail(Fault::input);
            return state_;
        }
        if (input_lost_) mend_input(*now);
        felt_first();
        if (!pager_app::render_checked_frame(
                frame_, shell_, controls_, sample(), runtime_.alert_failures(), 0,
                runtime_.suppressed_alerts(), &runtime_.receive_health(),
                runtime_.alert_lifecycle()) ||
            !current()) {
            fail(Fault::clock);
            return state_;
        }
        // Actual UI, not the synthetic probe. Expose absent features on every
        // awake screen without overwriting the app's navigation or content.
        // One header for every awake screen: saver, RF, storage and power.
        // Never overwrites the app's navigation rows.
        // Bluetooth contacts use the legible tier: 8 rows of one readable
        // size, laid out by the app; the shell keeps its own frame beneath.
        bool legible = false;
        char status[24]{};
        const bool saver = controls_.energy().mode == pager_app::EnergyMode::saver;
        if (bt && bt->active()) {
            bt->set_rows(ui::pager_legible.rows);
            bt->draw(bt_screen_);
        }
        if (!frame_.blank) {
            const bool no_sd = storage && storage->unavailable() && !storage->present();
            if (owner_.software_power_ready()) {
                const auto t = sample();
                const auto view = t ? monitor_.view(*t) : pager_monitor::View{};
                const char* note = owner_.power_note();
                const char* power = note ? note : pager_app::power_header(view);
                legible_status(view, note, status);
                // Scratch wider than the row; Frame::put clips to the panel.
                char header[2 * pager_app::Frame::cols]{};
                if (bt && bt->active()) {
                    // The app's own title takes the brand's place; saver and
                    // power stay visible on every screen.
                    char tail[48]{};
                    std::snprintf(tail, sizeof tail, " | %s | %s", saver ? "SAVER ON" : "SAVER OFF",
                                  power);
                    const auto room = pager_app::Frame::cols -
                                      std::min(std::strlen(tail), pager_app::Frame::cols);
                    const auto title = std::min(std::strlen(bt_screen_.rows[0].text.data()), room);
                    std::memcpy(header, bt_screen_.rows[0].text.data(), title);
                    std::memcpy(header + title, tail, std::strlen(tail) + 1);
                } else if (bt) {
                    char badge[16]{}, lora[16]{};
                    bt->badge(badge, sizeof badge);
                    bt->lora_badge(lora, sizeof lora);
                    std::snprintf(header, sizeof header, "Meshable | %s | %s | %s%s | %s",
                                  saver ? "SAVER ON" : "SAVER OFF", badge, lora,
                                  no_sd ? " | NO SD" : "", power);
                    if (std::strlen(header) >= pager_app::Frame::cols)
                        std::snprintf(header, sizeof header, "%s | %s | %s%s | %s",
                                      saver ? "SAVER ON" : "SAVER OFF", badge, lora,
                                      no_sd ? " | NO SD" : "", power);
                } else
                    std::snprintf(header, sizeof header, "Meshable | %s | RF OFF%s | %s",
                                  saver ? "SAVER ON" : "SAVER OFF", no_sd ? " | NO SD" : "", power);
                frame_.put(0, header);
            } else
                frame_.put(0, saver ? "Meshable | ENERGY SAVER ON | RF OFF"
                                    : "Meshable | Energy Saver OFF | RF OFF");
        }
        const bool book = storage && storage->present() && storage->book.visible();
        if (storage && storage->present() && !frame_.blank) {
            if (book) {
                storage->book.draw(storage->rows, true);
                for (unsigned i = 1; i < storage->rows.size(); ++i)
                    frame_.put(i, storage->rows[i].data());
            } else if (!bt && shell_.status().screen == pager_app::Screen::home &&
                       !shell_.draft_paused() && controls_.overlay() == pager_app::Overlay::none)
                frame_.put(12, "P: Portable SD notes");
        }
        if (bt && !frame_.blank && !book) {
            if (bt->active()) {
                legible_title(bt_screen_.rows[0], saver, status, bt);
                legible = true;
            } else if (shell_.status().screen == pager_app::Screen::home &&
                       !shell_.draft_paused() && controls_.overlay() == pager_app::Overlay::none) {
                char hint[2 * pager_app::Frame::cols]{};
                const auto unread = bt->unread();
                char count[16]{};
                if (unread)
                    std::snprintf(count, sizeof count, " (%u new)",
                                  static_cast<unsigned>(unread > 99 ? 99 : unread));
                std::snprintf(hint, sizeof hint, "B: %s%s%s",
                              bt->lora_state() == contacts::App::Lora::absent ? "Bluetooth contacts"
                              : !bt->state().setup_done                       ? "Set up messaging"
                                                                              : "Contacts and LoRa",
                              count, storage && storage->present() ? " | P: SD notes" : "");
                frame_.put(12, hint);
            }
        }
        // Device tools on the legible tier: Home (v0.1.219) and every other
        // shell screen (v0.1.220). SD notes keep their own compact view.
        bool tools = false;
        if (!legible && !frame_.blank && !book) {
            char chips[ui::line_bytes + 1]{};
            if (bt) bt->status_line(chips, sizeof chips);
            // Home has its own page; every other shell screen and overlay is
            // the shell's frame reflowed onto the legible tier (v0.1.220).
            if (pager_app::legible_home(shell_, controls_, bt != nullptr,
                                        storage && storage->present(), chips, tools_page_) ||
                pager_app::legible_shell(frame_, shell_, controls_, tools_page_)) {
                ui::layout(tools_page_, ui::pager_legible.rows, tools_screen_);
                legible_title(tools_screen_.rows[0], saver, status, bt);
                tools = true;
            }
        }
        if (legible) {
            shown_.from(bt_screen_, frame_.blank, frame_.brightness);
            shown_.picture = bt ? bt->picture() : nullptr;
        } else if (tools)
            shown_.from(tools_screen_, frame_.blank, frame_.brightness);
        else
            shown_.from(frame_);
        if (!paint(*now, bt) || !current()) {
            fail(Fault::display);
            return state_;
        }
        // The keys are lit while the screen is, unless the user turned that
        // off or Energy Saver is on. A light that fails is no reason to stop.
        const bool wanted = controls_.energy().keyboard_light;
        (void)owner_.keyboard_light(presenter_.visible() && !frame_.blank &&
                                    (bt ? bt->key_light(wanted) : wanted));
        return state_;
    }
    // One terminal retirement; physical handle and power release stays with
    // board owner. No reuse of an uncertain bus or renderer.
    bool retire() noexcept {
        if (state_ == State::retired) return true;
        if (state_ == State::fault) return false;
        keyboard_.invalidate();
        power_.detach();
        gate_.inhibit();
        player_.shut(sound_ms_);
        motor_.stop();
        (void)owner_.keyboard_light(false);
        if (state_ != State::detached && !owner_.light_visible(false)) return fail(Fault::display);
        frame_.clear();
        frame_.blank = true;
        state_ = State::retired;
        return true;
    }
    unsigned wheel_recoveries() const noexcept { return wheel_recoveries_; }
    unsigned keyboard_recoveries() const noexcept { return keyboard_recoveries_; }
    const pager_input::Events::Felt& felt() const noexcept { return events_.felt(); }
    const pager_display::PanelCare& panel_care() const noexcept { return care_; }
    // More faults than this in a minute, and the keys and the wheel pause for a
    // second after each. They never stop the device (v0.1.263): it still
    // receives, shows and passes on.
    static constexpr unsigned input_fault_limit = 5;
    static constexpr std::uint64_t input_pause_ms = 1000, wheel_gap_ms = 100;
    std::uint64_t slow_logged_{};

private:
    // ---- the wheel and the keys ------------------------------------------------
    // Out of step: what was pressed or turned just now is dropped, never guessed.
    void lose_input(std::uint64_t now) noexcept {
        if (now - faults_from_ >= 60000) {
            faults_from_ = now;
            faults_ = 0;
        }
        if (++faults_ > input_fault_limit) mend_next_ = now + input_pause_ms;
        input_lost_ = true;
    }
    // Begins to watch them anew, once the wheel's button and the keys are let go.
    void mend_input(std::uint64_t now) noexcept {
        if (now < mend_next_) return;
        // Three times in a row nothing sensible: the chip has lost its settings.
        if (keys_bad_ >= 3) {
            keys_bad_ = 0;
            const bool there = owner_.revive_keys();
            ESP_LOGW("meshable", "Keyboard set up again: %s", there ? "done" : "no answer");
            mend_next_ = now + input_pause_ms;
            return;
        }
        std::optional<EncoderSample> wheel;
        if (owner_.has_encoder()) {
            wheel = owner_.encoder_sample();
            if (!wheel || wheel->pressed) return;
        }
        if (!owner_.keys_released()) return;
        if (!events_.recover(true) ||
            (wheel && (!events_.attach_encoder(wheel->phase, owner_.encoder_forward(), now,
                                               wheel_gap_ms, true) ||
                       !events_.attach_button(now, 25, wheel_gap_ms, true))) ||
            (keyboard_.faulted() && !keyboard_.resync(events_))) {
            events_.invalidate();
            mend_next_ = now + input_pause_ms;
            return;
        }
        input_lost_ = false;
    }
    // The first of each, so that a log says whether they are felt at all.
    void felt_first() noexcept {
        const auto& f = events_.felt();
        const unsigned now = (f.keys ? 1u : 0u) | (f.steps ? 2u : 0u) | (f.presses ? 4u : 0u);
        for (const auto& [bit, what] :
             {std::pair{1u, "key"}, {2u, "turn of the wheel"}, {4u, "press of the wheel"}})
            if (now & ~felt_said_ & bit) ESP_LOGI("meshable", "First %s felt", what);
        felt_said_ = now;
    }

    // ---- the screen ---------------------------------------------------------------
    // False: it cannot be reached any more.
    bool paint(std::uint64_t now, const contacts::App* app) noexcept {
        using Do = pager_display::PanelCare::Do;
        const auto radios = app ? app->radio_changes() : 0;
        const auto was = care_.restarts();
        const bool answered = care_.answers();
        const auto what = care_.step(gated_, presenter_, shown_.blank, radios, now);
        if (care_.answers() && !answered) ESP_LOGI("meshable", "Screen: it answers when asked");
        if (care_.restarts() != was)
            ESP_LOGW("meshable", "Screen: had lost its settings, started again (%u)",
                     care_.restarts());
        if (what == Do::fault) return false;
        // Its light goes off at once, whatever the panel is doing.
        if (what == Do::wait) return !shown_.blank || presenter_.service(shown_);
        return presenter_.service(shown_);
    }
    std::optional<std::uint64_t> millis() noexcept {
        const auto t = clock_.micros();
        if (!t || (last_us_ && *t < *last_us_)) return {};
        last_us_ = *t;
        return *t / 1000;
    }
    bool current() noexcept {
        if (owner_.runtime_epoch() != epoch_ ||
            (!owner_.externally_inhibited(handles_.charger, i2c_epoch_) &&
             !owner_.software_power_ready()))
            return false;
        for (auto h : {handles_.charger, handles_.gauge, handles_.keyboard})
            if (owner_.continuity_epoch(h) != i2c_epoch_) return false;
        return owner_.continuity_epoch(handles_.panel) == panel_epoch_ &&
               owner_.runtime_epoch() == epoch_;
    }
    bool reject(Fault f) noexcept {
        fault_ = f;
        state_ = State::fault;
        return false;
    }
    bool fail(Fault f) noexcept {
        if (state_ == State::fault) return false;
        fault_ = f;
        state_ = State::fault;
        gate_.inhibit();
        keyboard_.invalidate();
        power_.detach();
        frame_.clear();
        frame_.blank = true;
        (void)owner_.light_visible(false);
        (void)owner_.keyboard_light(false);
        player_.shut(sound_ms_);
        motor_.stop();
        owner_.latch_recovery();
        return false;
    }
    const char* detail_{"power or battery observation"};
    BoardOwner& owner_;
    Handles handles_;
    native_display::PanelWindow window_;
    pager_bus::SpiClock& clock_;
    const std::uint64_t budget_;
    std::optional<std::uint64_t> last_us_{};
    std::uint64_t epoch_{}, i2c_epoch_{}, panel_epoch_{};
    State state_{State::detached};
    Fault fault_{Fault::none};
    pager_app::SettingsKeeper keeper_{};
    unsigned wheel_recoveries_{}, keyboard_recoveries_{}, keys_bad_{}, faults_{}, felt_said_{};
    bool input_lost_{};
    std::uint64_t wheel_seen_{}, faults_from_{}, mend_next_{};
    std::uint32_t bt_attention_{};
    HoldButton side_{};
    std::uint64_t sound_ms_{};
    ui::Screen bt_screen_{};
    pager_display::Grid shown_{};
    ui::Page tools_page_{};
    ui::Screen tools_screen_{};
    // Legible title: the battery badge, or an urgent power word instead.
    static void legible_status(const pager_monitor::View& view, const char* note,
                               char (&out)[24]) noexcept {
        const char* urgent = note ? note : pager_app::power_header(view);
        const bool alarm = note ||
                           (view.battery && (view.battery->overtemperature() ||
                                             view.battery->shutdown_requested())) ||
                           !view.charger_display() || view.charger_display()->faulted();
        if (alarm) {
            std::snprintf(out, sizeof out, "%.23s", urgent);
            return;
        }
        char badge[16]{};
        pager_app::battery_badge(badge, view);
        std::snprintf(out, sizeof out, "%s", badge);
    }
    // App title on the left, the time and the battery right-aligned; amber while
    // Energy Saver is on.
    static void legible_title(ui::Line& line, bool saver, const char* status,
                              const contacts::App* app) noexcept {
        char tail[32]{}, time[12]{};
        if (app) app->clock_text(time, sizeof time);
        std::snprintf(tail, sizeof tail, "%s%s%s ", saver ? "SAVER" : "",
                      saver && *status ? " " : "", status);
        ui::title_band(line, saver ? ui::Role::saver : ui::Role::title, time, tail);
    }
    OfflineProtocol mt_{dualmesh::Network::meshtastic}, mc_{dualmesh::Network::meshcore};
    dualmesh::MessagingService messages_{mt_, mc_};
    dualmesh::Inbox inbox_;
    pager_bus::IdfChargerInhibit inhibit_;
    pager_bus::IdfPower power_;
    pager_monitor::Monitor monitor_{power_, power_};
    pager_app::Workspace workspace_;
    pager_app::Shell shell_{messages_, inbox_, monitor_, &workspace_};
    pager_app::Controller controls_{shell_};
    sound::Player player_{};
    sound::Vibration motor_{};
    pager_app::ChimeTone tone_{player_};
    pager_app::AlertQueue alerts_{tone_};
    pager_app::Runtime runtime_{shell_, controls_, messages_, inbox_, alerts_};
    pager_input::Events events_;
    native_input::IdfKeyboard keyboard_;
    pager_bus::SpiGate gate_;
    native_display::IdfPanel panel_;
    pager_display::GatedPanel gated_;
    pager_display::Presenter presenter_;
    pager_display::PanelCare care_{};
    pager_app::Frame frame_{};
};
}  // namespace meshable::native_pager
