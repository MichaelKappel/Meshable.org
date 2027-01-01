#pragma once
// The few names of ESP-IDF that our Bluetooth and radio code uses, for the
// nRF52840 (v0.1.264). The code itself is the same on every device.
typedef int esp_err_t;
#ifndef ESP_OK
#define ESP_OK 0
#define ESP_FAIL (-1)
#endif
