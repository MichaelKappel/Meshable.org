// Compile-only integration probe. DO NOT FLASH: no validated PMIC initialization.
// No radio, peripheral bus initialization, secrets or storage access.
#include <Arduino.h>
#include <stdint.h>
#include <DualMeshCore.h>
#include <PagerApp.h>
#if !defined(CONFIG_IDF_TARGET_ESP32S3)
#error "This probe is intended for ESP32-S3 only"
#endif
#if !defined(ARDUINO_USB_CDC_ON_BOOT) || !ARDUINO_USB_CDC_ON_BOOT
#error "Enable USB CDC On Boot in the board settings"
#endif
#if !defined(ARDUINO_T_LORA_PAGER) || !defined(ARDUINO_LILYGO_LORA_LR1121)
#error "Select the T-LoRa Pager LR1121 board revision"
#endif
// Compile against the actual selected Arduino variant. No GPIO calls are made.
#include <pins_arduino.h>
#include "bus/pager_pins.hpp"
namespace pin = meshable::pager_board;
static_assert(SDA == pin::sda && SCL == pin::scl && MISO == pin::spi_miso &&
                  MOSI == pin::spi_mosi && SCK == pin::spi_sck,
              "Pager shared bus mismatch");
static_assert(SD_CS == pin::sd_cs && LORA_CS == pin::radio_cs && DISP_CS == pin::display_cs &&
                  NFC_CS == pin::nfc_cs,
              "Pager CS mismatch");
static_assert(LORA_IRQ == pin::radio_irq && LORA_RST == pin::radio_reset &&
                  LORA_BUSY == pin::radio_busy,
              "Pager radio mismatch");
static_assert(KB_INT == pin::keyboard_irq && KB_BACKLIGHT == pin::keyboard_bl &&
                  ROTARY_A == pin::encoder_a && ROTARY_B == pin::encoder_b &&
                  ROTARY_C == pin::encoder_push,
              "Pager input mismatch");
static_assert(DISP_DC == pin::display_dc && DISP_BL == pin::display_bl &&
                  DISP_RST == pin::display_reset,
              "Pager panel mismatch");
static_assert(GPS_TX == pin::gnss_tx && GPS_RX == pin::gnss_rx && GPS_PPS == pin::gnss_pps,
              "Pager GNSS mismatch");
static_assert(I2S_MCLK == pin::i2s_mclk && I2S_SCK == pin::i2s_sck && I2S_WS == pin::i2s_ws &&
                  I2S_SDOUT == pin::i2s_out && I2S_SDIN == pin::i2s_in,
              "Pager audio mismatch");
static_assert(RTC_INT == pin::rtc_irq && NFC_INT == pin::nfc_irq && SENSOR_INT == pin::imu_irq,
              "Pager IRQ mismatch");
static_assert(EXPANDS_DRV_EN == pin::haptics.index() && EXPANDS_AMP_EN == pin::amp.index() &&
                  EXPANDS_KB_RST == pin::keyboard_reset.index() &&
                  EXPANDS_LORA_EN == pin::radio.index() && EXPANDS_GPS_EN == pin::gnss.index() &&
                  EXPANDS_NFC_EN == pin::nfc.index() && EXPANDS_GPS_RST == pin::gnss_reset.index(),
              "Pager expander port 0 mismatch");
static_assert(EXPANDS_KB_EN == pin::keyboard.index() && EXPANDS_GPIO_EN == pin::expansion.index() &&
                  EXPANDS_SD_DET == pin::sd_detect.index() &&
                  EXPANDS_SD_PULLEN == pin::sd_pull.index() &&
                  EXPANDS_SD_EN == pin::sd_power.index(),
              "Pager expander port 1 mismatch");
// Instantiate SDK-facing storage templates for compile checking without constructing
// a filesystem, acquiring a lease or performing any physical I/O.
template class meshable::pager_storage::ArduinoJournalSlots<meshable::pager_storage::SlotIo,
                                                            meshable::pager_storage::Record>;
template class meshable::pager_storage::ArduinoJournalSlots<
    meshable::pager_storage::WorkspaceSlots, meshable::pager_storage::WorkspaceRecord>;
namespace {
constexpr uint32_t heartbeat_ms = 2000;
uint32_t last_heartbeat = 0;
bool core_ok = false;

// No hardware methods: a successful submit is only a diagnostic observation.
class DiagnosticProtocol final : public dualmesh::IProtocol {
public:
    // Explicit synthetic admission: this adapter cannot emit RF.
    std::uint32_t tx_epoch() const noexcept override { return 1; }
    dualmesh::Error admit_tx(const dualmesh::Message&) noexcept override {
        return dualmesh::Error::none;
    }

