#pragma once
#include "sdmmc_cmd.h"
using BYTE = unsigned char;
using UINT = unsigned int;
using WORD = std::uint16_t;
using DWORD = std::uint32_t;
using DSTATUS = BYTE;
enum DRESULT { RES_OK, RES_ERROR, RES_WRPRT, RES_NOTRDY, RES_PARERR };
inline constexpr BYTE STA_NOINIT = 1, CTRL_SYNC = 0, GET_SECTOR_COUNT = 1, GET_SECTOR_SIZE = 2,
                      GET_BLOCK_SIZE = 3, CTRL_TRIM = 4;
struct ff_diskio_impl_t {
    DSTATUS (*init)(BYTE);
    DSTATUS (*status)(BYTE);
    DRESULT (*read)(BYTE, BYTE*, DWORD, UINT);
    DRESULT (*write)(BYTE, const BYTE*, DWORD, UINT);
    DRESULT (*ioctl)(BYTE, BYTE, void*);
};
namespace sdk_fat_stub {
inline ff_diskio_impl_t disk{};
inline bool registered{}, drive_busy{}, register_lost{}, unregister_lost{};
inline unsigned registers{}, unregisters{}, drive_queries{};
}  // namespace sdk_fat_stub
inline esp_err_t ff_diskio_get_drive(BYTE* n) {
    ++sdk_fat_stub::drive_queries;
    if (sdk_fat_stub::registered || sdk_fat_stub::drive_busy) return ESP_ERR_NOT_FOUND;
    *n = 0;
    return ESP_OK;
}
inline void ff_diskio_register(BYTE n, const ff_diskio_impl_t* p) {
    using namespace sdk_fat_stub;
    if (n != 0) return;
    if (p) {
        ++registers;
        if (!register_lost) {
            disk = *p;
            registered = true;
        }
    } else {
        ++unregisters;
        if (!unregister_lost) registered = false;
    }
}
#define ff_diskio_unregister(n) ff_diskio_register(n, nullptr)
