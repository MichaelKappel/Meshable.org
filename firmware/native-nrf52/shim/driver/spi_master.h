#pragma once
// One device on one bus, asked and answered while the program waits.
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
typedef struct spi_device* spi_device_handle_t;
typedef struct {
    size_t length;  // bits
    const void* tx_buffer;
    void* rx_buffer;
} spi_transaction_t;
#ifdef __cplusplus
extern "C" {
#endif
esp_err_t spi_device_polling_transmit(spi_device_handle_t device, spi_transaction_t* t);
#ifdef __cplusplus
}
#endif
