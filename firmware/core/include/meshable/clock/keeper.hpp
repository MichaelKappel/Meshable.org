#pragma once
// Brings the time in and keeps it (v0.1.253): from the clock chip and what
// survived a restart, from a computer on USB, from a GPS receiver; and back
// into the chip and the device's settings. The board gives the wires, this
// has the policy, so that a simulated board can test it. It also listens to
// the receiver for whoever wants to know the place (v0.1.255, place/finder.hpp).
#include "../place/finder.hpp"
#include "nmea.hpp"
#include "pcf85063.hpp"
#include "usb_line.hpp"
#include "words.hpp"

namespace meshable::clocks {

// Everything here may be missing; the defaults say so.
class Board {
public:
    // All registers of the clock chip from the first on; false: no answer.
    virtual bool chip_read(pcf85063::Registers& out) noexcept {
        (void)out;
        return false;
    }
    virtual bool chip_write(std::uint8_t first, const std::uint8_t* data,
                            std::size_t size) noexcept {
        (void)first;
        (void)data;
        (void)size;
        return false;
    }
    // Memory that survives a restart but not a loss of power, with a counter
    // that runs on in between. It is not exact for long, so it is set often.
    virtual pcf85063::Reading remembered() noexcept { return {}; }
    virtual void remember(Source source, std::uint32_t utc) noexcept {
        (void)source;
        (void)utc;
    }
    // Characters a computer sent over USB; how many.
    virtual std::size_t computer(char* out, std::size_t size) noexcept {
        (void)out;
        (void)size;
        return 0;
    }
    // A GPS receiver that only has to be listened to. False: none here.
    virtual bool gps_open(unsigned baud) noexcept {
        (void)baud;
        return false;
    }
    // Whether the time is worth switching it on for; a device with a clock
    // chip of its own only does it to find a place.
    virtual bool gps_for_time() noexcept { return true; }
    virtual void gps_close() noexcept {}
    virtual std::size_t gps(char* out, std::size_t size) noexcept {
        (void)out;
        (void)size;
        return 0;
    }
    // How the user wants to see the time, look_size bytes.
    virtual bool load_look(std::uint8_t* out, std::size_t size) noexcept {
        (void)out;
        (void)size;
        return false;
    }
    virtual bool save_look(const std::uint8_t* data, std::size_t size) noexcept {
        (void)data;
        (void)size;
        return false;
    }
    virtual void say(const char* line) noexcept { (void)line; }

protected:
    ~Board() = default;
};

// "MTZ" 1 | minutes i16 LE | summer | flags.
inline constexpr std::size_t look_size = 8;
using LookRecord = std::array<std::uint8_t, look_size>;
inline LookRecord encode(const Look& l) noexcept {
    const auto minutes = static_cast<std::uint16_t>(l.zone.minutes);
    return {'M',
            'T',
            'Z',
            1,
            static_cast<std::uint8_t>(minutes & 255u),
            static_cast<std::uint8_t>(minutes >> 8),
            static_cast<std::uint8_t>(l.zone.summer),
            static_cast<std::uint8_t>((l.zone_known ? 1 : 0) | (l.zone_picked ? 2 : 0) |
                                      (l.hours24 ? 4 : 0) | static_cast<int>(l.units) << 3)};
}
inline std::optional<Look> decode(const LookRecord& r) noexcept {
    if (r[0] != 'M' || r[1] != 'T' || r[2] != 'Z' || r[3] != 1 || r[7] > 7 + 16) return {};
    Look l{};
    l.zone.minutes = static_cast<std::int16_t>(static_cast<std::uint16_t>(r[4] | r[5] << 8));
    l.zone.summer = static_cast<Summer>(r[6]);
    l.zone_known = r[7] & 1;
    l.zone_picked = r[7] & 2;
    l.hours24 = r[7] & 4;
    l.units = static_cast<Units>(r[7] >> 3);  // v0.1.255; older versions know no such record
    if (!l.zone.valid()) return {};
    return l;
}

class Keeper {
public:
    static constexpr unsigned bauds[] = {38400, 9600, 115200};
    static constexpr std::uint64_t baud_ms = 3000, gps_again_ms = 6ull * 3600 * 1000,
                                   retry_ms = 10000, remember_ms = 60000;
    static constexpr unsigned gps_rounds = 3, retries = 3;

    Keeper(Clock& clock, Board& board) noexcept : clock_(clock), board_(board) {}
    // Who wants to know the place; null: nobody on this device.
    void attach_finder(places::Finder* finder) noexcept { finder_ = finder; }

    // Once, before the first screen.
    void start(std::uint64_t now) noexcept {
        LookRecord record{};
        if (board_.load_look(record.data(), record.size()))
            if (const auto look = decode(record)) clock_.restore(*look);
        look_ = clock_.look_epoch();
        pcf85063::Registers registers{};
        chip_ = board_.chip_read(registers);
        const auto chip = chip_ ? pcf85063::decode(registers) : pcf85063::Reading{};
        const auto kept = chip.utc ? chip : board_.remembered();
        const bool set = clock_.set(kept.source, kept.utc, now);
        time_ = clock_.epoch();  // nothing to write back
        if (set)
            tell(now, chip.utc ? "Clock chip" : "Clock kept");
        else
            board_.say(chip_ ? "Clock: not set (the clock chip is there)" : "Clock: not set");
        gps_next_ = now;
    }

