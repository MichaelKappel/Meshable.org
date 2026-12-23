#pragma once
// NFC tag reader/writer boundary for join tags (NFC Forum Type 2: NTAG213,
// NTAG215, NTAG216). The board adapter powers the reader only while a read
// or write is in progress; the contacts app formats and parses the data.
#include <cstddef>
#include <cstdint>

namespace meshable::contacts {

class Nfc {
public:
    enum class Result : std::uint8_t {
        pending,     // still looking for a tag or working on it
        read,        // data area copied out (from page 4)
        written,     // data written and read back identically
        too_small,   // the tag cannot hold the data
        locked,      // the tag is read-only
        failed,      // the tag left the field or did not answer correctly
        unavailable  // no reader on this device, or it did not start
    };
    // Looks for one tag and reads its data area.
    virtual bool start_read() noexcept = 0;
    // Looks for one tag and writes `area` from page 4, then verifies it.
    virtual bool start_write(const std::uint8_t* area, std::size_t size) noexcept = 0;
    // Advances the operation. On `read`, copies up to `capacity` bytes of the
    // data area into `out` and sets `size`.
    virtual Result poll(std::uint8_t* out, std::size_t capacity, std::size_t& size) noexcept = 0;
    // Ends any operation and powers the reader down.
    virtual void stop() noexcept = 0;

protected:
    ~Nfc() = default;
};

}  // namespace meshable::contacts
