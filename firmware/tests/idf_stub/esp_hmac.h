#pragma once
#include "driver/spi_master.h"
// API shape only. All keys in the test are public synthetic data.
enum hmac_key_id_t { HMAC_KEY0, HMAC_KEY1, HMAC_KEY2, HMAC_KEY3, HMAC_KEY4, HMAC_KEY5 };
namespace sdk_hmac_stub {
inline unsigned calls{};
inline esp_err_t (*calculate)(hmac_key_id_t, const void*, std::size_t, std::uint8_t*){};
}  // namespace sdk_hmac_stub
inline esp_err_t esp_hmac_calculate(hmac_key_id_t slot, const void* p, std::size_t n,
                                    std::uint8_t* out) {
    ++sdk_hmac_stub::calls;
    return sdk_hmac_stub::calculate ? sdk_hmac_stub::calculate(slot, p, n, out)
                                    : ESP_ERR_INVALID_STATE;
}
