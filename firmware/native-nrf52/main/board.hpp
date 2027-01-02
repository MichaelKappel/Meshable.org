#pragma once
// The T1000-E's parts around the chip (v0.1.264): GPS receiver, movement sensor,
// battery, sounds and light. The order of the receiver's pins is the one of
// MeshCore's and Meshtastic's board files.
#include "FreeRTOS.h"
#include "chip.hpp"
#include "meshable/clock/nmea.hpp"
#include "meshable/tracker/tracker.hpp"
#include "pins.hpp"
#include "task.h"
#include <cstdlib>

namespace meshable::board {
namespace pin = t1000e;

class Gps {
public:
    void on(bool wanted) noexcept {
        if (wanted == on_) return;
        on_ = wanted;
        if (!wanted) {
            // It keeps where the satellites are, on its own small supply.
            chip::line_write("$PAIR650,0*25\r\n");
            vTaskDelay(20);
            chip::line_end();
            chip::set(pin::gps_sleep, false);
            chip::set(pin::gps_power, false);
            return;
        }
        lines_ = {};
        chip::pin_out(pin::gps_clock_power, true);
        chip::pin_out(pin::gps_power, true);
        chip::pin_out(pin::gps_sleep, true);
        chip::pin_in(pin::gps_reset_out, 1);
        chip::pin_out(pin::gps_reset, true);
        vTaskDelay(10);
        chip::set(pin::gps_reset, false);
        chip::pin_out(pin::gps_wake, true);
        vTaskDelay(5);
        chip::set(pin::gps_wake, false);
        chip::line_begin(pin::gps_rx, pin::gps_tx, 115200);
    }
    void service(tracker::Tracker& tracker, std::uint64_t now) noexcept {
        for (int c; on_ && (c = chip::line_read()) >= 0;)
            if (const auto utc = lines_.feed(static_cast<char>(c)))
                if (const auto fix = lines_.take_fix()) tracker.fix(*fix, *utc, now);
    }
    bool is_on() const noexcept { return on_; }
    std::uint32_t lines() const noexcept { return lines_.lines(); }

private:
    clocks::GpsLines lines_{};
    bool on_{};
};

// A QMA6100P. Five times a second is enough to know whether somebody walks.
class Motion {
public:
    bool begin() noexcept {
        chip::pin_out(pin::motion_power, true);
        vTaskDelay(20);
        std::uint8_t id = 0;
        if (!chip::bus_read(address, 0x00, &id, 1) || id != 0x90) return false;
        struct Order {
            std::uint8_t reg, value, wait;
        };
        constexpr Order orders[] = {{0x36, 0xb6, 5}, {0x36, 0x00, 100}, {0x11, 0x80, 0},
                                    {0x11, 0x84, 0}, {0x4a, 0x20, 0},   {0x56, 0x01, 0},
                                    {0x5f, 0x80, 1}, {0x5f, 0x00, 10},  {0x0f, 0x01, 0}};
        for (const auto& o : orders) {
            if (!chip::bus_write(address, o.reg, o.value)) return false;
            if (o.wait) vTaskDelay(o.wait + 1u);
        }
        there_ = true;
        return true;
    }
    bool felt(std::uint64_t now) noexcept {
        if (!there_ || now < next_) return false;
        next_ = now + 200;
        std::uint8_t b[6];
        if (!chip::bus_read(address, 0x01, b, sizeof b)) return false;
        int change = 0;
        for (int i = 0; i < 3; ++i) {
            // 14 bits, 4096 to the pull of the earth.
            const int v = static_cast<std::int16_t>(b[i * 2] | b[i * 2 + 1] << 8) / 4;
            change += std::abs(v - was_[i]);
            was_[i] = v;
        }
        const bool first = first_;
        first_ = false;
        return !first && change > 4096 * 60 / 1000;
    }
    bool there() const noexcept { return there_; }

private:
    static constexpr unsigned address = 0x12;
    bool there_{}, first_{true};
    std::uint64_t next_{};
    int was_[3]{};
};

// A few tones each, one after the other while the loop goes on.
class Player {
public:
    void play(tracker::Sound s) noexcept {
        static constexpr Tone started[] = {{1800, 80}, {2400, 80}, {0, 0}},
                              pairing[] = {{2400, 80}, {1, 80}, {2400, 80}, {0, 0}},
                              paired[] = {{1800, 80}, {2400, 80}, {3000, 160}, {0, 0}},
                              fine[] = {{3000, 80}, {0, 0}},
                              searching[] = {{1800, 80}, {1, 80}, {1800, 80}, {0, 0}},
                              alone[] = {{1800, 80}, {1, 80},    {1800, 80},
                                         {1, 80},    {1800, 80}, {0, 0}},
                              call[] = {{2700, 250}, {1, 100}, {3200, 250}, {1, 100}, {0, 0}},
                              forgotten[] = {{3000, 120}, {2400, 120}, {1800, 400}, {0, 0}},
                              // Three short, three long, three short; it is heard far.
            help[] = {{2700, 90},  {1, 90}, {2700, 90},  {1, 90}, {2700, 90},  {1, 200},
                      {2700, 270}, {1, 90}, {2700, 270}, {1, 90}, {2700, 270}, {1, 200},
                      {2700, 90},  {1, 90}, {2700, 90},  {1, 90}, {2700, 90},  {0, 0}},
                              told[] = {{3000, 70}, {1, 70}, {3000, 70}, {0, 0}},
                              seen[] = {{1800, 120}, {2400, 120}, {3000, 120}, {1, 80},
                                        {2400, 120}, {3000, 300}, {0, 0}},
                              // Up and down, the loudest this buzzer can.
            alarm[] = {{2400, 120}, {2700, 120}, {3000, 120}, {3300, 120}, {2700, 120},
                       {3300, 120}, {2700, 120}, {3300, 240}, {1, 120},    {0, 0}},
                              quiet[] = {{3000, 80}, {1800, 160}, {0, 0}},
                              step[] = {{2700, 40}, {0, 0}},
                              off[] = {{2400, 80}, {1800, 160}, {0, 0}};
        static constexpr const Tone* all[] = {nullptr, started, pairing,   paired, fine, searching,
                                              alone,   call,    forgotten, help,   told, seen,
                                              alarm,   quiet,   step,      off};
        next_ = all[static_cast<std::size_t>(s)];
        until_ = 0;
    }
    void step() noexcept { play(static_cast<tracker::Sound>(14)); }
    void off() noexcept { play(static_cast<tracker::Sound>(15)); }
    bool playing() const noexcept { return next_ != nullptr; }
    void service(std::uint64_t now) noexcept {
        if (!next_ || now < until_) return;
        if (!next_->hz) {
            chip::tone(0);
            next_ = nullptr;
            return;
        }
        chip::tone(next_->hz > 1 ? next_->hz : 0);
        until_ = now + next_->ms;
        ++next_;
    }

private:
    struct Tone {
        std::uint16_t hz, ms;  // 1: a rest, 0: the end
    };
    const Tone* next_{};
    std::uint64_t until_{};
};

}  // namespace meshable::board
