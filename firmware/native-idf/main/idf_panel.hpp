#pragma once
#include "driver/spi_master.h"
#include "display/gated_panel.hpp"
#include "panel_commands.hpp"
#include <array>
#include <cstdint>
namespace meshable::native_display {
// The external board owner must establish panel initialization, RGB565/MSB-first
// landscape mapping, SPI device configuration, CS/D-C wiring and exclusive
// dispatcher ownership. This interface is not evidence that those exist.
class PreparedPanelOwner {
public:
    virtual ~PreparedPanelOwner() = default;
    // A nonzero epoch identifies continuous electrical preparation of this
    // exact handle. The external serialized owner must change it on every
    // loss, even if the same handle returns; unknown/overflow returns null.
    virtual std::optional<std::uint64_t> continuity_epoch(spi_device_handle_t) noexcept = 0;
    virtual bool data_mode(bool data) noexcept = 0;
    // Independent, SPI-free light path. Hiding remains available on a bus fault.
    virtual bool light_visible(bool on) noexcept = 0;
    virtual bool light_level(unsigned percent) noexcept = 0;
};
struct PanelWindow {
    std::uint16_t x{}, y{}, columns{}, rows{};
    bool valid() const noexcept {
        return columns >= pager_app::Frame::width && rows >= pager_app::Frame::height &&
               x <= columns - pager_app::Frame::width && y <= rows - pager_app::Frame::height;
    }
};
// Detached ST7796-family write candidate; use only behind the existing GatedPanel.
// The caller must maintain both this object and the prepared owner until verified
// recovery after any fault. No attachment, init, DMA allocation, reset or pin writes
// are provided here. SDK polling is synchronous, NOT a bounded-time operation.
class IdfPanel final : public pager_display::PanelPort {
public:
    IdfPanel() = default;
    IdfPanel(PreparedPanelOwner& owner, spi_device_handle_t handle, PanelWindow window,
             pager_bus::SpiGate& gate, pager_display::PanelClock& clock) noexcept
        : owner_(&owner), handle_(handle), window_(window), gate_(&gate), clock_(&clock) {}
    IdfPanel(const IdfPanel&) = delete;
    IdfPanel& operator=(const IdfPanel&) = delete;
    bool faulted() const noexcept { return fault_; }
    bool healthy() noexcept override {
        if (!owner_ || fault_ || !gate_ || gate_->faulted() || !handle_ || !window_.valid())
            return false;
        if (!owner_current()) {
            fail();
            return false;
        }
        return true;
    }
    bool visible(bool on) noexcept override {
        if (!owner_) return false;
        if (!on) return owner_->light_visible(false);  // independent hide even on fault
        if (!healthy()) return false;
        if (!owner_->light_visible(true) || !healthy()) {
            fail();
            (void)owner_->light_visible(false);
            return false;
        }
        return true;
    }
    bool brightness(unsigned percent) noexcept override {
        if (percent < 25 || percent > 100 || !healthy()) return false;
        if (!owner_->light_level(percent) || !healthy()) {
            fail();
            (void)owner_->light_visible(false);
            return false;
        }
        return true;
    }
    pager_display::PixelWrite write(std::size_t y, std::size_t height,
                                    const pager_display::Pixel* pixels) noexcept override {
        using R = pager_display::PixelWrite;
        if (!window_.valid() || !pixels || !height || height > pager_display::strip_rows ||
            y >= pager_app::Frame::height || height > pager_app::Frame::height - y || !my_turn())
            return fail();
        const auto x0 = window_.x,
                   x1 = static_cast<std::uint16_t>(x0 + pager_app::Frame::width - 1);
        const auto y0 = static_cast<std::uint16_t>(window_.y + y),
                   y1 = static_cast<std::uint16_t>(y0 + height - 1);
        if (!command(0x2a) || !range(x0, x1) || !command(0x2b) || !range(y0, y1) || !command(0x2c))
            return fail();
        const auto count = height * pager_app::Frame::width;
        for (std::size_t i = 0; i < count; ++i) {
            bytes_[2 * i] = static_cast<std::uint8_t>(pixels[i] >> 8);
            bytes_[2 * i + 1] = static_cast<std::uint8_t>(pixels[i]);
        }
        return phase(true, count * 2) ? R::complete : fail();
    }
    // Reset and wake as at the start; the waits after them are the caller's.
    pager_display::PixelWrite care(pager_display::PanelStep step) noexcept override {
        using Step = pager_display::PanelStep;
        if (!my_turn()) return fail();
        for (const auto& c : panel_commands) {
            const auto kind = c.code == 0x01   ? Step::reset
                              : c.code == 0x11 ? Step::wake
                                               : Step::settings;
            // A panel that sleeps is woken with the settings, too; one that
            // does not takes no notice.
            if (kind != step && !(step == Step::settings && kind == Step::wake)) continue;
            if (!command(c.code)) return fail();
            if (!c.size) continue;
            for (std::size_t i = 0; i < c.size; ++i)
                bytes_[i] = c.data[i];
            if (!phase(true, c.size)) return fail();
        }
        return pager_display::PixelWrite::complete;
    }
    pager_display::PanelAnswer answer() noexcept override {
        using A = pager_display::PanelAnswer;
        if (!my_turn()) {
            fail();
            return A::wrong;
        }
        for (const auto& t : panel_truths) {
            std::uint8_t said = 0;
            if (!ask(t.ask, said)) {
                fail();
                return A::wrong;
            }
            if ((said & t.bits) != t.answer) return A::wrong;
        }
        return A::right;
    }

private:
    // Only within a turn the dispatcher gave: direct use is denied.
    bool my_turn() noexcept {
        if (fault_ || !owner_ || !gate_ || !clock_ || !handle_ || !owner_current()) return false;
        grant_ = gate_->active_grant(pager_bus::SpiClient::display);
        return grant_.id != 0;
    }
    // One register. It is read slower than pictures are written.
    bool ask(std::uint8_t reg, std::uint8_t& said) noexcept {
        if (!boundary() || !owner_->data_mode(false) || !boundary()) return false;
        bytes_[0] = reg;
        bytes_[1] = 0;
        alignas(4) std::uint8_t heard[4]{};
        transaction_ = {};
        transaction_.length = 16;
        transaction_.tx_buffer = bytes_.data();
        transaction_.rx_buffer = heard;
        transaction_.override_freq_hz = panel_read_hz;
        slow_ = true;  // the driver stays at it until it is told otherwise
        if (spi_device_polling_transmit(handle_, &transaction_) != ESP_OK) return false;
        said = heard[1];
        return boundary();
    }
    pager_display::PixelWrite fail() noexcept {
        fault_ = true;
        if (gate_) gate_->inhibit();
        return pager_display::PixelWrite::fault;
    }
    bool command(std::uint8_t value) noexcept {
        bytes_[0] = value;
        return phase(false, 1);
    }
    bool range(std::uint16_t first, std::uint16_t last) noexcept {
        bytes_[0] = static_cast<std::uint8_t>(first >> 8);
        bytes_[1] = static_cast<std::uint8_t>(first);
        bytes_[2] = static_cast<std::uint8_t>(last >> 8);
        bytes_[3] = static_cast<std::uint8_t>(last);
        return phase(true, 4);
    }
    bool owner_current() noexcept {
        const auto epoch = owner_->continuity_epoch(handle_);
        if (!epoch || !*epoch || (epoch_ && *epoch != epoch_)) return false;
        epoch_ = *epoch;
        return true;
    }
    bool boundary() noexcept {
        const auto now = clock_->micros();
        return now && gate_->current(grant_, *now) && owner_current();
    }
    bool phase(bool data, std::size_t size) noexcept {
        if (!boundary() || !owner_->data_mode(data) || !boundary()) return false;
        transaction_ = {};
        transaction_.length = size * 8;
        transaction_.tx_buffer = bytes_.data();
        if (slow_) transaction_.override_freq_hz = panel_write_hz;
        slow_ = false;
        // No automatic retry: an error can leave an unknown controller/SDK state.
        if (spi_device_polling_transmit(handle_, &transaction_) != ESP_OK) return false;
        return boundary();
    }
    PreparedPanelOwner* owner_{};
    spi_device_handle_t handle_{};
    PanelWindow window_{};
    bool fault_{}, slow_{};
    pager_bus::SpiGate* gate_{};
    pager_display::PanelClock* clock_{};
    pager_bus::SpiGrant grant_{};
    std::uint64_t epoch_{};
    spi_transaction_t transaction_{};
    alignas(4)
        std::array<std::uint8_t, pager_display::strip_rows * pager_app::Frame::width * 2> bytes_{};
};
}  // namespace meshable::native_display
