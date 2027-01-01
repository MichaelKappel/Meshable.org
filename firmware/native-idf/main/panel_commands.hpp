#pragma once
// How the Pager's ST7796 is set up. The register values are derived from
// LilyGoLib, source revision 7d81fa3690783fb5f97ae11e1c11b052af63c486,
// src/LilyGo_LoRa_Pager.cpp, MIT License, Copyright (c) 2024 ShenZhen XinYuan
// Electronic Technology Co., Ltd. See accompanying third-party notice.
#include <array>
#include <cstdint>

namespace meshable::native_display {

struct PanelCommand {
    std::uint8_t code, size;
    std::uint16_t wait_ms;
    std::array<std::uint8_t, 15> data;
};
// Panel reset, sleep out, manufacturer register settings, landscape,
// RGB565, inversion and display on. Keep the backlight dark until the
// actual runtime presenter has painted its first complete frame.
inline constexpr PanelCommand panel_commands[] = {
    {0x01, 0, 150, {}},
    {0x11, 0, 150, {}},
    {0xf0, 1, 0, {0xc3}},
    {0xf0, 1, 0, {0xc3}},
    {0xf0, 1, 0, {0x96}},
    {0x36, 1, 0, {0xe8}},
    {0x3a, 1, 0, {0x55}},
    {0xb4, 1, 0, {0x01}},
    {0xb6, 3, 0, {0x80, 0x02, 0x3b}},
    {0xe8, 8, 0, {0x40, 0x8a, 0, 0, 0x29, 0x19, 0xa5, 0x33}},
    {0xc1, 1, 0, {0x06}},
    {0xc2, 1, 0, {0xa7}},
    {0xc5, 1, 150, {0x18}},
    {0xe0,
     15,
     0,
     {0xf0, 0x09, 0x0b, 0x06, 0x04, 0x15, 0x2f, 0x54, 0x42, 0x3c, 0x17, 0x14, 0x18, 0x1b}},
    {0xe1,
     15,
     150,
     {0xe0, 0x09, 0x0b, 0x06, 0x04, 0x03, 0x2b, 0x43, 0x42, 0x3b, 0x16, 0x14, 0x17, 0x1b}},
    {0xf0, 1, 0, {0x3c}},
    {0xf0, 1, 150, {0x69}},
    {0x21, 0, 0, {}},
    {0x29, 0, 150, {}}};

// Pictures; the vendor uses 80 MHz. Reading needs more time for each bit.
inline constexpr int panel_write_hz = 20 * 1000 * 1000, panel_read_hz = 4 * 1000 * 1000;

// What a panel that is set up says when it is asked for these two.
struct PanelTruth {
    std::uint8_t ask, bits, answer;
};
inline constexpr PanelTruth panel_truths[] = {{0x0b, 0xfc, 0xe8}, {0x0c, 0x07, 0x05}};

}  // namespace meshable::native_display
