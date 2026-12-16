#pragma once
// API-shape fixture, not a model of actual ESP-IDF flash or NVS power cuts.
#include "driver/spi_master.h"
#include <array>
#include <cstring>
using nvs_handle_t=std::uint32_t;
enum nvs_open_mode_t {NVS_READONLY,NVS_READWRITE};
namespace sdk_nvs_stub {
struct State {
    std::array<std::uint8_t,124> bytes{},pending{};
    std::size_t length{124};bool present{true},space_exists{true},held{},writable{},pending_set{};
    bool open_fail{},read_fail{},set_fail{},commit_fail{},commit_lies{},corrupt_after_commit{};
    unsigned opens{},read_opens{},write_opens{},reads{},sets{},commits{},closes{};
    void (*after_set)(){};
};
inline State state{};
}
inline esp_err_t nvs_open_from_partition(const char* partition,const char* name,nvs_open_mode_t mode,nvs_handle_t* out){
    auto& s=sdk_nvs_stub::state;++s.opens;
    if(mode==NVS_READONLY)++s.read_opens;else ++s.write_opens;
    if(s.open_fail||s.held||!s.space_exists||std::strcmp(partition,"meshable_cp")||std::strcmp(name,"vault"))return ESP_ERR_INVALID_STATE;
    s.held=true;s.writable=mode==NVS_READWRITE;*out=1;return ESP_OK;
}
inline esp_err_t nvs_get_blob(nvs_handle_t handle,const char* key,void* out,std::size_t* length){
    auto& s=sdk_nvs_stub::state;++s.reads;
    if(handle!=1||!s.held||!s.present||s.read_fail||std::strcmp(key,"checkpoint")||*length<s.length)return ESP_ERR_INVALID_STATE;
    std::memcpy(out,s.bytes.data(),s.length);*length=s.length;return ESP_OK;
}
inline esp_err_t nvs_set_blob(nvs_handle_t handle,const char* key,const void* bytes,std::size_t length){
    auto& s=sdk_nvs_stub::state;++s.sets;
    if(handle!=1||!s.held||!s.writable||std::strcmp(key,"checkpoint")||length!=s.pending.size())return ESP_ERR_INVALID_STATE;
    std::memcpy(s.pending.data(),bytes,length);s.pending_set=true;if(s.after_set)s.after_set();
    // An error may occur after data changes: do not model failure as harmless.
    if(s.set_fail){s.bytes=s.pending;return ESP_ERR_INVALID_STATE;}return ESP_OK;
}
inline esp_err_t nvs_commit(nvs_handle_t handle){
    auto& s=sdk_nvs_stub::state;++s.commits;
    if(handle!=1||!s.held||!s.writable||!s.pending_set)return ESP_ERR_INVALID_STATE;
    if(!s.commit_lies)s.bytes=s.pending;
    if(s.corrupt_after_commit)s.bytes[1]^=1;
    return s.commit_fail?ESP_ERR_INVALID_STATE:ESP_OK;
}
inline void nvs_close(nvs_handle_t){auto& s=sdk_nvs_stub::state;++s.closes;s.held=s.writable=s.pending_set=false;}
