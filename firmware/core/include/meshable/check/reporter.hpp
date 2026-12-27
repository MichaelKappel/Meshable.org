#pragma once
// When the report goes to the boot log (v0.1.254): whole once the device has
// had a minute, or sooner when the installer page asks for it; whole again when
// asked again or when the user has gone through the check; and one line when a
// part's result changes. One line per loop, so that nothing is held up.
#include "report.hpp"

namespace meshable::checks {

class Reporter {
public:
    // The touch panel is looked for during 20 s, the radio starts within 10.
    static constexpr std::uint64_t ready_ms = 22000, first_ms = 60000;

    // "T-LoRa Pager"; both must outlive this object.
    Reporter(const char* device, const char* version) noexcept
        : device_(device), version_(version) {}
    void ask() noexcept { asked_ = true; }
    bool printing() const noexcept { return next_ != idle; }

    // Every loop. True: `out` holds a line for the log.
    bool step(std::uint64_t now, const Report& report, char* out, std::size_t size) noexcept {
        if (next_ == idle && now >= (asked_ ? ready_ms : first_ms) && (asked_ || !told_)) {
            asked_ = false;
            next_ = 0;
            (void)std::snprintf(out, size, "Check: Meshable %s on a %s, running for %lu s",
                                version_, device_, static_cast<unsigned long>(now / 1000));
            return true;
        }
        if (next_ == idle) return told_ && changed(report, out, size);
        while (next_ < part_count) {
            const auto part = static_cast<Part>(next_++);
            if (!report.has(part)) continue;
            said_[next_ - 1] = report.result(part);
            report.line(part, out, size);
            return true;
        }
        next_ = idle;
        told_ = true;
        (void)std::snprintf(out, size, "Check: end, %u work, %u to look at, %u fail, %u not tried",
                            n(report, Result::works), n(report, Result::look),
                            n(report, Result::fails), n(report, Result::untried));
        return true;
    }

private:
    static constexpr std::size_t idle = static_cast<std::size_t>(-1);
    static unsigned n(const Report& report, Result r) noexcept {
        return static_cast<unsigned>(report.count(r));
    }
    bool changed(const Report& report, char* out, std::size_t size) noexcept {
        for (std::size_t i = 0; i < part_count; ++i) {
            const auto part = static_cast<Part>(i);
            if (report.result(part) == said_[i]) continue;
            said_[i] = report.result(part);
            report.line(part, out, size);
            return true;
        }
        return false;
    }

    const char *device_, *version_;
    std::array<Result, part_count> said_{};
    std::size_t next_{idle};
    bool asked_{}, told_{};
};

}  // namespace meshable::checks
