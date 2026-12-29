#pragma once
// A short line of things that wait, the oldest first (v0.1.262). Fixed size, no
// allocation; the things move up, so the first one is always at the front.
#include "meshable/reset.hpp"
#include <array>
#include <cstddef>
#include <optional>

namespace meshable::base {

template <class T, std::size_t N>
class Queue {
public:
    static constexpr std::size_t capacity = N;
    std::size_t size() const noexcept { return size_; }
    bool empty() const noexcept { return !size_; }
    bool full() const noexcept { return size_ == N; }
    T& operator[](std::size_t i) noexcept { return at_[i]; }
    const T& operator[](std::size_t i) const noexcept { return at_[i]; }
    T* begin() noexcept { return at_.data(); }
    T* end() noexcept { return at_.data() + size_; }
    const T* begin() const noexcept { return at_.data(); }
    const T* end() const noexcept { return at_.data() + size_; }

    // False when there is no room.
    bool add(const T& t) noexcept {
        if (full()) return false;
        at_[size_++] = t;
        return true;
    }
    // A new one, to be filled in where it stands; only while there is room.
    T& add() noexcept {
        reset(at_[size_]);
        return at_[size_++];
    }
    T& add_first() noexcept {
        for (std::size_t i = size_++; i > 0; --i)
            at_[i] = at_[i - 1];
        reset(at_[0]);
        return at_[0];
    }
    // Makes room by letting the oldest go.
    void push(const T& t) noexcept {
        if (full()) remove(0);
        (void)add(t);
    }
    void remove(std::size_t i) noexcept {
        if (i >= size_) return;
        for (++i; i < size_; ++i)
            at_[i - 1] = at_[i];
        --size_;
    }
    std::optional<T> take() noexcept {
        if (empty()) return {};
        const std::optional<T> first{at_[0]};
        remove(0);
        return first;
    }
    bool take(T& out) noexcept {
        if (empty()) return false;
        out = at_[0];
        remove(0);
        return true;
    }
    void clear() noexcept { size_ = 0; }
    // Nothing of what was in it stays in memory.
    void wipe() noexcept {
        for (auto& t : at_)
            reset(t);
        size_ = 0;
    }

private:
    std::array<T, N> at_{};
    std::size_t size_{};
};

}  // namespace meshable::base
