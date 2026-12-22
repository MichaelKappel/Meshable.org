#pragma once
#include "../../core/include/meshable/portable_profile.hpp"
#include "driver/sdspi_host.h"
#include "sdmmc_cmd.h"
#include "driver/gpio.h"
#include "esp_vfs_fat.h"
#include "esp_random.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <atomic>
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>

namespace meshable::portable {
// No discovery writes or internal fallback. Rebind only after unmount.
enum class Mount { connected, absent, uncertain };
class SdFiles final:public Media {
    sdmmc_card_t* card_{};
    // v0.1.229: an empty slot is probed every 2 s and ESP-IDF logged each
    // failed probe ("sdmmc_card_init failed (0x107)"), burying the boot log.
    // The SDK's own probe errors are muted; one line is logged per change.
    bool reported_any_{};
    Mount reported_{Mount::absent};
    esp_err_t reported_err_{ESP_OK};
    static void quiet_sdk(){
        static bool done=false;
        if(done)return;
        done=true;
        esp_log_level_set("vfs_fat_sdmmc",ESP_LOG_NONE);
        esp_log_level_set("sdspi_transaction",ESP_LOG_WARN);
    }
    Mount report(Mount m,esp_err_t err){
        if(!reported_any_||m!=reported_||(m==Mount::uncertain&&err!=reported_err_)){
            reported_any_=true;reported_=m;reported_err_=err;
            if(m==Mount::connected)ESP_LOGI("meshable","microSD: card ready");
            else if(m==Mount::absent)ESP_LOGI("meshable","microSD: no card; checking again every 2 s");
            else ESP_LOGW("meshable","microSD: card did not mount (0x%x)",static_cast<unsigned>(err));
        }
        return m;
    }
    using Cid=std::array<std::uint8_t,16>;
    Cid initial_{};
    bool mounted_identity(const Cid& c)const{
        // Compare the SDK identity captured during init with a fresh CMD10.
        // A swap during mount must not bind a new CID to old FAT metadata.
        const auto& id=card_->cid;
        const auto serial=(std::uint32_t(c[9])<<24)|(std::uint32_t(c[10])<<16)|
                          (std::uint32_t(c[11])<<8)|c[12];
        if(id.mfg_id!=c[0]||id.oem_id!=(int(c[1])<<8|c[2])||id.revision!=c[8]||
           static_cast<std::uint32_t>(id.serial)!=serial||id.date!=(int(c[13]&15)<<8|c[14]))return false;
        for(unsigned i=0;i<5;++i)if(static_cast<std::uint8_t>(id.name[i])!=c[3+i])return false;
        return true;
    }
    bool identify(Cid& cid){
        if(!card_)return false;
        sdmmc_command_t cmd{};
        cmd.opcode=10;cmd.flags=SCF_CMD_ADTC|SCF_CMD_READ;
        cmd.data=cid.data();cmd.datalen=cmd.buflen=cmd.blklen=cid.size();cmd.timeout_ms=500;
        return sdspi_host_do_transaction(card_->host.slot,&cmd)==ESP_OK&&cmd.error==ESP_OK&&
               cmd.response[0]==0&&(cid.back()&1u)&&cid[0]!=0xff;
    }
    static const char* file(unsigned slot){return slot?"/card/MSHNOTE1.DAT":"/card/MSHNOTE0.DAT";}
public:
    ProfileId new_id()override{
        ProfileId id{};
        // Collision detection for new card files only. No authentication.
        esp_fill_random(id.data(),id.size());
        return id;
    }
    Mount mount(int cs){
        sdmmc_host_t host=SDSPI_HOST_DEFAULT();
        host.slot=SPI2_HOST;host.max_freq_khz=10000;host.command_timeout_ms=500;
        sdspi_device_config_t device=SDSPI_DEVICE_CONFIG_DEFAULT();
        device.host_id=SPI2_HOST;device.gpio_cs=static_cast<gpio_num_t>(cs);
        esp_vfs_fat_mount_config_t opts{};
        opts.format_if_mount_failed=false;opts.max_files=2;
        if(card_)return Mount::uncertain;
        quiet_sdk();
        const auto result=esp_vfs_fat_sdspi_mount("/card",&host,&device,&opts,&card_);
        if(result!=ESP_OK){
            card_=nullptr;
            // The SDK may release CS on an unsuccessful probe.
            gpio_config_t pin{};pin.pin_bit_mask=std::uint64_t{1}<<cs;pin.mode=GPIO_MODE_OUTPUT;
            (void)gpio_set_level(device.gpio_cs,1);(void)gpio_config(&pin);
            return report(result==ESP_ERR_TIMEOUT||result==ESP_ERR_NOT_FOUND?Mount::absent:Mount::uncertain,result);
        }
        alignas(4) Cid cid{};
        if(!identify(cid)||!mounted_identity(cid)){(void)eject();return report(Mount::uncertain,ESP_ERR_INVALID_RESPONSE);}
        initial_=cid;
        return report(Mount::connected,ESP_OK);
    }
    bool format(){
        return same()&&esp_vfs_fat_sdcard_format("/card",card_)==ESP_OK&&same();
    }
    bool same()override{
        alignas(4) Cid cid{};
        return identify(cid)&&cid==initial_;
    }
    Read read(unsigned slot,Record& out)override{
        const int fd=::open(file(slot),O_RDONLY);
        if(fd<0)return errno==ENOENT?Read::missing:Read::error;
        unsigned char extra{};
        out.fill(0);
        const auto n=::read(fd,out.data(),out.size());
        const bool end=n>=0&&::read(fd,&extra,1)==0;
        if(::close(fd)!=0||!end)return Read::error;
        if(n<8)return Read::short_header;
        if(n==static_cast<ssize_t>(out.size()))return Read::ok;
        // Record the exact short length in the comparison buffer only.
        out[n]=0xff;
        return Read::torn;
    }
    bool write(unsigned slot,const Record& data,bool create)override{
        // Never truncate a previously verified slot. Update the inactive
        // fixed-size file in place. A new slot must not already exist.
        const int fd=::open(file(slot),O_WRONLY|(create?(O_CREAT|O_EXCL):0),0600);
        if(fd<0)return false;
        const bool ok=::write(fd,data.data(),data.size())==static_cast<ssize_t>(data.size())&&::fsync(fd)==0;
        return ::close(fd)==0&&ok;
    }
    bool eject()override{
        if(!card_||esp_vfs_fat_sdcard_unmount("/card",card_)!=ESP_OK)return false;
        card_=nullptr;return true;
    }
};

// Exactly one outstanding request. The UI owns the book and never waits on
// FAT writes. Release/acquire of job_ transfers ownership of the snapshot.
template<class Disk>
class CardService {
    enum class Job { uncertain, clear, idle, mount, format, write, check, saved, checked, inserted, detached, error, stop };
    Disk files_;
    Journal journal_{files_};
    Profile snapshot_{};
    std::atomic<Job> job_{Job::idle};
    bool unavailable_{},uncertain_{},started_{},present_{},removing_{},retry_mount_{},boundary_{};
    int cs_{};
    Read loaded_{Read::missing};
    std::uint64_t checked_{};
    static void worker(void* ctx){
        auto& self=*static_cast<CardService*>(ctx);
        while(self.job_.load()!=Job::stop){
            self.run_one();
            vTaskDelay(pdMS_TO_TICKS(20)+1);
        }
        vTaskDelete(nullptr);
    }
    Job probe(){
        const auto result=files_.mount(cs_);
        if(result==Mount::absent)return Job::checked;
        if(result!=Mount::connected)return Job::uncertain;
        loaded_=journal_.load(snapshot_);
        return Job::inserted;
    }
    Job detach(){
        // All files are closed between operations. Never flush a pending
        // logical edit onto replacement media or reuse a prior mount.
        snapshot_={};journal_.clear();
        return files_.eject()?Job::detached:Job::stop;
    }
public:
    Notebook book{};
    Notebook::Rows rows{};
    bool start(int cs){
        if(started_||unavailable_)return false;
        cs_=cs;
        const auto initial=probe();
        const bool found=initial==Job::inserted;
        if(xTaskCreate(worker,"mesh_sd",8192,this,1,nullptr)!=pdPASS){
            if(found)(void)files_.eject();
            snapshot_={};journal_.clear();unavailable_=true;
            // Never fall through to local RAM behind a detected profile.
            if(initial!=Job::checked){present_=true;book.offline();}
            return false;
        }
        started_=true;
        if(initial==Job::uncertain){
            present_=uncertain_=removing_=true;
            book.fail();
        }
        if(found){present_=true;book.open(loaded_,snapshot_,journal_.recovered(),journal_.read_only());}
        return found;
    }
    void stop(){job_.store(Job::stop);}
    bool started()const{return started_;}
    bool unavailable()const{return unavailable_;}
    bool present()const{return present_;}
    bool boundary()const{return boundary_;}
    // Storage task entry, also stepped deterministically by host tests.
    void run_one(){
        auto j=job_.load();
        Job done;
        if(j==Job::clear){journal_.clear();snapshot_={};done=Job::checked;}
        else if(j==Job::mount)done=probe();
        else if(j==Job::format){
            Profile unused{};
            const auto id=files_.new_id();
            const bool ok=id!=ProfileId{}&&Journal::representable(snapshot_)&&
                          journal_.load(unused)==Read::missing&&files_.same()&&
                          job_.load()==Job::format&&files_.format()&&
                          job_.load()==Job::format&&journal_.load(unused)==Read::missing&&
                          journal_.save(snapshot_,&id);
            done=ok?Job::saved:(files_.same()?Job::error:detach());
        }
        else if(j==Job::write)done=journal_.save(snapshot_)?Job::saved:(files_.same()?Job::error:detach());
        else if(j==Job::check){
            // One failed command is insufficient reason to discard dirty RAM.
            done=(files_.same()||files_.same())?Job::checked:detach();
        }
        else return;
        job_.compare_exchange_strong(j,done);
    }
    bool poll(std::uint64_t now){
        boundary_=false;
        if(!started_)return false;
        const auto state=job_.load();
        bool redraw=book.expire(now);
        switch(state){
            case Job::stop:
                if(!unavailable_){unavailable_=true;book.offline();rows={};return true;}
                return false;
            case Job::uncertain:
                boundary_=!uncertain_;uncertain_=present_=removing_=true;
                retry_mount_=false;checked_=now;book.fail();rows={};
                job_.store(Job::idle);return true;
            case Job::detached:
                // Keep the local UI suspended through a rapid profile swap.
                // Require a fresh empty probe before handing input back.
                boundary_=true;removing_=true;retry_mount_=false;book.check_removal();rows={};checked_=now;
                job_.store(Job::mount);return true;
            case Job::inserted:
                boundary_=true;uncertain_=removing_=false;present_=true;book.open(loaded_,snapshot_,journal_.recovered(),journal_.read_only());checked_=now;redraw=true;break;
            case Job::error:book.write_failed();redraw=true;break;
            case Job::saved:book.saved();redraw=true;break;
            case Job::checked:
                if(removing_){
                    // A transient filesystem error must not expose local RAM.
                    if(!retry_mount_){
                        retry_mount_=true;checked_=now;job_.store(Job::idle);return false;
                    }
                    boundary_=true;uncertain_=removing_=false;present_=false;book={};rows={};checked_=now;redraw=true;
                }
                break;
            case Job::idle:break;
            default:return redraw;
        }
        Job next=Job::idle;
        if(removing_){
            if(now-checked_>=(retry_mount_?250u:1500u))next=Job::mount;
        }else if(present_&&book.snapshot(now,snapshot_))next=book.formatting()?Job::format:Job::write;
        else if(present_&&book.leaving()){
            // No open file and no pending operation. Only read CID until
            // removal so the same card cannot immediately reopen itself.
            book.removed();rows={};redraw=true;
            // No disk I/O left. Clear the worker copies without unmounting.
            job_.store(Job::clear);return true;
        }else if(now-checked_>=(present_?400u:2000u)){
            checked_=now;next=present_?Job::check:Job::mount;
        }
        if(next!=state)job_.store(next);
        return redraw;
    }
};
using Service=CardService<SdFiles>;
}
