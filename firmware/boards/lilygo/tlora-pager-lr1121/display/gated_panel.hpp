#pragma once
#include "raster.hpp"
#include "../bus/spi_gate.hpp"
#include <optional>
namespace meshable::pager_display {
// The clock and gate belong to the same serialized dispatcher. Light operations
// must be independent of SPI; the downstream port must synchronously consume
// pixels and release the bus on complete or defer. No SDK/DMA/CS binding here.
using PanelClock = pager_bus::SpiClock;
class GatedPanel final : public PanelPort {
public:
    GatedPanel(PanelPort& downstream, pager_bus::SpiGate& gate, PanelClock& clock,
               std::uint64_t budget_us) noexcept
        : downstream_(downstream), gate_(gate), clock_(clock), budget_(budget_us) {}
    GatedPanel(const GatedPanel&) = delete;
    GatedPanel& operator=(const GatedPanel&) = delete;
    bool healthy() noexcept override { return !gate_.faulted() && downstream_.healthy(); }
    bool visible(bool on) noexcept override {
        return (!on || !gate_.faulted()) && downstream_.visible(on);
    }
    bool brightness(unsigned percent) noexcept override {
        return !gate_.faulted() && downstream_.brightness(percent);
    }
    PixelWrite write(std::size_t y, std::size_t height, const Pixel* pixels) noexcept override {
        if (!pixels || !height || height > strip_rows || y >= pager_app::Frame::height ||
            height > pager_app::Frame::height - y || !budget_)
            return PixelWrite::fault;
        const auto before = clock_.micros();
        if (!before || !pager_bus::representable_spi_deadline(*before, budget_)) {
            gate_.inhibit();
            return PixelWrite::fault;
        }
        if (!gate_.observe(*before)) return PixelWrite::fault;
        constexpr auto limit = strip_rows * pager_app::Frame::width * sizeof(Pixel);
        const auto bytes = height * pager_app::Frame::width * sizeof(Pixel);
        const auto grant =
            gate_.begin(pager_bus::SpiClient::display, bytes, limit, *before, budget_);
        if (!grant.id) return gate_.faulted() ? PixelWrite::fault : PixelWrite::deferred;
        const auto result = downstream_.write(y, height, pixels);
        const auto after = clock_.micros();
        const bool released = result == PixelWrite::complete || result == PixelWrite::deferred;
        if (!after) {
            gate_.inhibit();
            return PixelWrite::fault;
        }
        if (!gate_.complete(grant, released, *after)) return PixelWrite::fault;
        return result;
    }

private:
    PanelPort& downstream_;
    pager_bus::SpiGate& gate_;
    PanelClock& clock_;
    std::uint64_t budget_;
};
}  // namespace meshable::pager_display
