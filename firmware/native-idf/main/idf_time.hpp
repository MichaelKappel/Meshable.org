#pragma once
// The device's clock on real hardware (v0.1.253): the wires behind
// clocks::Board. The chip is the Pager's (PCF85063A on its I2C bus), the GPS
// receiver idf_gps.hpp; the computer's line comes in on the
// USB port that also carries the boot log. How the user wants to see the time
// stays in the device's own memory, beside the other device settings.
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_rtc_time.h"
#include "esp_timer.h"
#include "hal/usb_serial_jtag_ll.h"
#include "meshable/clock/keeper.hpp"
#include "meshable/contacts/app.hpp"

namespace meshable::native_clock {

// The bus owner's side of the clock chip.
class ChipBus {
public:
    virtual bool clock_read(std::uint8_t first, std::uint8_t* out, std::size_t size) noexcept = 0;
    virtual bool clock_write(std::uint8_t first, const std::uint8_t* data,
                             std::size_t size) noexcept = 0;

protected:
    ~ChipBus() = default;
};

// A receiver that is only listened to.
class GpsPort {
public:
    virtual bool open(unsigned baud) noexcept = 0;
    virtual void close() noexcept = 0;
    virtual std::size_t read(char* out, std::size_t size) noexcept = 0;

protected:
    ~GpsPort() = default;
};

// The board's side of the receiver's switch, where there is one.
class GpsPower {
public:
    virtual bool gps_power(bool on) noexcept = 0;

protected:
    ~GpsPower() = default;
};

// The time and what the chip's slow counter said then. Both survive a restart,
// not a loss of power; what is found after one is noise, which `check` tells.
struct Kept {
    std::uint32_t check, source, utc, counter[2];
    std::uint32_t sum() const noexcept {
        return 0x4d544b31u ^ source ^ utc ^ counter[0] ^ counter[1];
    }
};
RTC_NOINIT_ATTR static Kept kept;

class IdfTime final : private clocks::Board {
public:
    // Null for what the device does not have.
    IdfTime(contacts::App& app, contacts::Store& store, ChipBus* chip, GpsPort* gps) noexcept
        : store_(store), chip_(chip), gps_(gps) {
        app.attach_clock(&clock_);
        if (gps) keeper_.attach_finder(&app.finder());
    }
    IdfTime(const IdfTime&) = delete;
    IdfTime& operator=(const IdfTime&) = delete;
    // Once the storage is open and the chip's bus is up.
    void begin() noexcept { keeper_.start(now()); }
    void step() noexcept { keeper_.step(now()); }
    const clocks::Clock& clock() const noexcept { return clock_; }
    // For the device check (v0.1.254).
    clocks::Keeper::Gps gps() const noexcept {
        return gps_ ? keeper_.gps() : clocks::Keeper::Gps::absent;
    }
    bool chip() const noexcept { return keeper_.chip(); }
    bool take_check() noexcept { return keeper_.take_check(); }

private:
    static constexpr const char* key = "clock";

    static std::uint64_t now() noexcept {
        return static_cast<std::uint64_t>(esp_timer_get_time()) / 1000;
    }
    bool chip_read(clocks::pcf85063::Registers& out) noexcept override {
        return chip_ && chip_->clock_read(clocks::pcf85063::control, out.data(), out.size());
    }
    bool chip_write(std::uint8_t first, const std::uint8_t* data,
                    std::size_t size) noexcept override {
        return chip_ && chip_->clock_write(first, data, size);
    }
    clocks::pcf85063::Reading remembered() noexcept override {
        if (kept.check != kept.sum() || kept.source > static_cast<unsigned>(clocks::last_source))
            return {};
        const auto then = std::uint64_t{kept.counter[1]} << 32 | kept.counter[0];
        const auto counted = esp_rtc_get_time_us();
        const auto utc =
            kept.utc + (counted > then ? static_cast<std::int64_t>((counted - then) / 1000000) : 0);
        if (counted < then || !clocks::plausible(utc)) return {};
        return {static_cast<clocks::Source>(kept.source), static_cast<std::uint32_t>(utc)};
    }
    void remember(clocks::Source source, std::uint32_t utc) noexcept override {
        const auto counted = esp_rtc_get_time_us();
        kept.source = static_cast<std::uint32_t>(source);
        kept.utc = utc;
        kept.counter[0] = static_cast<std::uint32_t>(counted);
        kept.counter[1] = static_cast<std::uint32_t>(counted >> 32);
        kept.check = kept.sum();
    }
    std::size_t computer(char* out, std::size_t size) noexcept override {
        return usb_serial_jtag_ll_read_rxfifo(reinterpret_cast<std::uint8_t*>(out),
                                              static_cast<std::uint32_t>(size));
    }
    bool gps_open(unsigned baud) noexcept override { return gps_ && gps_->open(baud); }
    void gps_close() noexcept override { gps_->close(); }
    // A clock chip keeps the time well enough without the receiver's power.
    bool gps_for_time() noexcept override { return !chip_; }
    std::size_t gps(char* out, std::size_t size) noexcept override { return gps_->read(out, size); }
    bool load_look(std::uint8_t* out, std::size_t size) noexcept override {
        auto n = size;
        return store_.load_blob(key, out, n) && n == size;
    }
    bool save_look(const std::uint8_t* data, std::size_t size) noexcept override {
        return store_.save_blob(key, data, size);
    }
    void say(const char* line) noexcept override { ESP_LOGI("meshable", "%s", line); }

    contacts::Store& store_;
    ChipBus* chip_;
    GpsPort* gps_;
    clocks::Clock clock_;
    clocks::Keeper keeper_{clock_, *this};
};

}  // namespace meshable::native_clock
