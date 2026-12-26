#pragma once
// When a LoRa radio that failed may be started again (v0.1.250).
//
// Until v0.1.249 a chip that stopped answering was switched off and on again
// in every pass of the main loop, dozens of times a second, each with a pause
// for the screen and a peak for the battery; and one that failed to start
// once stayed off until the user turned LoRa off and on.
#include <cstdint>

namespace meshable::contacts {

class RadioStarts {
public:
    static constexpr std::uint64_t well_ms = 120'000;  // ran this long: earlier faults forgotten
    static constexpr unsigned start_tries = 4;         // then only when asked again

    bool may(std::uint64_t now) const noexcept { return !given_up_ && now >= next_; }
    // Shown as an error: it does not start, or keeps stopping.
    bool failed() const noexcept { return failed_; }
    bool given_up() const noexcept { return given_up_; }
    // How often since the device started: for the boot log.
    unsigned troubles() const noexcept { return troubles_; }

    void started(bool ok, std::uint64_t now) noexcept {
        if (ok) {
            since_ = now;
            failed_ = false;
            refused_ = 0;
            return;
        }
        // A module this device cannot drive never starts; asking it costs a
        // moment, so after a few tries it is left alone.
        failed_ = true;
        ++troubles_;
        ++refused_;
        given_up_ = refused_ >= start_tries;
        next_ = now + (refused_ == 1 ? 30'000 : refused_ == 2 ? 120'000 : 600'000);
    }
    // It ran and stopped by itself.
    void stopped(std::uint64_t now) noexcept {
        if (now - since_ >= well_ms) faults_ = 0;
        ++faults_;
        ++troubles_;
        failed_ = faults_ >= 3;
        next_ = now + (faults_ == 1   ? 1'000
                       : faults_ == 2 ? 5'000
                       : faults_ == 3 ? 30'000
                                      : 120'000);
    }
    // New settings, or the user turned LoRa off and on: start afresh.
    void forgive() noexcept {
        const auto troubles = troubles_;
        *this = RadioStarts{};
        troubles_ = troubles;
    }

private:
    std::uint64_t next_{}, since_{};
    unsigned faults_{}, refused_{}, troubles_{};
    bool failed_{}, given_up_{};
};

}  // namespace meshable::contacts
