#pragma once
// What the user can press, and how each device calls it on screen (v0.1.253,
// out of app.hpp, so that a page can be a class of its own).
#include <cstdint>

namespace meshable::contacts {

enum class Key : std::uint8_t { up, down, select, back, erase, character };

// How the host's own controls are named on screen.
struct KeyLabels {
    const char* move;
    const char* select;
    const char* back;
    const char* send;
    const char* older;             // scrolls the conversation back
    const char* typing = nullptr;  // how to get symbols and capitals, if not by keys alone
};
inline constexpr KeyLabels pager_keys{"Wheel", "Enter",    "ALT",
                                      "Enter", "Wheel up", "ALT+key: 1 ? !  CAPS: Aa"};
inline constexpr KeyLabels deck_keys{"Roll", "Click", "Left", "Enter", "Up"};

}  // namespace meshable::contacts
