#pragma once
#include "idf_sd_session.hpp"
#include "storage/session_access.hpp"
#include "esp_vfs_fat.h"
#include "diskio_impl.h"
#include <cerrno>
#include <cstring>
#include <cstdio>
#include <dirent.h>
#include <limits>
namespace meshable::native_sd {
// Offline PUBLIC fixture mount candidate. All methods, FatFs callbacks and
// existing VFS journals execute in one serialized storage owner. No live RX,
// automatic cleanup, formatting, trim, remount or private-data authorization.
// The physical owner must independently prove continuous card/namespace custody.
class IdfMountedFat final : public pager_storage::MountedMediaPort {
public:
    enum class State { idle, mounting, mounted, closing, closed, fault };
    enum class Stage {
        none,
        register_disk,
        register_vfs,
        mount,
        held,
        unmount,
        unregister_vfs,
        unregister_disk,
        release_raw,
        closed
    };
    IdfMountedFat() = default;
    explicit IdfMountedFat(IdfSdSession& raw) noexcept : raw_(&raw) {}
    IdfMountedFat(const IdfMountedFat&) = delete;
    IdfMountedFat& operator=(const IdfMountedFat&) = delete;
    ~IdfMountedFat() {
        if (active_ == this) fail();
    }  // callbacks fail closed; no physical teardown
    State state() const noexcept { return state_; }
    Stage stage() const noexcept { return stage_; }
    const char* path() const noexcept { return path_.data(); }
    pager_storage::MountedIdentity identity() const noexcept {
        return state_ == State::mounted ? identity_ : pager_storage::MountedIdentity{};
    }
    // Raw session must already be acquired. It remains reserved until close.
    bool mount_public(std::uint64_t lease, const char* path) noexcept {
        if (state_ != State::idle || active_ || poisoned_ || !raw_ || raw_->fat_owned_ ||
            !path_ok(path) || !raw_->valid(lease))
            return false;
        if (!raw_->fat_window(lease, path)) return false;
        const auto layout = raw_->inspect(lease);
        if (layout.result != pager_storage::LayoutResult::fat32_candidate) return false;
        if (layout.extent.card_sectors > UINT32_MAX || !layout.fat32_volume_sectors ||
            layout.fat32_volume_sectors > layout.extent.sectors ||
            layout.extent.start >= layout.extent.card_sectors ||
            layout.extent.sectors > layout.extent.card_sectors - layout.extent.start)
            return false;
        if (!raw_->valid(lease) || !raw_->fat_window(lease, path)) return false;
        BYTE next = 0xff;
        // Deliberately only drive 0 (configured single volume) and one registration. Never replace
        // an occupied drive or silently adopt an existing VFS path.
        const auto drive_result = ff_diskio_get_drive(&next);
        if (!raw_->fat_window(lease, path) || drive_result != ESP_OK || next != 0) return false;
        std::memcpy(path_.data(), path, std::strlen(path) + 1);
        lease_ = lease;
        extent_ = layout.extent;
        extent_.sectors = layout.fat32_volume_sectors;
        raw_->fat_owned_ = true;
        active_ = this;
        state_ = State::mounting;
        if (!fresh()) return fail();
        stage_ = Stage::register_disk;
        ff_diskio_register(0, &callbacks_);
        next = 0;
        // With the sole namespace reserved, first-free must no longer be zero.
        if (ff_diskio_get_drive(&next) != ESP_ERR_NOT_FOUND || !fresh()) return fail();
        const esp_vfs_fat_conf_t config{path_.data(), drive_, 4};
        stage_ = Stage::register_vfs;
        if (esp_vfs_fat_register_cfg(&config, &fs_) != ESP_OK || !fs_ || !fresh()) return fail();
        stage_ = Stage::mount;
        // The low-level mount path has no automatic format branch. Writes are
        // denied during mount/unmount; data I/O requires a logical claim.
        if (f_mount(fs_, drive_, 1) != FR_OK || !fresh() || fs_->fs_type != FS_FAT32 ||
            fs_->pdrv != 0 || fs_->volbase != extent_.start)
            return fail();
        identity_ = {lease_, raw_->identity_.cid, true};
        stage_ = Stage::held;
        state_ = State::mounted;
        publication_mount_epoch_ = raw_->board_->publication_epoch(lease_, path_.data());
        return true;
    }
    std::uint64_t publication_epoch() const noexcept override {
        if (state_ != State::mounted || active_ != this ||
            raw_->state_ != IdfSdSession::State::held || !raw_->fat_owned_ ||
            !raw_->gate_->sd_idle(lease_))
            return 0;
        const auto current = raw_->board_->publication_epoch(lease_, path_.data());
        return current == publication_mount_epoch_ ? current : 0;
    }
    bool claim() noexcept override {
        if (state_ != State::mounted || held_) return false;
        if (!fresh()) return fail();
        held_ = true;
        write_used_ = writing_ = false;
        return true;
    }
    bool observe(pager_storage::MountedIdentity& out) noexcept override {
        if (state_ != State::mounted || !held_) return false;
        if (!fresh()) return fail();
        out = identity_;
        return true;
    }
    bool permits_path(const char* path) const noexcept override {
        if (state_ != State::mounted || !path) return false;
        const auto prefix = std::strlen(path_.data());
        return std::strncmp(path, path_.data(), prefix) == 0 && path[prefix] == '/' &&
               known_leaf(path + prefix + 1);
    }
    bool authorize_replace(const char* path) noexcept override {
        if (!held_ || writing_ || write_used_ || !permits_path(path)) return false;
        if (!fresh()) return fail();
        writing_ = write_used_ = true;
        return true;
    }
    bool finish_replace() noexcept override {
        if (state_ != State::mounted || !held_ || !writing_) return false;
        writing_ = false;
        if (!fresh()) return fail();
        return true;
    }
    bool missing(const char* path) noexcept override {
        if (!held_ || !permits_path(path)) return false;
        const auto prefix = std::strlen(path_.data());
        if (!fresh()) return fail();
        // Confirm FatFs exact name lookup independently of VFS errno; case
        // variants or short-name aliases cannot prove absence.
        std::array<char, 64> local{};
        const int n = std::snprintf(local.data(), local.size(), "0:/%s", path + prefix + 1);
        if (n < 0 || static_cast<std::size_t>(n) >= local.size()) return fail();
        FILINFO entry_info{};
        const auto lookup = f_stat(local.data(), &entry_info);
        if (!fresh()) return fail();
        if (lookup == FR_OK) return false;
        if (lookup != FR_NO_FILE) return fail();
        DIR* dir = ::opendir(path_.data());
        if (!dir) return fail();
        bool absent = false, found = false;
        unsigned entries = 0;
        while (entries < 256) {
            errno = 0;
            const auto* entry = ::readdir(dir);
            if (!entry) {
                absent = errno == 0;
                break;
            }
            ++entries;
            if (equal_fold(entry->d_name, path + prefix + 1)) {
                found = true;
                break;
            }
        }
        const bool closed = ::closedir(dir) == 0;
        if (!closed || !fresh() || (!absent && !found)) return fail();
        return absent && !found;
    }
    bool relinquish() noexcept override {
        if (!held_) return false;
        held_ = false;
        if (writing_) {
            writing_ = false;
            return fail();
        }
        if (state_ != State::mounted || !fresh()) return fail();
        return true;
    }
    void recovery_required() noexcept override {
        if (active_ == this || state_ == State::fault) fail();
    }
    // Caller drains the ticketed worker and all VFS handles before close.
    // Every SDK result/owner step checked, no fallback cleanup after fault.
    bool close() noexcept {
        if (state_ != State::mounted || held_) return false;
        if (!fresh()) return fail();
        state_ = State::closing;
        stage_ = Stage::unmount;
        if (f_mount(nullptr, drive_, 0) != FR_OK || !fresh()) return fail();
        stage_ = Stage::unregister_vfs;
        if (esp_vfs_fat_unregister_path(path_.data()) != ESP_OK || !fresh()) return fail();
        fs_ = nullptr;
        stage_ = Stage::unregister_disk;
        ff_diskio_unregister(0);
        BYTE next = 0xff;
        if (ff_diskio_get_drive(&next) != ESP_OK || next != 0 || !fresh()) return fail();
        stage_ = Stage::release_raw;
        raw_->fat_owned_ = false;
        if (!raw_->release(lease_)) return fail();
        active_ = nullptr;
        state_ = State::closed;
        stage_ = Stage::closed;
        return true;
    }

private:
    static bool path_ok(const char* p) noexcept {
        if (!p || *p != '/' || !p[1]) return false;
        unsigned n = 1;
        for (; p[n]; ++n) {
            if (n >= 15) return false;
            const char c = p[n];
            if (c == '/') {
                if (p[n - 1] == '/' || !p[n + 1]) return false;
            } else if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                         (c >= '0' && c <= '9') || c == '-' || c == '_'))
                return false;
        }
        return true;
    }
    static char fold(char c) noexcept {
        return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    }
    static bool equal_fold(const char* a, const char* b) noexcept {
        while (*a && *b && fold(*a) == fold(*b)) {
            ++a;
            ++b;
        }
        return !*a && !*b;
    }
    static bool known_leaf(const char* leaf) noexcept {
        for (const char* name : {"meshable-prefs-a.bin", "meshable-prefs-b.bin",
                                 "meshable-workspace-a.bin", "meshable-workspace-b.bin"})
            if (std::strcmp(leaf, name) == 0) return true;
        return false;
    }
    // If the mount established continuous custody, enforce that same epoch
    // even for direct FAT clients outside the native notification dispatcher.
    // A legacy public fixture mount with no epoch still uses fresh checks,
    // but can never qualify for executor-only publication.
    bool bound_custody_current() const noexcept {
        return !publication_mount_epoch_ ||
               raw_->board_->publication_epoch(lease_, path_.data()) == publication_mount_epoch_;
    }
    bool fresh() noexcept {
        return active_ == this && bound_custody_current() &&
               raw_->fat_window(lease_, path_.data()) && raw_->valid(lease_) &&
               raw_->fat_window(lease_, path_.data()) && raw_->safe() && bound_custody_current();
    }
    bool fail() noexcept {
        if (state_ != State::fault) {
            state_ = State::fault;
            identity_ = {};
            poisoned_ = true;
            active_ = nullptr;
            raw_->fail();
        }
        return false;
    }
    bool io_allowed() const noexcept {
        return state_ == State::mounting || state_ == State::closing ||
               (state_ == State::mounted && held_);
    }
    static IdfMountedFat* owner(BYTE drive) noexcept {
        return drive == 0 && active_ && active_->io_allowed() ? active_ : nullptr;
    }
    static DSTATUS status(BYTE drive) noexcept {
        auto* self = owner(drive);
        if (!self) return STA_NOINIT;
        if (!self->fresh()) {
            self->fail();
            return STA_NOINIT;
        }
        // f_mount checks read status. Actual writes additionally require an explicit replacement
        // window.
        return 0;
    }
    bool bounded(std::uint32_t sector, unsigned count, bool write) const noexcept {
        if (!count || count > 128 || sector >= extent_.card_sectors ||
            count > extent_.card_sectors - sector)
            return false;
        if (!write && sector == 0 && count == 1) return true;  // MBR discovery only
        return sector >= extent_.start && sector - extent_.start < extent_.sectors &&
               count <= extent_.sectors - (sector - extent_.start);
    }
    bool transfer(std::uint32_t sector, bool write) noexcept {
        if (!fresh()) return fail();
        const auto grant = raw_->gate_->begin(pager_bus::SpiClient::sd, 512, 512,
                                              raw_->monotonic_us(), 1000000, lease_);
        if (!grant.id) return fail();
        const auto rc = write ? sdmmc_write_sectors(&raw_->card_, buffer_.data(), sector, 1)
                              : sdmmc_read_sectors(&raw_->card_, buffer_.data(), sector, 1);
        if (!raw_->gate_->complete(grant, rc == ESP_OK, raw_->monotonic_us()) || !fresh())
            return fail();
        return true;
    }
    static DRESULT read(BYTE drive, BYTE* data, std::uint32_t sector, UINT count) noexcept {
        auto* self = owner(drive);
        if (!self) return RES_NOTRDY;
        if (!data || !self->bounded(sector, count, false)) {
            self->fail();
            return RES_PARERR;
        }
        for (unsigned i = 0; i < count; ++i) {
            if (!self->transfer(sector + i, false)) return RES_ERROR;
            std::memcpy(data + i * 512, self->buffer_.data(), 512);
        }
        return RES_OK;
    }
    static DRESULT write(BYTE drive, const BYTE* data, std::uint32_t sector, UINT count) noexcept {
        auto* self = owner(drive);
        if (!self) return RES_NOTRDY;
        if (self->state_ != State::mounted || !self->held_ || !self->writing_ || !data ||
            !self->bounded(sector, count, true)) {
            self->fail();
            return RES_PARERR;
        }
        for (unsigned i = 0; i < count; ++i) {
            std::memcpy(self->buffer_.data(), data + i * 512, 512);
            if (!self->transfer(sector + i, true)) return RES_ERROR;
        }
        return RES_OK;
    }
    static DRESULT ioctl(BYTE drive, BYTE cmd, void* data) noexcept {
        auto* self = owner(drive);
        if (!self) return RES_NOTRDY;
        if (!self->fresh()) {
            self->fail();
            return RES_ERROR;
        }
        if (cmd == CTRL_SYNC) {
            const auto grant = self->raw_->gate_->begin(
                pager_bus::SpiClient::sd, 1, 1, self->raw_->monotonic_us(), 1000000, self->lease_);
            if (!grant.id) {
                self->fail();
                return RES_ERROR;
            }
            const auto rc = sdmmc_get_status(&self->raw_->card_);
            if (!self->raw_->gate_->complete(grant, rc == ESP_OK, self->raw_->monotonic_us()) ||
                !self->fresh()) {
                self->fail();
                return RES_ERROR;
            }
            return RES_OK;  // checked ready response, NOT physical power-loss durability
        }
        if (!data) return RES_PARERR;
        if (cmd == GET_SECTOR_COUNT) {
            const auto n = static_cast<DWORD>(self->extent_.card_sectors);
            std::memcpy(data, &n, sizeof n);
            return RES_OK;
        }
        if (cmd == GET_SECTOR_SIZE) {
            const WORD n = 512;
            std::memcpy(data, &n, sizeof n);
            return RES_OK;
        }
        return RES_PARERR;  // no trim, erase, partition or format operations
    }
    inline static const ff_diskio_impl_t callbacks_{status, status, read, write, ioctl};
    inline static IdfMountedFat* active_{};
    inline static bool poisoned_{};
    static constexpr char drive_[] = "0:";
    IdfSdSession* raw_{};
    State state_{State::idle};
    Stage stage_{Stage::none};
    std::uint64_t lease_{}, publication_mount_epoch_{};
    bool held_{}, write_used_{}, writing_{};
    FATFS* fs_{};
    std::array<char, 16> path_{};
    pager_storage::VolumeExtent extent_{};
    pager_storage::MountedIdentity identity_{};
    alignas(4) pager_storage::Sector512 buffer_{};
};
}  // namespace meshable::native_sd
