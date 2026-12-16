#include "sdkconfig.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "native_probe.hpp"
#include "idf_clock.hpp"
#include "idf_storage_dispatch.hpp"
#include "idf_power.hpp"
#include "idf_board_review.hpp"
#include "idf_keyboard.hpp"
#include "idf_spi.hpp"
#include "idf_lr1121_probe.hpp"
#include "idf_panel.hpp"
#include "idf_raw_sd.hpp"
#include "idf_sd_session.hpp"
#include "idf_offline_sd_board.hpp"
#include "idf_sd_detect.hpp"
#include "idf_prepared_sd_platform.hpp"
#include "idf_mounted_fat.hpp"
#ifdef MESHABLE_NATIVE_CRYPTO_PROBE
#include "idf_sealed_probe.hpp"
#include "idf_nvs_checkpoint.hpp"
#include "idf_qualified_entropy.hpp"
#include "idf_hmac_vault.hpp"
#endif
#if !CONFIG_IDF_TARGET_ESP32S3 || ESP_IDF_VERSION != ESP_IDF_VERSION_VAL(5,5,6)
#error "Wrong target or SDK: require ESP32-S3 and ESP-IDF 5.5.6"
#endif
#if !CONFIG_SPIRAM || !CONFIG_SPIRAM_MODE_QUAD || CONFIG_SPIRAM_MODE_OCT
#error "Native probe requires QUAD PSRAM and forbids OCT PSRAM"
#endif
#if !CONFIG_ESPTOOLPY_FLASHSIZE_16MB || !CONFIG_APP_REPRODUCIBLE_BUILD
#error "Native probe requires 16MB flash and reproducible build configuration"
#endif
#if !CONFIG_FATFS_LFN_HEAP || CONFIG_FATFS_MAX_LFN != 64 || CONFIG_FATFS_VOLUME_COUNT != 1
#error "Native probe requires heap LFN, 64 character limit and one FAT volume"
#endif
#if !CONFIG_MBEDTLS_AES_C || !CONFIG_MBEDTLS_GCM_C || !CONFIG_MBEDTLS_HKDF_C
#error "Native probe requires AES, GCM and HKDF"
#endif
// Explicitly instantiate both native VFS adapters for actual compiler checking.
template class meshable::pager_storage::VfsJournalSlots<meshable::pager_storage::SlotIo,meshable::pager_storage::Record>;
template class meshable::pager_storage::VfsJournalSlots<meshable::pager_storage::WorkspaceSlots,meshable::pager_storage::WorkspaceRecord>;
namespace {
// One-shot detached checks have nonoverlapping lifetimes. No SDK calls, no
// attached handle, no allocation of a full raw sector/session graph on the
// application stack at the same time as the portable probe.
bool detached_interfaces() noexcept {
    {static meshable::native_board::IdfBoardReview board;if(board.start(1000)||board.observation()||board.step()!=meshable::native_board::IdfBoardReview::State::detached)return false;}
#ifdef MESHABLE_NATIVE_CRYPTO_PROBE
    {meshable::native_crypto::IdfNvsCheckpoint cp;meshable::native_crypto::Checkpoint out{};
        if(cp.read({},out)||cp.advance({},out,out))return false;}
    {meshable::native_crypto::IdfQualifiedEntropy source;if(source.acquire_qualified())return false;}
    {meshable::native_crypto::IdfHmacVault source;if(source.acquire({}))return false;}
#endif
    {static meshable::native_sd::IdfMountedFat fat;if(fat.mount_public(1,"/meshable")||fat.close())return false;}
    {meshable::native_input::IdfKeyboard keyboard;if(keyboard.poll_checked([]() noexcept -> std::optional<std::uint64_t>{return {};},20)!=meshable::native_input::IdfKeyboard::Result::detached)return false;}
    {meshable::native_sd::IdfPreparedSdPlatform platform;if(platform.claim(1))return false;}
    {meshable::native_sd::IdfSdDetect detect;if(detect.sample()!=meshable::native_sd::IdfSdDetect::Presence::unknown)return false;}
    {meshable::native_sd::IdfOfflineSdBoard board;if(board.reserve(1))return false;}
    {meshable::native_sd::IdfSdSession session;if(session.acquire(1))return false;}
    {meshable::native_sd::IdfRawReader raw;meshable::pager_storage::Sector512 scratch{};if(raw.read_sector(0,scratch))return false;}
    {static meshable::native_display::IdfPanel panel;if(panel.write(0,1,nullptr)!=meshable::pager_display::PixelWrite::fault||!panel.faulted())return false;}
    {static meshable::native_radio::IdfLr1121Probe probe;if(probe.start(100)||probe.step()!=meshable::native_radio::IdfLr1121Probe::State::detached||probe.version()||!probe.retire()||probe.step()!=meshable::native_radio::IdfLr1121Probe::State::retired)return false;}
    {static meshable::pager_bus::IdfSpi spi;if(spi.poll(nullptr,0)!=meshable::pager_bus::IdfSpi::Result::rejected)return false;}
    {meshable::pager_bus::IdfPower detached;std::uint8_t value{};if(detached.read(meshable::pager_power::identity_register,value))return false;}
    return true;
}
}
extern "C" void app_main(){
    meshable::native_time::IdfClock clock;
#ifdef MESHABLE_NATIVE_CRYPTO_PROBE
    const bool crypto_ok=meshable::native_crypto::public_vector_probe();
#else
    const bool crypto_ok=true; // Non-Linux host API-shape entry test only.
#endif
    const bool ok=crypto_ok&&detached_interfaces()&&meshable::native_probe::run_with_clock([&]{return clock.sample();});
    ESP_LOGI("meshable", "COMPILE-ONLY synthetic self-test %s; RF and board I/O disabled",ok?"PASS":"FAIL");
}
