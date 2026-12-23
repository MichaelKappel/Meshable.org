#pragma once
// The last N items seen, in a ring (v0.1.238). Both radio nodes use it to drop
// packets they already handled, and MeshCore to show a retried message once.
// Starts filled with T{}, as the rings it replaces did.
#include <array>
#include <cstddef>

namespace meshable::mesh {

template <class T, std::size_t N>
class Recent {
    static_assert(N > 0, "a ring needs room");

public:
    bool contains(const T& item) const noexcept {
        for (const auto& s : items_)
            if (s == item) return true;
        return false;
    }
    // True when `item` is among the last N; otherwise remembers it, dropping
    // the oldest.
    bool seen_or_remember(const T& item) noexcept {
        if (contains(item)) return true;
        items_[next_] = item;
        next_ = (next_ + 1) % N;
        return false;
    }
    void clear() noexcept { *this = Recent{}; }

private:
    std::array<T, N> items_{};
    std::size_t next_{};
};

}  // namespace meshable::mesh