    dualmesh::Network network_;
    bool active_{};

public:
    bool synthetic_receive{};
    explicit DiagnosticProtocol(dualmesh::Network network) : network_(network) {}
    dualmesh::Network network() const noexcept override { return network_; }
    bool start() noexcept override {
        active_ = true;
        return true;
    }
    bool stop() noexcept override {
        active_ = false;
        return true;
    }
    dualmesh::ServiceState service(dualmesh::DecodedMessage& d) noexcept override {
        if (!active_ || !synthetic_receive) return dualmesh::ServiceState::idle;
        synthetic_receive = false;
        d.sender.assign("diagnostic");
        d.text.assign("alert");
        return dualmesh::ServiceState::received;
    }
    dualmesh::Error submit(const dualmesh::Message& message) noexcept override {
        return active_ && message.network == network_ ? dualmesh::Error::none
                                                      : dualmesh::Error::offline;
    }
};

class DiagnosticPcm final : public meshable::pager_audio::PcmPort {
public:
    unsigned requests{};
    std::size_t samples{};
    bool begin() noexcept override {
        ++requests;
        return true;
    }
    meshable::pager_audio::Io offer(const std::int16_t*, std::size_t count,
                                    std::size_t& consumed) noexcept override {
        samples += count;
        consumed = count;
        return meshable::pager_audio::Io::ready;
    }
    meshable::pager_audio::Io drain() noexcept override { return meshable::pager_audio::Io::ready; }
    bool abort() noexcept override { return true; }
};
class DiagnosticPanel final : public meshable::pager_display::PanelPort {
public:
    bool shown{};
    unsigned writes{};
    bool brightness(unsigned percent) noexcept override { return percent >= 25 && percent <= 100; }
    bool visible(bool on) noexcept override {
        shown = on;
        return true;
    }
    meshable::pager_display::PixelWrite write(
        std::size_t y, std::size_t height,
        const meshable::pager_display::Pixel*) noexcept override {
        using R = meshable::pager_display::PixelWrite;
        ++writes;
        return height && height <= meshable::pager_display::Presenter::max_write_rows &&
                       y + height <= 222
                   ? R::complete
                   : R::fault;
    }
};
class DiagnosticPanelClock final : public meshable::pager_display::PanelClock {
public:
    std::optional<std::uint64_t> micros() noexcept override { return now_++; }

private:
    std::uint64_t now_{};
};
bool core_self_test() {
    using namespace dualmesh;
    // Fixed buffers live in static storage, not on the small embedded task stack.
    static DiagnosticProtocol mt(Network::meshtastic), mc(Network::meshcore);
    static MessagingService service(mt, mc);
    static Inbox inbox;
    Outcome out{};
    IncomingMessage incoming{};
    const auto a = service.enqueue(Network::meshtastic, "diagnostic", "one");
    const auto b = service.enqueue(Network::meshcore, "diagnostic", "two");
    const bool passed = a.error == Error::none && b.error == Error::none &&
                        service.activate(Network::meshtastic) == Error::none && service.pump(out) &&
                        out.id == a.id && out.delivery == Delivery::submitted &&
                        service.activate(Network::meshcore) == Error::none && service.pump(out) &&
                        out.id == b.id && out.delivery == Delivery::submitted &&
                        service.pending() == 0 &&
                        inbox.receive(Network::meshcore, "diagnostic", "reply") == Error::none &&
                        inbox.pop(incoming) && incoming.network == Network::meshcore &&
                        incoming.text.view() == "reply" && inbox.pending() == 0;
    const auto stopped = service.shutdown();
    // Compile the actual SDK-facing read-only adapter and application together.
    // The port is deliberately unattached: not even a register-pointer I2C
    // transaction is allowed in this diagnostic. No charge enable path.
    static meshable::pager_bus::PowerBus ports(Wire);
    static meshable::pager_monitor::Monitor monitor(ports, ports);
    static meshable::pager_app::Workspace workspace;
    workspace.set_recording(true);
    static meshable::pager_app::Shell shell(service, inbox, monitor, &workspace);
    static meshable::pager_app::Controller controls(shell);
    using namespace meshable::pager_app;
    using namespace meshable::pager_monitor;
    controls.sleep();
    const bool woke_without_action =
        controls.key(1, true, Action::select) == ActionResult::consumed && controls.awake() &&
        controls.key(1, false, Action::select) == ActionResult::consumed;
    const bool ui_ok =
        shell.open(Screen::networks) && shell.select(Network::meshcore) == Error::none &&
        shell.compose(Network::meshtastic) && shell.set_destination("diagnostic") &&
        shell.set_text("reviewed") && shell.confirm().error == Error::invalid && shell.review() &&
        shell.confirm().error == Error::none && shell.status().meshtastic_pending == 1 &&
        shell.status().active == Network::meshcore && !service.pump(out) &&
        shell.open(Screen::networks) && shell.select(Network::meshtastic) == Error::none &&
        service.pump(out) && shell.open(Screen::power) && shell.poll(0) == Poll::sampling &&
        shell.poll(0) == Poll::sampled && shell.battery(0).gauge_state == State::failed &&
        !shell.battery(0).battery && !ports.attached();
    static DiagnosticPcm pcm;
    static meshable::pager_audio::PcmAlert tone(pcm);
    static AlertQueue alert(tone);
    static Runtime runtime(shell, controls, service, inbox, alert);
    controls.key(2, true, Action::toggle_saver);
    controls.key(2, false, Action::toggle_saver);
    static Frame frame;
    render_frame(frame, shell, controls, 0);
    const bool saver_visible =
        std::string_view(frame.lines[0].data()).find("ENERGY SAVER ON") != std::string_view::npos;
    static DiagnosticPanel panel;
    static meshable::pager_bus::SpiGate display_gate;
    static DiagnosticPanelClock display_clock;
    static meshable::pager_display::GatedPanel gated_panel(panel, display_gate, display_clock, 10);
    static meshable::pager_display::Presenter presenter(gated_panel);
    display_gate.radio_pending(true);
    if (!presenter.service(frame) || panel.writes || panel.shown) return false;
    display_gate.radio_pending(false);
    for (unsigned i = 0; i <= meshable::pager_display::Presenter::full_refresh_writes; ++i)
        if (!presenter.service(frame)) return false;
    if (!panel.shown || panel.writes != meshable::pager_display::Presenter::full_refresh_writes)
        return false;
    static PresentationLoop loop(runtime, shell, controls, presenter, tone, frame);
    // A detached slot owner: no mounted filesystem or storage I/O.
    class DetachedSlots final : public meshable::pager_storage::SlotIo {
        meshable::pager_storage::SlotState read(
            unsigned, meshable::pager_storage::Record&) noexcept override {
            return meshable::pager_storage::SlotState::unavailable;
        }
        bool replace(unsigned, const meshable::pager_storage::Record&) noexcept override {
            return false;
        }
    } slots;
    meshable::pager_storage::SdSettings storage(slots);
    if (controls.settings().load(storage)) return false;  // deliberately detached
    const auto queued = service.enqueue(Network::meshtastic, "diagnostic", "screen off");
    controls.sleep();
    mt.synthetic_receive = true;
    const auto result = loop.tick(1000);
    const auto tick = result.runtime;
    render_frame(frame, shell, controls, 1000);
    const bool energy_ok =
        controls.energy().mode == EnergyMode::saver && !controls.awake() &&
        controls.energy().messaging && controls.energy().message_sound && saver_visible &&
        frame.blank && queued.error == Error::none && tick.processed &&
        tick.outcome.id == queued.id && tick.protocol == ServiceState::received &&
        tick.receive_error == Error::none && pcm.requests == 1 && result.panel_ok && !panel.shown &&
        alert.active() && inbox.pop(incoming) && incoming.text.view() == "alert";
    for (unsigned i = 0; i < 27; ++i)
        loop.tick(1001 + i);
    const bool audio_ok =
        pcm.samples == meshable::pager_audio::PcmAlert::sample_count && !alert.active();
    static meshable::pager_storage::WorkspaceRecord record;
    static Workspace decoded;
    const bool workspace_ok = meshable::pager_storage::encode_workspace(workspace, 1, record) &&
                              meshable::pager_storage::decode_workspace(record, decoded) &&
                              decoded.history_size() == 2 &&
                              decoded.history(0)->kind == HistoryKind::queued &&
                              decoded.history(1)->kind == HistoryKind::received;
    controls.key(3, true, Action::select);
    controls.key(3, false, Action::select);  // wake only
    const bool opened_history = shell.open(Screen::history);
    render_frame(frame, shell, controls, 1030);
    const bool history_ok = opened_history && std::string_view(frame.lines[7].data()) == "reviewed";
    return history_ok && workspace_ok && audio_ok && passed && stopped == Error::none &&
           woke_without_action && ui_ok && energy_ok && service.shutdown() == Error::none;
}
}  // namespace
void setup() {
    Serial.begin(115200);
    core_ok = core_self_test();
    last_heartbeat = static_cast<uint32_t>(millis());
}
void loop() {
    const auto now = static_cast<uint32_t>(millis());
    // Unsigned subtraction also works when the millisecond counter wraps.
    if (now - last_heartbeat >= heartbeat_ms) {
        last_heartbeat = now;
        Serial.println(core_ok
                           ? "MESHABLE BRINGUP 0.1.240 | INTEGRATION SELF-TEST PASS | RF DISABLED"
                           : "MESHABLE BRINGUP 0.1.240 | INTEGRATION SELF-TEST FAIL | RF DISABLED");
    }
    delay(1);  // Yield to the embedded runtime; no serial input is consumed.
}
