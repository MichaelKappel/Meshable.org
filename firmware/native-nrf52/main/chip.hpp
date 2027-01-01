#pragma once
// The nRF52840's own parts that the tracker uses, on their registers (nRF52840
// Product Specification 1.7).
#include "meshable/tracker/log.hpp"
#include <cstdint>

namespace meshable::chip {

// Flash between two addresses, as pages. The program waits while it writes; a
// page is erased in steps of a few milliseconds, so that Bluetooth goes on.
class Flash final : public tracker::Pages {
public:
    constexpr Flash(std::uint32_t from, std::size_t pages) noexcept : from_(from), pages_(pages) {}
    const std::uint8_t* data() const noexcept override {
        return reinterpret_cast<const std::uint8_t*>(from_);
    }
    std::size_t count() const noexcept override { return pages_; }
    bool erase(std::size_t index) noexcept override;
    bool write(std::size_t at, const void* data, std::size_t n) noexcept override;

private:
    std::uint32_t from_;
    std::size_t pages_;
};

void begin();                            // clocks, ticks, vectors: before anything else
std::uint64_t now_ms();                  // since the start
void restart();                          // at once
[[noreturn]] void open_drive();          // into the bootloader, which shows its USB drive
void feed();                             // the watchdog: eight seconds without it restart
void watch();                            // from now on
const char* start_reason();              // why it started, in words
bool gave_up();                          // because the program before failed
bool started_by_cable();                 // power came, but not from the button
[[noreturn]] void sleep_until(int pin);  // off, until that pin is high or a cable comes
unsigned bad_starts();                   // starts in a row that did not run well
void ran_well();                         // this one did

void pin_out(int pin, bool high);
void pin_in(int pin, int pull = 0);  // 1: up, -1: down
bool pin(int pin);
void set(int pin, bool high);

// Measured in some milliseconds; 0: no answer.
struct Supply {
    int battery_mv{}, warmth_mv{};
};
Supply supply();
bool usb_power();        // a cable is in, by the chip's own detector
void tone(unsigned hz);  // 0: silence
bool bus_write(unsigned address, std::uint8_t reg, std::uint8_t value);
bool bus_read(unsigned address, std::uint8_t reg, std::uint8_t* out, std::size_t n);

// The serial line of the GPS receiver.
void line_begin(int rx, int tx, unsigned baud);
void line_end();
int line_read();  // -1: nothing there
void line_write(const char* text);

}  // namespace meshable::chip
