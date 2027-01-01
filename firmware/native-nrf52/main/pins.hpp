#pragma once
// The SenseCAP T1000-E's wiring, as Seeed's documentation, MeshCore's and
// Meshtastic's board files give it alike. 0 to 31: port 0; 32 to 47: port 1.
namespace meshable::t1000e {
inline constexpr int radio_miso = 40, radio_mosi = 41, radio_clock = 11, radio_select = 12,
                     radio_reset = 42, radio_irq = 33, radio_busy = 7;
inline constexpr int gps_rx = 14, gps_tx = 13, gps_power = 43, gps_reset = 47, gps_clock_power = 8,
                     gps_sleep = 44, gps_wake = 15, gps_reset_out = 46;
inline constexpr int sensor_power = 38, motion_power = 39, sda = 26, scl = 27;
// Analogue: AIN7 and AIN5. The two sensors have a switch of their own.
inline constexpr int warmth = 31, sensors_on = 4;
inline constexpr int battery = 2, cable = 5, charging = 35;  // charging: low while it does
inline constexpr int button = 6, light = 24, buzzer = 25, buzzer_power = 37;
}  // namespace meshable::t1000e
