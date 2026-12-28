#pragma once
#include "diskio_impl.h"
#include <cstring>
#include <array>
#include <string>
#include <sys/stat.h>
#include <cerrno>
struct FATFS {
    BYTE fs_type{3}, pdrv{};
    DWORD volbase{};
};
inline constexpr BYTE FS_FAT32 = 3;
enum FRESULT { FR_OK, FR_DISK_ERR, FR_NO_FILESYSTEM, FR_NO_FILE };
struct FILINFO {};
struct esp_vfs_fat_conf_t {
    const char* base_path;
    const char* fat_drive;
    std::size_t max_files;
};
namespace sdk_fat_stub {
inline FATFS fs{};
inline esp_err_t vfs_result = ESP_OK, unregister_result = ESP_OK;
inline FRESULT mount_result = FR_OK, unmount_result = FR_OK;
inline unsigned vfs_registers{}, vfs_unregisters{}, mounts{}, unmounts{};
inline void (*during_mount)(){};
inline bool null_fs{}, vfs_registered{};
inline std::string base_path;
inline FRESULT forced_stat = FR_OK;
}  // namespace sdk_fat_stub
inline esp_err_t esp_vfs_fat_register_cfg(const esp_vfs_fat_conf_t* c, FATFS** out) {
    using namespace sdk_fat_stub;
    ++vfs_registers;
    if (!c || !c->base_path || std::strcmp(c->fat_drive, "0:") || c->max_files != 4)
        return ESP_ERR_INVALID_STATE;
    base_path = c->base_path;
    *out = null_fs ? nullptr : &fs;
    if (vfs_result == ESP_OK) vfs_registered = true;
    return vfs_result;
}
inline esp_err_t esp_vfs_fat_unregister_path(const char*) {
    using namespace sdk_fat_stub;
    ++vfs_unregisters;
    if (unregister_result == ESP_OK) vfs_registered = false;
    return unregister_result;
}
inline FRESULT f_mount(FATFS* p, const char*, BYTE opt) {
    using namespace sdk_fat_stub;
    if (!p) {
        ++unmounts;
        return unmount_result;
    }
    ++mounts;
    std::array<BYTE, 512> buf{};
    if (!opt || !registered || disk.init(0) || disk.read(0, buf.data(), 0, 1) != RES_OK)
        return FR_DISK_ERR;
    if (during_mount) during_mount();
    return mount_result;
}

inline FRESULT f_stat(const char* path, FILINFO*) {
    using namespace sdk_fat_stub;
    if (forced_stat != FR_OK) return forced_stat;
    struct stat st {};
    if (std::strncmp(path, "0:/", 3)) return FR_DISK_ERR;
    const auto full = base_path + "/" + (path + 3);
    if (::stat(full.c_str(), &st) == 0) return FR_OK;
    return errno == ENOENT ? FR_NO_FILE : FR_DISK_ERR;
}

#include "driver/sdspi_host.h"
struct esp_vfs_fat_mount_config_t {
    bool format_if_mount_failed{};
    int max_files{};
};
namespace portable_stub {
inline int cs{};
inline sdmmc_card_t* card{};
}  // namespace portable_stub
inline esp_err_t esp_vfs_fat_sdspi_mount(const char*, const sdmmc_host_t*,
                                         const sdspi_device_config_t* cfg,
                                         const esp_vfs_fat_mount_config_t* options,
                                         sdmmc_card_t** out) {
    portable_stub::cs = cfg->gpio_cs;
    *out = portable_stub::card;
    return options->format_if_mount_failed ? ESP_ERR_INVALID_STATE
           : !*out                         ? ESP_ERR_TIMEOUT
                                           : ESP_OK;
}
inline esp_err_t esp_vfs_fat_sdcard_unmount(const char*, sdmmc_card_t*) {
    return ESP_OK;
}
namespace portable_stub {
inline std::uint64_t free_bytes{std::uint64_t{8} << 30};
inline bool info_fails{};
}  // namespace portable_stub
inline esp_err_t esp_vfs_fat_info(const char*, std::uint64_t* all, std::uint64_t* free) {
    *all = std::uint64_t{32} << 30;
    *free = portable_stub::free_bytes;
    return portable_stub::info_fails ? ESP_ERR_INVALID_STATE : ESP_OK;
}
inline esp_err_t esp_vfs_fat_sdcard_format(const char*, sdmmc_card_t*) {
    return ESP_ERR_INVALID_STATE;
}
