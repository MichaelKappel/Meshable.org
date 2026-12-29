#pragma once
// Bounded byte helpers shared by the contact card, message and storage codecs.
// Portable, allocation-free and hardware-independent.
#include "meshable/base/bytes.hpp"
#include "meshable/base/text.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace meshable::contacts {

// Fixed text field: printable ASCII, NUL-terminated, never longer than N.
template <std::size_t N>
struct Text {
    std::array<char, N + 1> chars{};

    static constexpr std::size_t capacity = N;
    std::string_view view() const noexcept { return {chars.data(), size()}; }
    std::size_t size() const noexcept { return std::strlen(chars.data()); }
    bool empty() const noexcept { return chars[0] == 0; }
    // Accepts only printable ASCII that fits; leaves the field unchanged otherwise.
    bool assign(std::string_view value) noexcept {
        if (value.size() > N) return false;
        for (const char c : value)
            if (c < 32 || c > 126) return false;
        std::array<char, N + 1> next{};  // `value` may be a part of this very text
        value.copy(next.data(), value.size());
        chars = next;
        return true;
    }
    bool operator==(const Text& other) const noexcept { return view() == other.view(); }
    bool operator!=(const Text& other) const noexcept { return !(*this == other); }
};

using base::crc32;
using base::fit;

inline bool printable(const std::uint8_t* data, std::size_t size) noexcept {
    for (std::size_t i = 0; i < size; ++i)
        if (data[i] < 32 || data[i] > 126) return false;
    return true;
}

// Little-endian cursor over a caller buffer. Every write is bounds-checked;
// once a write fails the writer stays failed, so callers check ok() once.
class Writer {
public:
    Writer(std::uint8_t* out, std::size_t capacity) noexcept : out_(out), capacity_(capacity) {}
    void u8(std::uint8_t v) noexcept { bytes(&v, 1); }
    void u16(std::uint16_t v) noexcept { number(v); }
    void u32(std::uint32_t v) noexcept { number(v); }
    void u64(std::uint64_t v) noexcept { number(v); }
    void bytes(const void* data, std::size_t size) noexcept {
        if (!ok_ || size > capacity_ - used_) {
            ok_ = false;
            return;
        }
        if (size) std::memcpy(out_ + used_, data, size);
        used_ += size;
    }
    bool ok() const noexcept { return ok_; }
    std::size_t size() const noexcept { return ok_ ? used_ : 0; }
    std::uint8_t* at(std::size_t offset) noexcept { return out_ + offset; }

private:
    template <class T>
    void number(T v) noexcept {
        std::uint8_t b[sizeof(T)];
        base::put_little(b, v);
        bytes(b, sizeof b);
    }
    std::uint8_t* out_;
    std::size_t capacity_, used_{};
    bool ok_{true};
};

class Reader {
public:
    Reader(const std::uint8_t* data, std::size_t size) noexcept : data_(data), size_(size) {}
    bool u8(std::uint8_t& v) noexcept { return bytes(&v, 1); }
    bool u16(std::uint16_t& v) noexcept { return number(v); }
    bool u32(std::uint32_t& v) noexcept { return number(v); }
    bool u64(std::uint64_t& v) noexcept { return number(v); }
    bool bytes(void* out, std::size_t size) noexcept {
        if (size > size_ - used_) return false;
        if (size) std::memcpy(out, data_ + used_, size);
        used_ += size;
        return true;
    }
    // A view into the buffer; valid only while the caller's buffer lives.
    const std::uint8_t* take(std::size_t size) noexcept {
        if (size > size_ - used_) return nullptr;
        const auto* p = data_ + used_;
        used_ += size;
        return p;
    }
    std::size_t remaining() const noexcept { return size_ - used_; }

private:
    template <class T>
    bool number(T& v) noexcept {
        const auto* p = take(sizeof(T));
        if (p) v = base::little<T>(p);
        return p != nullptr;
    }
    const std::uint8_t* data_;
    std::size_t size_, used_{};
};

}  // namespace meshable::contacts
