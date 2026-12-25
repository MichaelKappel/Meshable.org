#pragma once
// Puts an object back to its initial value where it stands (v0.1.245).
//
// `x = T{}` builds a second T on the stack first. For the large objects here
// (a screen page is 3 KB, the saved contacts 2 KB) that was a good part of the
// 8 KB main task stack on the device.
#include <memory>
#include <new>

namespace meshable {

template <class T>
void reset(T& object) noexcept {
    static_assert(noexcept(T{}), "must not leave a destroyed object behind");
    std::destroy_at(&object);
    ::new (static_cast<void*>(&object)) T{};
}

}  // namespace meshable
