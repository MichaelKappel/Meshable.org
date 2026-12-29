#pragma once
// A new version has to prove itself (v0.1.257). The device holds two programs:
// the installer writes the new one beside the one that runs, and the next start
// tries it. Once its screen is lit and it has run on for a while it is kept. It
// has a few starts for that, because the first one may end for another reason:
// the computer resets the device over USB, the user presses RST or turns it
// off. After those, or if it does not even get as far as counting them, the
// next start is the old version again.
//
// Before this, an update overwrote the only program: a pulled cable or a version
// that could not start left a device that needed the installer to be used again.
// The chip side of this is native-idf/main/idf_update.hpp.
#include "meshable/base/text.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace meshable {

class Trial {
public:
    enum class Start : std::uint8_t {
        usual,
        on_trial,  // a new version, not kept yet
        fell_back  // the new version in the other place did not make it
    };
    enum class Todo : std::uint8_t { nothing, keep, forget };

    // The LoRa radio starts just after the screen lights up; together they are
    // the highest load, and the moment most faults showed up in.
    static constexpr std::uint64_t well_ms = 15000;
    static constexpr unsigned starts = 3;

    // `other`: how the program in the other place calls itself, for example
    // "0.1.257-pager"; null or anything else when it cannot be read. `number`:
    // which start of the new version this is.
    void begin(Start start, const char* running, const char* other, unsigned number = 1) noexcept {
        start_ = start;
        number_ = number;
        lit_ = settled_ = false;
        copy(running, running_);
        copy(other, other_);
    }
    Start start() const noexcept { return start_; }
    bool settled() const noexcept { return start_ == Start::usual || settled_; }

    // Every loop. Not `nothing` exactly once: what to tell the bootloader.
    Todo step(bool visible, std::uint64_t now) noexcept {
        if (settled()) return Todo::nothing;
        if (!lit_) {
            if (!visible) return Todo::nothing;
            lit_ = true;
            since_ = now;
        }
        if (now - since_ < well_ms) return Todo::nothing;
        settled_ = true;
        return start_ == Start::on_trial ? Todo::keep : Todo::forget;
    }

    // For the first screen; false when there is nothing to tell.
    bool note(char* out, std::size_t size) const noexcept {
        switch (start_) {
            case Start::on_trial:
                std::snprintf(out, size, "Updated to %s. Leave it on for a moment.", running_);
                return true;
            case Start::fell_back:
                fell_back(out, size);
                return true;
            case Start::usual:
                break;
        }
        return false;
    }
    // For the boot log and the device check, which has room for 47 characters.
    void describe(char* out, std::size_t size) const noexcept {
        switch (start_) {
            case Start::on_trial:
                if (settled_)
                    std::snprintf(out, size, "%s runs well and is kept", running_);
                else
                    std::snprintf(out, size, "%s on trial, start %u of %u", running_, number_,
                                  starts);
                return;
            case Start::fell_back:
                fell_back(out, size);
                return;
            case Start::usual:
                break;
        }
        std::snprintf(out, size, "%s", running_);
    }

private:
    static constexpr std::size_t version_size = 16;
    void fell_back(char* out, std::size_t size) const noexcept {
        if (other_[0])
            std::snprintf(out, size, "%s did not run well. Back on %s.", other_, running_);
        else
            std::snprintf(out, size, "The update did not start. Back on %s.", running_);
    }
    // Digits and dots up to the board's name; empty when it is no version.
    static void copy(const char* from, char (&to)[version_size]) noexcept {
        std::size_t n = 0;
        while (from && n + 1 < version_size && (base::is_digit(from[n]) || (n && from[n] == '.'))) {
            to[n] = from[n];
            ++n;
        }
        if (!n || (from[n] && from[n] != '-')) n = 0;
        to[n] = 0;
    }

    Start start_{Start::usual};
    unsigned number_{1};
    bool lit_{}, settled_{};
    std::uint64_t since_{};
    char running_[version_size]{}, other_[version_size]{};
};

}  // namespace meshable
