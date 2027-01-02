#pragma once
// Streams of bytes to devices nearby (v0.1.258): over a Wi-Fi network of their
// own, or over Bluetooth. Whoever has a map listens; whoever wants one dials.
//
// Everything here is called by one task, the card's (native-idf/main has the
// two kinds: idf_wifi.hpp and idf_bluetooth.cpp).
#include <cstddef>
#include <cstdint>

namespace meshable::map {

class Lanes {
public:
#ifdef MESHABLE_ONE_LANE  // a tracker: Bluetooth only
    static constexpr unsigned most = 1;
#else
    // A browser opens several at once and leaves some of them quiet.
    static constexpr unsigned most = 4;
#endif

    // Before every round of work: lets waiting visitors in.
    virtual void attend() noexcept = 0;
    // Somebody is at the other end of this lane, or was: it stays theirs until
    // close(), and read() and write() tell that they are gone.
    virtual bool open(unsigned lane) noexcept = 0;
    // Bytes taken or brought. 0: not now. Negative: the other side is gone.
    virtual int read(unsigned lane, void* out, std::size_t n) noexcept = 0;
    virtual int write(unsigned lane, const void* data, std::size_t n) noexcept = 0;
    // What was written still goes out.
    virtual void close(unsigned lane) noexcept = 0;
    // Until something can go on, or this long.
    virtual void wait(unsigned ms) noexcept = 0;
    // Lane 0 to the other device. False: not possible now. open() then tells
    // when it is there.
    virtual bool dial() noexcept = 0;

protected:
    ~Lanes() = default;
};

// A break on the way from a website is waited out for this long, with pauses that grow.
// One that never said a word is waited for less.
inline constexpr std::uint64_t patient_ms = 10ull * 60 * 1000, unheard_ms = 90000;
constexpr std::uint64_t pause_after(unsigned tries) noexcept {
    return tries > 5 ? 30000 : 500ull << tries;
}

}  // namespace meshable::map
