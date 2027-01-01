#pragma once
#include "../app/frame.hpp"
#include "brand_mark.hpp"
#include "meshable/ui/page.hpp"
#include "meshable/ui/render.hpp"
#include <array>
#include <algorithm>
namespace meshable::pager_display {
using Pixel = ui::Pixel;
constexpr Pixel rgb(unsigned r, unsigned g, unsigned b) noexcept {
    return ui::rgb(r, g, b);
}
// Theme tokens under their historical names; values unchanged.
constexpr Pixel background = ui::night.surface, foreground = ui::night.text,
                accent = ui::night.accent, amber = ui::night.warn, header = ui::night.raised,
                muted = ui::night.muted;
// Original compact 5x7 bitmap alphabet, now shared by every device.
inline constexpr const auto& font = ui::compact5x7;
using Line = std::array<char, pager_app::Frame::cols + 1>;
// A grid row: a shell line or a legible row with its markup (wider of the two).
using GridLine = std::array<
    char, (ui::line_bytes > pager_app::Frame::cols ? ui::line_bytes : pager_app::Frame::cols) + 1>;
using Tile = std::array<Pixel, pager_app::Frame::width * 16>;
// A four-scanline strip bounds RAM and synchronous port work. Full tile
// remains a host convenience; both paths use the same coordinate renderer.
constexpr std::size_t strip_rows = 4;
// Place the 13x13 emblem in the existing 14-pixel unused footer, never in text rows.
constexpr std::size_t brand_x = pager_app::Frame::width - brand::size - 6;
constexpr std::size_t brand_y = pager_app::Frame::rows * 16;
static_assert(brand_y + brand::size < pager_app::Frame::height);
static_assert(ui::pager_compact.cols == pager_app::Frame::cols &&
              ui::pager_compact.rows == pager_app::Frame::rows);
inline void raster_footer(std::size_t y, std::size_t count, Pixel* pixels) noexcept {
    constexpr auto width = pager_app::Frame::width;
    std::fill_n(pixels, width * count, background);
    for (std::size_t sy = 0; sy < count; ++sy)
        if (y + sy >= brand_y && y + sy < brand_y + brand::size)
            for (std::size_t x = 0; x < brand::size; ++x)
                pixels[sy * width + brand_x + x] =
                    brand::pixel(x, y + sy - brand_y, pixels[sy * width + brand_x + x]);
}
using Strip = std::array<Pixel, pager_app::Frame::width * strip_rows>;
// Shell rows keep their meaning: row 0 is the header (amber while Energy
// Saver is on), controller focus, rows 11-12 secondary, the rest content.
inline ui::Role shell_role(std::string_view text, std::size_t row, bool focus) noexcept {
    if (focus) return ui::Role::focus;
    if (row == 0)
        return text.find("ENERGY SAVER ON") != std::string_view::npos ? ui::Role::saver
                                                                      : ui::Role::title;
    return row >= 11 ? ui::Role::muted : ui::Role::text;
}
template <std::size_t N>
inline void raster_rows(const Line& line, std::size_t row, std::array<Pixel, N>& pixels,
                        std::size_t first, bool focus) noexcept {
    constexpr auto width = pager_app::Frame::width;
    static_assert(N % width == 0 && N / width <= 16);
    constexpr auto height = N / width;
    if (first > 16 - height) {
        pixels.fill(background);
        return;
    }
    const auto text = std::string_view(line.data(), pager_app::Frame::cols);
    ui::render_row(ui::pager_compact, ui::night, text, shell_role(text, row, focus), first, height,
                   pixels.data());
}
inline void raster(const Line& line, std::size_t row, Tile& tile, bool focus) noexcept {
    raster_rows(line, row, tile, 0, focus);
}
// What the panel shows: a text grid for one tier. The shell's Frame maps to
// the compact tier; legible screens (Bluetooth contacts) bring their own rows.
struct Grid {
    static constexpr std::size_t max_rows = 15;
    const ui::Tier* tier{&ui::pager_compact};
    std::array<GridLine, max_rows> text{};
    std::array<ui::Role, max_rows> roles{};
    std::uint8_t tone{ui::mint};
    bool blank{};
    unsigned brightness{75};
    const ui::Picture* picture{};  // what picture rows show; set right before painting
    void from(const pager_app::Frame& frame) noexcept {
        picture = nullptr;
        tier = &ui::pager_compact;
        blank = frame.blank;
        brightness = frame.brightness;
        tone = ui::mint;
        for (std::size_t r = 0; r < pager_app::Frame::rows; ++r) {
            text[r].fill(0);
            std::copy_n(frame.lines[r].data(), pager_app::Frame::cols, text[r].data());
            roles[r] = shell_role(std::string_view(frame.lines[r].data(), pager_app::Frame::cols),
                                  r, frame.focused[r]);
        }
    }
    // A laid-out legible page; rows beyond the tier stay unused.
    void from(const ui::Screen& screen, bool blank_screen, unsigned level) noexcept {
        picture = nullptr;
        tier = &ui::pager_legible;
        blank = blank_screen;
        brightness = level;
        tone = screen.tone;
        for (std::size_t r = 0; r < max_rows; ++r) {
            text[r].fill(0);
            roles[r] = ui::Role::text;
        }
        for (std::size_t r = 0; r < screen.count && r < ui::pager_legible.rows; ++r) {
            std::copy_n(screen.rows[r].text.data(), ui::line_bytes, text[r].data());
            roles[r] = screen.rows[r].role;
        }
    }
};
// One synchronous bounded strip per service call; port must consume/copy before return.
// Light output is separate from panel RAM; no bus/rail assumptions or hardware attachment.
enum class PixelWrite { complete, deferred, fault };
// Starting the panel again without its supply (panel_care.hpp): reset and wake
// each need a wait after them; the settings harm nothing while it runs.
enum class PanelStep : std::uint8_t { reset, wake, settings };
enum class PanelAnswer : std::uint8_t {
    none,  // it cannot be asked
    right,
    wrong  // not the settings it was given, or no words at all
};
class PanelPort {
public:
    virtual ~PanelPort() = default;
    virtual bool healthy() noexcept { return true; }
    virtual bool visible(bool on) noexcept = 0;
    // Stage level while hidden; must not turn on the backlight by itself.
    virtual bool brightness(unsigned percent) noexcept = 0;
    // Deferred means no pixel effect and no retained ownership or pointer.
    // Complete means synchronous consumption and release; fault is uncertain.
    virtual PixelWrite write(std::size_t y, std::size_t height, const Pixel* pixels) noexcept = 0;
    virtual PixelWrite care(PanelStep) noexcept { return PixelWrite::complete; }
    virtual PanelAnswer answer() noexcept { return PanelAnswer::none; }
};
// Writes to repaint every row of a tier plus its footer, one strip each.
constexpr std::size_t refresh_writes(const ui::Tier& tier) noexcept {
    return tier.rows * ((tier.cell_h + strip_rows - 1) / strip_rows) +
           (tier.height - tier.text_height() + strip_rows - 1) / strip_rows;
}
class Presenter final {
public:
    explicit Presenter(PanelPort& port) noexcept : port_(port) {}
    Presenter(const Presenter&) = delete;
    Presenter& operator=(const Presenter&) = delete;
    static constexpr std::size_t max_write_rows = strip_rows;
    static constexpr std::size_t full_refresh_writes = refresh_writes(ui::pager_compact);
    bool service(const pager_app::Frame& frame) noexcept {
        grid_.from(frame);
        return service(grid_);
    }
    // Legible screens: the caller's grid must stay valid only during the call.
    bool service(const Grid& grid) noexcept {
        if (fault_) return false;
        if (!port_.healthy()) return fail();
        if (grid.brightness < 25 || grid.brightness > 100 || !grid.tier ||
            grid.tier->rows > Grid::max_rows)
            return fail();
        if (!known_ || grid.blank) {
            if ((!known_ || visible_) && !port_.visible(false)) return fail();
            known_ = true;
            visible_ = false;
            forget();
            if (grid.blank) return true;
        }
        // A different tier or section hue repaints everything, footer included.
        if (grid.tier != tier_ || grid.tone != tone_) {
            tier_ = grid.tier;
            tone_ = grid.tone;
            forget();
        }
        const auto& tier = *tier_;
        if (nothing_new(grid)) bottom_rows_ = 0;  // the last of renew()
        // Clear the remaining display rows below the text without a full-height tile.
        const auto bottom_start = tier.text_height();
        const auto bottom_height = tier.height - bottom_start;
        if (bottom_rows_ < bottom_height) {
            const auto count = std::min(strip_rows, bottom_height - bottom_rows_);
            if (tier_ == &ui::pager_compact)
                raster_footer(bottom_start + bottom_rows_, count, strip_.data());
            else
                std::fill_n(strip_.data(), tier.width * count, background);
            const auto result = port_.write(bottom_start + bottom_rows_, count, strip_.data());
            if (result == PixelWrite::deferred) return true;
            if (result != PixelWrite::complete) return fail();
            bottom_rows_ += count;
            return true;
        }
        // Finish a coherent captured text row, even if the caller's reusable
        // grid changes between calls. Cache only after the last checked strip.
        // The next scan notices newer content; blanking cancels immediately.
        for (std::size_t i = 0; i < 2 * tier.rows && !partial_; ++i) {
            const auto row = (cursor_ + i) % tier.rows;
            // First what has changed, then what is only drawn once more.
            if (i < tier.rows ? shows(grid, row) : !old_[row]) continue;
            row_ = row;
            staged_ = grid.text[row];
            staged_role_ = grid.roles[row];
            offset_ = 0;
            partial_ = true;
        }
        if (partial_) {
            const auto count = std::min(strip_rows, std::size_t{tier.cell_h} - offset_);
            ui::render_row(tier, ui::night, std::string_view(staged_.data(), staged_.size()),
                           staged_role_, offset_, count, strip_.data(), tone_, grid.picture);
            const auto result = port_.write(row_ * tier.cell_h + offset_, count, strip_.data());
            if (result == PixelWrite::deferred) return true;
            if (result != PixelWrite::complete) return fail();
            offset_ += count;
            if (offset_ == tier.cell_h) {
                valid_[row_] = true;
                old_[row_] = false;
                cache_[row_] = staged_;
                cached_role_[row_] = staged_role_;
                cursor_ = (row_ + 1) % tier.rows;
                partial_ = false;
            }
            return true;
        }
        if (level_ != grid.brightness) {
            if (!port_.brightness(grid.brightness)) return fail();
            level_ = grid.brightness;
        }
        if (!visible_) {
            if (!port_.visible(true)) return fail();
            visible_ = true;
        }
        return true;
    }
    // Everything is drawn once more, behind whatever changes meanwhile. What is
    // seen stays, unless the panel had lost some of it.
    void renew() noexcept {
        old_.fill(true);
        old_bottom_ = true;
    }
    // The light goes off, and comes back with the next whole picture.
    bool hide() noexcept {
        forget();
        visible_ = false;
        return port_.visible(false) || fail();
    }
    bool fault() const noexcept { return fault_; }
    bool visible() const noexcept { return visible_; }
    const ui::Tier& tier() const noexcept { return *tier_; }

private:
    bool shows(const Grid& grid, std::size_t row) const noexcept {
        return valid_[row] && cache_[row] == grid.text[row] && cached_role_[row] == grid.roles[row];
    }
    // All rows are as they should be, and the rest below them is still to be
    // drawn once more.
    bool nothing_new(const Grid& grid) noexcept {
        if (!old_bottom_ || partial_) return false;
        for (std::size_t row = 0; row < tier_->rows; ++row)
            if (old_[row] || !shows(grid, row)) return false;
        old_bottom_ = false;
        return true;
    }
    void forget() noexcept {
        valid_.fill(false);
        old_.fill(false);
        old_bottom_ = false;
        bottom_rows_ = 0;
        partial_ = false;
        offset_ = 0;
        cursor_ = 0;
    }
    bool fail() noexcept {
        fault_ = true;
        if (port_.visible(false)) visible_ = false;
        return false;
    }
    PanelPort& port_;
    Strip strip_{};
    Grid grid_{};
    const ui::Tier* tier_{&ui::pager_compact};
    std::array<GridLine, Grid::max_rows> cache_{};
    GridLine staged_{};
    std::uint8_t tone_{ui::mint};
    std::array<bool, Grid::max_rows> valid_{}, old_{};
    std::array<ui::Role, Grid::max_rows> cached_role_{};
    ui::Role staged_role_{};
    std::size_t cursor_{}, row_{}, offset_{}, bottom_rows_{};
    unsigned level_{};
    bool known_{}, visible_{}, fault_{}, partial_{}, old_bottom_{};
};
}  // namespace meshable::pager_display
