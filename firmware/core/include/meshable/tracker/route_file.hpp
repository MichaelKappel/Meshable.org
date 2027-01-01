#pragma once
// A route of the log as a GPX file (v0.1.264), made while it is read. Every place
// takes the same room, so any part of a file can be read without the ones before
// it: over Bluetooth, and by a computer that sees the tracker as a USB drive.
#include "../map/files.hpp"
#include "../place/way_file.hpp"
#include "log.hpp"

namespace meshable::tracker {

class RouteText {
public:
    static constexpr std::size_t head_max = 320, step_size = 17 + 87;

    RouteText() = default;
    RouteText(const PlaceLog& log, std::size_t first, std::size_t end, const char* name) noexcept
        : log_(&log), first_(first), end_(end), id_(log[first].when) {
        base::copy_text(name_, name);
        char head[head_max];
        head_size_ = head_text(head);
    }
    std::uint32_t bytes() const noexcept {
        return log_ ? static_cast<std::uint32_t>(head_size_ + (end_ - first_) * step_size +
                                                 std::strlen(places::gpx::tail))
                    : 0;
    }
    // False: there is not so much of it.
    bool read(std::uint32_t at, void* out, std::size_t n) const noexcept {
        if (!log_ || at + n > bytes()) return false;
        auto* to = static_cast<char*>(out);
        const auto steps = head_size_ + (end_ - first_) * step_size;
        char part[head_max];
        while (n) {
            std::size_t from = at, size = 0;
            if (at < head_size_) {
                size = head_text(part);
            } else if (at < steps) {
                const auto i = (at - head_size_) / step_size;
                from = (at - head_size_) % step_size;
                step_text(i, part);
                size = step_size;
            } else {
                from = at - steps;
                size = std::strlen(places::gpx::tail);
                std::memcpy(part, places::gpx::tail, size);
            }
            const auto take = size - from < n ? size - from : n;
            std::memcpy(to, part + from, take);
            to += take;
            at += static_cast<std::uint32_t>(take);
            n -= take;
        }
        return true;
    }

private:
    std::size_t head_text(char (&out)[head_max]) const noexcept {
        std::uint32_t word = 0;
        return places::gpx::head(name_, "stopped  ", true, id_, out, sizeof out, word);
    }
    static char* digits(char* to, std::uint32_t v, unsigned n) noexcept {
        for (unsigned i = n; i-- > 0; v /= 10)
            to[i] = static_cast<char>('0' + v % 10);
        return to + n;
    }
    static char* put(char* to, const char* text) noexcept {
        const auto n = std::strlen(text);
        std::memcpy(to, text, n);
        return to + n;
    }
    // "-089.4000000" or "+043.0700000": always twelve signs.
    static char* degrees(char* to, std::int32_t v) noexcept {
        *to++ = v < 0 ? '-' : '+';
        const auto a = static_cast<std::uint32_t>(v < 0 ? -static_cast<std::int64_t>(v) : v);
        to = digits(to, a / 10000000, 3);
        *to++ = '.';
        return digits(to, a % 10000000, 7);
    }
    void step_text(std::size_t i, char (&out)[head_max]) const noexcept {
        const auto s = (*log_)[first_ + i];
        const auto m = clocks::moment_of(s.when);
        char* t =
            put(out, i && (s.marks & PlaceLog::broken) ? "</trkseg><trkseg>" : "                 ");
        t = degrees(put(t, "<trkpt lat=\""), s.at.lat);
        t = degrees(put(t, "\" lon=\""), s.at.lon);
        t = digits(put(t, "\"><time>"), static_cast<std::uint32_t>(m.date.year), 4);
        t = digits(put(t, "-"), m.date.month, 2);
        t = digits(put(t, "-"), m.date.day, 2);
        t = digits(put(t, "T"), m.hour, 2);
        t = digits(put(t, ":"), m.minute, 2);
        t = digits(put(t, ":"), m.second, 2);
        (void)put(t, "Z</time></trkpt>\n");
    }
    const PlaceLog* log_{};
    std::size_t first_{}, end_{}, head_size_{};
    std::uint32_t id_{};
    char name_[places::Way::name_max + 1]{};
};

// One of them as what a device gives to another one.
class RouteFiles final : public map::Files {
public:
    explicit RouteFiles(const PlaceLog& log) noexcept : log_(log) {}
    // False: there is no such route.
    bool choose(std::uint32_t id, const char* name) noexcept {
        text_ = {};
        routes_of(log_, [&](const Route& r, std::size_t first, std::size_t end) noexcept {
            if (r.id == id) text_ = RouteText(log_, first, end, name);
            return r.id > id;
        });
        return bytes() != 0;
    }
    std::uint32_t bytes() const noexcept { return text_.bytes(); }

    bool entry(const char*, unsigned, char*, std::size_t, bool&) noexcept override { return false; }
    bool open(const char*) noexcept override { return bytes() != 0; }
    std::uint32_t size() noexcept override { return bytes(); }
    bool read(std::uint32_t at, void* out, std::size_t n) noexcept override {
        return text_.read(at, out, n);
    }
    void close() noexcept override {}

private:
    const PlaceLog& log_;
    RouteText text_{};
};

}  // namespace meshable::tracker