    // Every loop.
    void step(std::uint64_t now) noexcept {
        listen_to_computer(now);
        listen_to_satellites(now);
        if (clock_.epoch() != time_ && now >= time_next_) keep_time(now);
        if (clock_.known() && now >= remember_next_) {
            board_.remember(clock_.source(), clock_.at(now));
            remember_next_ = now + remember_ms;
        }
        if (clock_.look_epoch() != look_ && now >= look_next_) keep_look(now);
    }
    // What there is, for the device check. A receiver that never spoke at any
    // speed is `silent`; `absent` is a device without one; `idle` is one that
    // nobody needed yet.
    enum class Gps : std::uint8_t { absent, idle, looking, found, silent };
    Gps gps() const noexcept {
        return gps_found_       ? Gps::found
               : gps_open_      ? Gps::looking
               : !gps_off_      ? (gps_open_once_ ? Gps::looking : Gps::idle)
               : gps_open_once_ ? Gps::silent
                                : Gps::absent;
    }
    bool chip() const noexcept { return chip_; }
    // The computer on USB asked for the report; says so once.
    bool take_check() noexcept { return usb_.take_check(); }

private:
    void listen_to_computer(std::uint64_t now) noexcept {
        char in[64];
        const auto n = board_.computer(in, sizeof in);
        for (std::size_t i = 0; i < n && i < sizeof in; ++i) {
            const auto told = usb_.feed(in[i]);
            if (!told) continue;
            (void)clock_.set(Source::computer, told->utc, now);  // unless GPS spoke before
            auto look = clock_.look();
            if (!look.zone_known) look.hours24 = told->hours24;
            if (!look.zone_picked) {
                look.zone = told->zone;
                look.zone_known = true;
            }
            clock_.change(look);
            tell(now, "Clock");
        }
    }
    void listen_to_satellites(std::uint64_t now) noexcept {
        const bool place = finder_ && finder_->wanted(now);
        // Somebody asks anew: a receiver that said nothing gets another try.
        if (place && !place_before_ && gps_off_ && gps_open_once_) {
            gps_off_ = false;
            gps_round_ = 0;
        }
        place_before_ = place;
        const bool time = board_.gps_for_time() && now >= gps_next_;
        if (gps_off_ || (!place && !time)) {
            close_gps();
            if (place) finder_->no_receiver(!gps_open_once_);
            return;
        }
        if (!gps_open_) {
            if (!board_.gps_open(bauds[baud_])) {
                gps_off_ = true;
                return;
            }
            gps_ = {};
            gps_open_ = gps_open_once_ = true;
            gps_since_ = now;
        }
        char in[128];
        const auto n = board_.gps(in, sizeof in);
        for (std::size_t i = 0; i < n && i < sizeof in; ++i) {
            const auto utc = gps_.feed(in[i]);
            if (const auto fix = gps_.take_fix(); fix && place) finder_->take(*fix, now);
            if (!utc || now < gps_next_ || !clock_.set(Source::satellites, *utc, now)) continue;
            tell(now, "Clock");
            gps_next_ = now + gps_again_ms;
            if (place) continue;  // it goes on listening for that
            close_gps();
            return;
        }
        if (gps_.lines()) {
            if (!gps_found_) board_.say("GPS receiver found, waiting for the time");
            gps_found_ = true;
            if (place) finder_->sky(gps_.in_view());
        } else if (now - gps_since_ >= baud_ms) {
            // Another speed; after a few rounds there is no receiver.
            close_gps();
            baud_ = (baud_ + 1) % (sizeof bauds / sizeof bauds[0]);
            if (baud_ == 0 && ++gps_round_ >= gps_rounds) gps_off_ = true;
        }
    }
    void close_gps() noexcept {
        if (!gps_open_) return;
        board_.gps_close();
        gps_open_ = false;
        gps_ = {};  // and no place stays behind in it
    }
    void keep_time(std::uint64_t now) noexcept {
        const auto utc = clock_.at(now);
        remember_next_ = now;
        if (chip_ && utc && !write_chip(utc)) {
            if (++time_tries_ < retries) {
                time_next_ = now + retry_ms;
                return;
            }
            board_.say("Clock chip: could not be set");
        }
        time_tries_ = 0;
        time_ = clock_.epoch();
    }
    bool write_chip(std::uint32_t utc) noexcept {
        const auto r = pcf85063::encode(clock_.source(), utc);
        return board_.chip_write(pcf85063::control, r.data(), r.size()) &&
               board_.chip_write(pcf85063::control, &pcf85063::running, 1);
    }
    void keep_look(std::uint64_t now) noexcept {
        const auto record = encode(clock_.look());
        if (!board_.save_look(record.data(), record.size()) && ++look_tries_ < retries) {
            look_next_ = now + retry_ms;
            return;
        }
        look_tries_ = 0;
        look_ = clock_.look_epoch();
    }
    // "Clock: Sat 26 Dec 2026, 19:35:12, from your computer", for the boot log
    // and for the installer page, which waits for it.
    void tell(std::uint64_t now, const char* what) noexcept {
        const auto utc = clock_.at(now);
        const auto m = clock_.here(now).value_or(moment_of(utc));
        char date[20], line[96];
        date_words(m.date, true, date, sizeof date);
        (void)std::snprintf(line, sizeof line, "%s: %s %d, %02u:%02u:%02u%s, %s", what, date,
                            static_cast<int>(m.date.year), m.hour, m.minute, m.second,
                            clock_.look().zone_known ? "" : " UTC", source_words(clock_.source()));
        board_.say(line);
    }

    Clock& clock_;
    Board& board_;
    UsbLine usb_;
    GpsLines gps_;
    places::Finder* finder_{};
    bool place_before_{}, chip_{}, gps_open_{}, gps_open_once_{}, gps_off_{}, gps_found_{};
    std::size_t baud_{};
    unsigned gps_round_{}, time_tries_{}, look_tries_{};
    std::uint64_t gps_next_{}, gps_since_{}, time_next_{}, look_next_{}, remember_next_{};
    std::uint32_t time_{}, look_{};
};

}  // namespace meshable::clocks
