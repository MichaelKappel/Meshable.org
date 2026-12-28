#pragma once
// Bytes from one task to another, one of which only puts and the other only
// takes (v0.1.258). The bytes may lie in the outer memory; the two positions
// are only read and written, never changed in one step, so any memory will do.
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace meshable::map {

class Ring {
public:
    // `size`: a power of two. Without memory there is never room.
    void use(std::uint8_t* memory, std::uint32_t size) noexcept {
        at_ = memory;
        size_ = memory ? size : 0;
        clear();
    }
    // Only while neither side is at work.
    void clear() noexcept {
        in_.store(0, std::memory_order_relaxed);
        out_.store(0, std::memory_order_release);
    }
    std::uint32_t held() const noexcept {
        return in_.load(std::memory_order_acquire) - out_.load(std::memory_order_acquire);
    }
    std::uint32_t room() const noexcept { return size_ - held(); }
    // As much as fits.
    std::size_t put(const void* data, std::size_t n) noexcept {
        const auto in = in_.load(std::memory_order_relaxed);
        const auto free = size_ - (in - out_.load(std::memory_order_acquire));
        n = n < free ? n : free;
        if (!n) return 0;
        const auto from = in & (size_ - 1);
        const std::size_t first = n < size_ - from ? n : size_ - from;
        std::memcpy(at_ + from, data, first);
        std::memcpy(at_, static_cast<const std::uint8_t*>(data) + first, n - first);
        in_.store(in + static_cast<std::uint32_t>(n), std::memory_order_release);
        return n;
    }
    std::size_t take(void* data, std::size_t n) noexcept {
        const auto out = out_.load(std::memory_order_relaxed);
        const auto held = in_.load(std::memory_order_acquire) - out;
        n = n < held ? n : held;
        if (!n) return 0;
        const auto from = out & (size_ - 1);
        const std::size_t first = n < size_ - from ? n : size_ - from;
        std::memcpy(data, at_ + from, first);
        std::memcpy(static_cast<std::uint8_t*>(data) + first, at_, n - first);
        out_.store(out + static_cast<std::uint32_t>(n), std::memory_order_release);
        return n;
    }

private:
    std::uint8_t* at_{};
    std::uint32_t size_{};
    std::atomic<std::uint32_t> in_{0}, out_{0};
};

}  // namespace meshable::map
