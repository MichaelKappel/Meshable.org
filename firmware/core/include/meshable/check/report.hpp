#pragma once
// What works on this device and what does not (v0.1.254), one finding per
// part. Two people look at it: the device itself measures what it can, and the
// user says what only a person can tell ("do you hear it?"). No names, keys or
// messages are in here, so the report can be shown to anyone.
#include <array>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace meshable::checks {

enum class Part : std::uint8_t {
    radio,
    bluetooth,
    sound,
    vibration,
    light,
    keys,
    roller,
    touch,
    tags,
    card,
    storage,
    battery,
    clock,
    gps,
    memory,
    start
};
inline constexpr std::size_t part_count = 16;

// none: this device has no such part. off: there, but switched off or not in.
enum class Result : std::uint8_t { none, untried, off, works, look, fails };
inline constexpr std::size_t result_count = 6;

// One word each for the log; the installer page knows them too
// (backend/app/static/device-health.js).
inline constexpr const char* part_keys[part_count] = {
    "radio", "bluetooth", "sound",   "vibration", "light", "keys", "roller", "touch",
    "tags",  "card",      "storage", "battery",   "clock", "gps",  "memory", "start"};
inline constexpr const char* result_keys[result_count] = {"none",  "untried", "off",
                                                          "works", "look",    "fails"};

struct Finding {
    Result result{};
    std::array<char, 48> detail{};
};

class Report {
public:
    // What the device found out by itself.
#if defined(__GNUC__)
    __attribute__((format(printf, 4, 5)))
#endif
    void
    measured(Part part, Result result, const char* format, ...) noexcept {
        auto& f = measured_[index(part)];
        f.result = result;
        va_list args;
        va_start(args, format);
        (void)std::vsnprintf(f.detail.data(), f.detail.size(), format, args);
        va_end(args);
    }
    // What came out of trying it with the user. `untried` takes it back.
    void tried(Part part, Result result, const char* detail) noexcept {
        auto& f = tried_[index(part)];
        f.result = result;
        (void)std::snprintf(f.detail.data(), f.detail.size(), "%s", detail);
    }
    const Finding& measured(Part part) const noexcept { return measured_[index(part)]; }
    const Finding& tried(Part part) const noexcept { return tried_[index(part)]; }
    bool has(Part part) const noexcept { return measured(part).result != Result::none; }

    // Both together. What was tried counts for more than what was measured,
    // except that nothing works while the device itself says that it fails.
    Result result(Part part) const noexcept {
        const auto m = measured(part).result, t = tried(part).result;
        if (m == Result::none || m == Result::fails || t == Result::none || t == Result::untried)
            return m;
        if (m == Result::look && t == Result::works) return m;
        return t;
    }
    std::size_t count(Result r) const noexcept {
        std::size_t n = 0;
        for (std::size_t i = 0; i < part_count; ++i)
            n += result(static_cast<Part>(i)) == r;
        return n;
    }

    // "Check: sound works: heard; volume 60%"
    void line(Part part, char* out, std::size_t size) const noexcept {
        const auto &m = measured(part), &t = tried(part);
        const bool both = t.detail[0] && m.detail[0];
        (void)std::snprintf(out, size, "Check: %s %s%s%s%s%s", part_keys[index(part)],
                            result_keys[static_cast<std::size_t>(result(part))],
                            t.detail[0] || m.detail[0] ? ": " : "", t.detail.data(),
                            both ? "; " : "", m.detail.data());
    }

private:
    static constexpr std::size_t index(Part p) noexcept { return static_cast<std::size_t>(p); }
    std::array<Finding, part_count> measured_{}, tried_{};
};

}  // namespace meshable::checks
