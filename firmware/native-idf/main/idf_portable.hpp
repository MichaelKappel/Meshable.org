#pragma once
#include "../../core/include/meshable/portable_profile.hpp"
#include "../../core/include/meshable/contacts/identity_store.hpp"
#include "../../core/include/meshable/map/map_log.hpp"
#include "../../core/include/meshable/place/way_file.hpp"
#include "idf_maps.hpp"
#include "idf_card_id.hpp"
#include "driver/sdspi_host.h"
#include "sdmmc_cmd.h"
#include "driver/gpio.h"
#include "esp_vfs_fat.h"
#include "esp_random.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <atomic>
#include <type_traits>
#include <cerrno>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace meshable::portable {
// No discovery writes or internal fallback. Rebind only after unmount.
enum class Mount { connected, absent, uncertain };
class SdFiles final : public Media, public map::Files {
    sdmmc_card_t* card_{};
    // v0.1.229: an empty slot is probed every 2 s and ESP-IDF logged each
    // failed probe ("sdmmc_card_init failed (0x107)"), burying the boot log.
    // The SDK's own probe errors are muted; one line is logged per change.
    bool reported_any_{};
    Mount reported_{Mount::absent};
    esp_err_t reported_err_{ESP_OK};
    static void quiet_sdk() {
        static bool done = false;
        if (done) return;
        done = true;
        esp_log_level_set("vfs_fat_sdmmc", ESP_LOG_NONE);
        esp_log_level_set("sdspi_transaction", ESP_LOG_WARN);
    }
    Mount report(Mount m, esp_err_t err) {
        if (!reported_any_ || m != reported_ || (m == Mount::uncertain && err != reported_err_)) {
            reported_any_ = true;
            reported_ = m;
            reported_err_ = err;
            if (m == Mount::connected)
                ESP_LOGI("meshable", "microSD: card ready");
            else if (m == Mount::absent)
                ESP_LOGI("meshable", "microSD: no card; checking again every 2 s");
            else
                ESP_LOGW("meshable", "microSD: card did not mount (0x%x)",
                         static_cast<unsigned>(err));
        }
        return m;
    }
    using Cid = std::array<std::uint8_t, 16>;
    Cid initial_{};
    bool mounted_identity(const Cid& c) const {
        // Compare the SDK identity captured during init with a fresh CMD10.
        // A swap during mount must not bind a new CID to old FAT metadata.
        return native_sd::same_card(card_->cid, c);
    }
    bool identify(Cid& cid) {
        if (!card_) return false;
        sdmmc_command_t cmd{};
        cmd.opcode = 10;
        cmd.flags = SCF_CMD_ADTC | SCF_CMD_READ;
        cmd.data = cid.data();
        cmd.datalen = cmd.buflen = cmd.blklen = cid.size();
        cmd.timeout_ms = 500;
        return sdspi_host_do_transaction(card_->host.slot, &cmd) == ESP_OK && cmd.error == ESP_OK &&
               cmd.response[0] == 0 && (cid.back() & 1u) && cid[0] != 0xff;
    }
    static const char* file(unsigned slot) {
        return slot ? "/card/MSHNOTE1.DAT" : "/card/MSHNOTE0.DAT";
    }

public:
    ProfileId new_id() override {
        ProfileId id{};
        // Collision detection for new card files only. No authentication.
        esp_fill_random(id.data(), id.size());
        return id;
    }
    Mount mount(int cs) {
        sdmmc_host_t host = SDSPI_HOST_DEFAULT();
        host.slot = SPI2_HOST;
        host.max_freq_khz = 10000;
        host.command_timeout_ms = 500;
        sdspi_device_config_t device = SDSPI_DEVICE_CONFIG_DEFAULT();
        device.host_id = SPI2_HOST;
        device.gpio_cs = static_cast<gpio_num_t>(cs);
        esp_vfs_fat_mount_config_t opts{};
        opts.format_if_mount_failed = false;
        // The identity or the messages, a map that is read and one that comes.
        opts.max_files = 4;
        if (card_) return Mount::uncertain;
        quiet_sdk();
        const auto result = esp_vfs_fat_sdspi_mount("/card", &host, &device, &opts, &card_);
        if (result != ESP_OK) {
            card_ = nullptr;
            // The SDK may release CS on an unsuccessful probe.
            gpio_config_t pin{};
            pin.pin_bit_mask = std::uint64_t{1} << cs;
            pin.mode = GPIO_MODE_OUTPUT;
            (void)gpio_set_level(device.gpio_cs, 1);
            (void)gpio_config(&pin);
            return report(result == ESP_ERR_TIMEOUT || result == ESP_ERR_NOT_FOUND
                              ? Mount::absent
                              : Mount::uncertain,
                          result);
        }
        alignas(4) Cid cid{};
        if (!identify(cid) || !mounted_identity(cid)) {
            (void)eject();
            return report(Mount::uncertain, ESP_ERR_INVALID_RESPONSE);
        }
        initial_ = cid;
        return report(Mount::connected, ESP_OK);
    }
    bool format() {
        return same() && esp_vfs_fat_sdcard_format("/card", card_) == ESP_OK && same();
    }
    bool same() override {
        alignas(4) Cid cid{};
        return identify(cid) && cid == initial_;
    }
    Read read(unsigned slot, Record& out) override {
        const int fd = ::open(file(slot), O_RDONLY);
        if (fd < 0) return errno == ENOENT ? Read::missing : Read::error;
        unsigned char extra{};
        out.fill(0);
        const auto n = ::read(fd, out.data(), out.size());
        const bool end = n >= 0 && ::read(fd, &extra, 1) == 0;
        if (::close(fd) != 0 || !end) return Read::error;
        if (n < 8) return Read::short_header;
        if (n == static_cast<ssize_t>(out.size())) return Read::ok;
        // Record the exact short length in the comparison buffer only.
        out[n] = 0xff;
        return Read::torn;
    }
    bool write(unsigned slot, const Record& data, bool create) override {
        // Never truncate a previously verified slot. Update the inactive
        // fixed-size file in place. A new slot must not already exist.
        const int fd = ::open(file(slot), O_WRONLY | (create ? (O_CREAT | O_EXCL) : 0), 0600);
        if (fd < 0) return false;
        const bool ok =
            ::write(fd, data.data(), data.size()) == static_cast<ssize_t>(data.size()) &&
            ::fsync(fd) == 0;
        return ::close(fd) == 0 && ok;
    }
    bool eject() override {
        close();
        close_part();
        if (!card_ || esp_vfs_fat_sdcard_unmount("/card", card_) != ESP_OK) return false;
        card_ = nullptr;
        return true;
    }
    // v0.1.236: the identity, and from v0.1.252 the conversations, two copies
    // each in /card/MESHABLE. Whole-file writes; the other copy stays the last
    // good one.
    enum class File { identity, chats };
    static const char* path(File file, unsigned slot) {
        if (file == File::chats)
            return slot ? "/card/MESHABLE/CHATS1.DAT" : "/card/MESHABLE/CHATS0.DAT";
        return slot ? "/card/MESHABLE/IDENT1.DAT" : "/card/MESHABLE/IDENT0.DAT";
    }
    Read read_file(File file, unsigned slot, std::uint8_t* out, std::size_t capacity,
                   std::size_t& size) {
        size = 0;
        const int fd = ::open(path(file, slot), O_RDONLY);
        if (fd < 0) return errno == ENOENT || errno == ENOTDIR ? Read::missing : Read::error;
        const auto n = ::read(fd, out, capacity);
        unsigned char extra{};
        // Until v0.1.251 an error here counted as a longer, damaged file: one
        // bad read brought back the older copy.
        const auto more = n < 0 ? n : ::read(fd, &extra, 1);
        if (::close(fd) != 0 || more < 0) return Read::error;
        if (more) return Read::torn;  // larger than any file this firmware writes
        size = static_cast<std::size_t>(n);
        return Read::ok;
    }
    bool write_file(File file, unsigned slot, const std::uint8_t* data, std::size_t size) {
        if (::mkdir("/card/MESHABLE", 0777) != 0 && errno != EEXIST) return false;
        const int fd = ::open(path(file, slot), O_WRONLY | O_CREAT | O_TRUNC, 0600);
        if (fd < 0) return false;
        const bool ok = ::write(fd, data, size) == static_cast<ssize_t>(size) && ::fsync(fd) == 0;
        return ::close(fd) == 0 && ok;
    }
    // v0.1.255: maps. A folder is gone through in one go, so it stays open
    // between two calls for the same one.
    bool entry(const char* folder, unsigned index, char* name, std::size_t size,
               bool& is_folder) noexcept override {
        if (!index || !folder_ || index != folder_next_) {
            close_folder();
            char path[map::path_max + 8];
            (void)std::snprintf(path, sizeof path, "/card%s%s", *folder ? "/" : "", folder);
            folder_ = ::opendir(path);
            folder_next_ = 0;
        }
        while (folder_) {
            const auto* e = ::readdir(folder_);
            if (!e) break;
            if (folder_next_++ < index) continue;
            (void)std::snprintf(name, size, "%.*s", static_cast<int>(size - 1), e->d_name);
            is_folder = e->d_type == DT_DIR;
            return true;
        }
        close_folder();
        return false;
    }
    bool open(const char* path) noexcept override {
        close();
        char whole[map::path_max + 40];
        (void)std::snprintf(whole, sizeof whole, "/card/%s", path);
        map_ = ::open(whole, O_RDONLY);
        struct stat about {};
        if (map_ < 0 || ::fstat(map_, &about) != 0 || about.st_size < 0) {
            close();
            return false;
        }
        map_size_ = static_cast<std::uint32_t>(about.st_size);
        return true;
    }
    std::uint32_t size() noexcept override { return map_size_; }
    bool read(std::uint32_t at, void* out, std::size_t n) noexcept override {
        return map_ >= 0 && at <= map_size_ && n <= map_size_ - at &&
               ::lseek(map_, static_cast<off_t>(at), SEEK_SET) == static_cast<off_t>(at) &&
               ::read(map_, out, n) == static_cast<ssize_t>(n);
    }
    void close() noexcept override {
        if (map_ >= 0) (void)::close(map_);
        map_ = -1;
        map_size_ = 0;
        close_folder();
    }
    // v0.1.258: a map that comes in. It is written under another name and gets
    // its own when it is whole; a file that exists is never written over.
    bool begin_part() noexcept override {
        drop_part();
        if (!same() || !folders_of(map::part_file)) return false;
        part_ = ::open(card_path(map::part_file).data(), O_WRONLY | O_CREAT | O_EXCL, 0600);
        return part_ >= 0;
    }
    bool resume_part(std::uint32_t size) noexcept override {
        close_part();
        struct stat about {};
        part_ = ::open(card_path(map::part_file).data(), O_WRONLY | O_APPEND);
        if (part_ >= 0 && ::fstat(part_, &about) == 0 && about.st_size >= 0 &&
            static_cast<std::uint32_t>(about.st_size) == size)
            return true;
        close_part();
        return false;
    }
    bool append(const void* data, std::size_t n) noexcept override {
        return part_ >= 0 && ::write(part_, data, n) == static_cast<ssize_t>(n);
    }
    bool patch(std::uint32_t at, const void* data, std::size_t n) noexcept override {
        struct stat about {};
        return part_ >= 0 && ::fstat(part_, &about) == 0 &&
               std::uint64_t{at} + n <= static_cast<std::uint64_t>(about.st_size) &&
               ::lseek(part_, static_cast<off_t>(at), SEEK_SET) == static_cast<off_t>(at) &&
               ::write(part_, data, n) == static_cast<ssize_t>(n) &&
               ::lseek(part_, 0, SEEK_END) == about.st_size;
    }
    bool end_part() noexcept override {
        if (part_ < 0) return false;
        const bool ok = ::fsync(part_) == 0;
        const int fd = part_;
        part_ = -1;
        return ::close(fd) == 0 && ok;
    }
    bool name_part(const char* path) noexcept override {
        close_part();
        // FAT renames onto nothing only; other file systems would replace it.
        struct stat about {};
        const auto to = card_path(path);
        return same() && folders_of(path) && ::stat(to.data(), &about) != 0 &&
               ::rename(card_path(map::part_file).data(), to.data()) == 0;
    }
    void drop_part() noexcept override {
        close_part();
        (void)::unlink(card_path(map::part_file).data());
    }
    bool remove(const char* path) noexcept override {
        close();
        return same() && ::unlink(card_path(path).data()) == 0;
    }
    // v0.1.260: a small file that grows, the way somebody walks.
    bool make(const char* path, const void* data, std::size_t n) noexcept override {
        if (!same() || !folders_of(path)) return false;
        return put_down(::open(card_path(path).data(), O_WRONLY | O_CREAT | O_TRUNC, 0600), data,
                        n);
    }
    bool put(const char* path, std::uint32_t at, const void* data,
             std::size_t n) noexcept override {
        if (!same()) return false;
        const int fd = ::open(card_path(path).data(), O_WRONLY);
        struct stat about {};
        if (fd >= 0 && (::fstat(fd, &about) != 0 || static_cast<off_t>(at) > about.st_size ||
                        ::lseek(fd, static_cast<off_t>(at), SEEK_SET) != static_cast<off_t>(at))) {
            (void)::close(fd);
            return false;
        }
        return put_down(fd, data, n);
    }
    bool rename(const char* from, const char* to) noexcept override {
        struct stat about {};
        const auto new_name = card_path(to);
        return same() && ::stat(new_name.data(), &about) != 0 &&
               ::rename(card_path(from).data(), new_name.data()) == 0;
    }
    bool room(std::uint64_t& bytes) noexcept override {
        std::uint64_t all = 0;
        return esp_vfs_fat_info("/card", &all, &bytes) == ESP_OK;
    }
    // The number its maker gave it, folded.
    std::uint64_t card() noexcept override {
        std::uint64_t h = 14695981039346656037ull;
        for (const auto b : initial_)
            h = (h ^ b) * 1099511628211ull;
        return card_ ? h | 1u : 0;
    }

private:
    static std::array<char, map::path_max + 8> card_path(const char* path) noexcept {
        std::array<char, map::path_max + 8> out{};
        (void)std::snprintf(out.data(), out.size(), "/card/%s", path);
        return out;
    }
    // The folders a file is in, made where they are missing.
    static bool folders_of(const char* path) noexcept {
        auto folder = card_path(path);
        for (char* c = folder.data() + std::strlen("/card/"); *c; ++c) {
            if (*c != '/') continue;
            *c = 0;
            if (::mkdir(folder.data(), 0777) != 0 && errno != EEXIST) return false;
            *c = '/';
        }
        return true;
    }
    // All of it, on the card and not only in the driver's memory.
    static bool put_down(int fd, const void* data, std::size_t n) noexcept {
        if (fd < 0) return false;
        const bool ok = ::write(fd, data, n) == static_cast<ssize_t>(n) && ::fsync(fd) == 0;
        return ::close(fd) == 0 && ok;
    }
    void close_part() noexcept {
        if (part_ >= 0) (void)::close(part_);
        part_ = -1;
    }
    void close_folder() noexcept {
        if (folder_) (void)::closedir(folder_);
        folder_ = nullptr;
    }
    int map_{-1}, part_{-1};
    std::uint32_t map_size_{};
    DIR* folder_{};
    unsigned folder_next_{};
};

// Exactly one outstanding request. The UI owns the book and never waits on
// FAT writes. Release/acquire of job_ transfers ownership of the snapshot.
template <class Disk>
class CardService {
    enum class Job {
        uncertain,
        clear,
        idle,
        mount,
        format,
        write,
        check,
        saved,
        checked,
        inserted,
        detached,
        error,
        stop,
        id_write,
        id_saved,
        id_error,
        chats_write,
        chats_saved,
        chats_error,
        map_draw,
        map_done,
        share_work,
        share_done,
        street_work,
        street_done,
        copy_work,
        copy_done,
        way_work,
        way_done,
        guest,       // another card is in while a map is copied to it
        look_again,  // our own is back: is it still as it was?
        returned,
        leave_guest
    };
    Disk files_;
    Journal journal_{files_};
    Profile snapshot_{};
    std::atomic<Job> job_{Job::idle};
    bool unavailable_{}, uncertain_{}, started_{}, present_{}, removing_{}, retry_mount_{},
        boundary_{};
    int cs_{};
    Read loaded_{Read::missing};
    std::uint64_t checked_{};
    // v0.1.236: the identity on the card. One buffer, owned by whoever holds
    // job_ (the worker fills it on insertion and writes it on id_write).
    using CardRead = contacts::IdentityStore::CardRead;
    contacts::IdentityStore* identity_{};
    map::Viewer* viewer_{};         // v0.1.255: draws maps from the card, one tile a job
    map::Share* share_{};           // v0.1.258: passes them on
    map::Copy* copy_{};             // and copies one to another card
    map::StreetLoader* streets_{};  // v0.1.259: fetches the streets around places
    map::Passing* pass_{};
    places::WayKeeper* ways_{};  // v0.1.260: writes down where its owner walks
    map::MapLog* log_{};
    std::uint32_t drew_ms_{};  // the task's until its job is done, like the viewer
    // The other card is in, or none, while a map is copied: nothing but that
    // map is read or written, and the identity stays the one it was.
    bool away_{}, guest_in_{};
    std::uint64_t guest_{};
    std::array<std::uint8_t, contacts::identity_file::file_max> id_buf_{};
    std::size_t id_len_{};
    CardRead id_read_{CardRead::empty};
    std::uint32_t id_serial_{}, id_gen_{};
    std::uint64_t id_retry_{};
    // v0.1.252: the conversations on the card, likewise.
    using File = typename Disk::File;
    std::array<std::uint8_t, contacts::chat_file::file_max> chats_buf_{};
    std::size_t chats_len_{};
    bool chats_usable_{};
    std::uint32_t chats_serial_{}, chats_gen_{};
    std::uint64_t chats_next_{};
    // A read error is not damage: giving up on the newer copy after one bad
    // read would bring back the older identity, and the next save would
    // replace the newer one. Tried three times (v0.1.243).
    template <std::size_t N>
    Read read_copy(File file, unsigned slot, std::array<std::uint8_t, N>& out, std::size_t& n) {
        auto r = Read::error;
        for (int i = 0; i < 3 && r == Read::error; ++i)
            r = files_.read_file(file, slot, out.data(), out.size(), n);
        return r;
    }
    // The newer whole copy of the conversations into chats_buf_. A card where
    // one cannot be read, or is in a newer format, keeps what it has: it is
    // then used without conversations.
    void read_chats() {
        using contacts::card_file::Check;
        int best = -1;
        std::uint32_t best_gen = 0;
        chats_len_ = 0;
        chats_usable_ = false;
        for (unsigned slot = 0; slot < 2; ++slot) {
            const auto r = read_copy(File::chats, slot, chats_buf_, chats_len_);
            if (r == Read::missing) continue;
            if (r == Read::error) return;
            // Longer than any this firmware writes: newer if it says so, else damaged.
            const auto& b = chats_buf_;
            if (r == Read::torn && b[4] > contacts::chat_file::kind.version &&
                std::memcmp(b.data(), contacts::chat_file::kind.magic, 4) == 0)
                return;
            const auto file = check_chats();
            if (file.state == Check::newer) return;
            if (file.state == Check::ok && (best < 0 || file.generation > best_gen)) {
                best = static_cast<int>(slot);
                best_gen = file.generation;
            }
        }
        chats_usable_ = best < 0 || read_copy(File::chats, static_cast<unsigned>(best), chats_buf_,
                                              chats_len_) == Read::ok;
        if (best < 0) chats_len_ = 0;
    }
    contacts::card_file::File check_chats() const {
        return contacts::card_file::read(contacts::chat_file::kind, chats_buf_.data(), chats_len_);
    }
    CardRead read_identity() {
        int best = -1;
        bool any = false;
        std::uint32_t best_gen = 0;
        for (unsigned slot = 0; slot < 2; ++slot) {
            std::size_t n = 0;
            const auto r = read_copy(File::identity, slot, id_buf_, n);
            if (r == Read::missing) continue;
            any = true;
            std::uint32_t g = 0;
            const std::uint8_t* p = nullptr;
            std::size_t l = 0;
            if (r == Read::ok && contacts::identity_file::check(id_buf_.data(), n, g, p, l) &&
                (best < 0 || g > best_gen)) {
                best = static_cast<int>(slot);
                best_gen = g;
            }
        }
        id_len_ = 0;
        if (best < 0) return any ? CardRead::unreadable : CardRead::empty;
        std::size_t n = 0;
        if (read_copy(File::identity, static_cast<unsigned>(best), id_buf_, n) != Read::ok)
            return CardRead::unreadable;
        id_len_ = n;
        return CardRead::ok;
    }
    void maps_in() {
        if (viewer_) viewer_->card_in();
        if (share_) share_->card_in();
        if (streets_) streets_->card_in();
        if (ways_) ways_->card_in();
    }
    void maps_out() {
        if (viewer_) viewer_->card_out();
        if (share_) share_->card_out();
        if (streets_) streets_->card_out();
        if (ways_) ways_->card_out();
    }
    void identity_in() {
        maps_in();
        if (!identity_) return;
        std::uint32_t g = 0;
        const std::uint8_t* p = nullptr;
        std::size_t l = 0;
        auto r = id_read_;
        if (r == CardRead::ok && !contacts::identity_file::check(id_buf_.data(), id_len_, g, p, l))
            r = CardRead::unreadable;
        identity_->card_in(r, p, l, g, chats_usable_, check_chats());
    }
    void identity_out() {
        maps_out();
        away_ = guest_in_ = false;
        if (identity_) identity_->card_out();
    }
    bool copying() const { return copy_ && copy_->guests(); }
    // Whether the own card came back as it went. Another device may have used
    // it in between: then it is a card like any other that goes in.
    bool unchanged() const {
        std::uint32_t g = 0;
        const std::uint8_t* p = nullptr;
        std::size_t l = 0;
        if (!identity_) return true;
        if (id_read_ == CardRead::empty) return identity_->unwritten();
        return id_read_ == CardRead::ok &&
               contacts::identity_file::check(id_buf_.data(), id_len_, g, p, l) &&
               identity_->is_as_written(g, check_chats().generation);
    }
    static void worker(void* ctx) {
        auto& self = *static_cast<CardService*>(ctx);
        while (self.job_.load() != Job::stop) {
            self.run_one();
            vTaskDelay(pdMS_TO_TICKS(20) + 1);
        }
        vTaskDelete(nullptr);
    }
    Job probe() {
        const auto result = files_.mount(cs_);
        if (result == Mount::absent) return Job::checked;
        if (result != Mount::connected) return Job::uncertain;
        if (away_) {
            guest_ = files_card();
            return Job::guest;
        }
        read_all();
        return Job::inserted;
    }
    std::uint64_t files_card() {
        if constexpr (std::is_base_of_v<map::Files, Disk>) return files_.card();
        return 0;
    }
    void read_all() {
        loaded_ = journal_.load(snapshot_);
        id_read_ = identity_ ? read_identity() : CardRead::empty;
        if (identity_) read_chats();
    }
    Job detach() {
        // All files are closed between operations. Never flush a pending
        // logical edit onto replacement media or reuse a prior mount.
        snapshot_ = {};
        journal_.clear();
        return files_.eject() ? Job::detached : Job::stop;
    }

    // A message and its receipt, or a burst on a channel, become one write.
    static constexpr std::uint64_t chats_pause_ms = 1000;

public:
    Notebook book{};
    Notebook::Rows rows{};
    // v0.1.236: the app's identity store; attach before start().
    void attach_identity(contacts::IdentityStore* store) { identity_ = store; }
    void attach_viewer(map::Viewer* viewer) { viewer_ = viewer; }
    // The work for maps, and the log of it, which only the main loop writes.
    void attach_maps(map::Passing* pass, map::MapLog* log = nullptr) {
        pass_ = pass;
        share_ = &pass->share;
        copy_ = &pass->copy;
        streets_ = &pass->streets;
        log_ = log;
    }
    void attach_ways(places::WayKeeper* ways) { ways_ = ways; }
    bool start(int cs) {
        if (started_ || unavailable_) return false;
        cs_ = cs;
        const auto initial = probe();
        const bool found = initial == Job::inserted;
        if (xTaskCreate(worker, "mesh_sd", 8192, this, 1, nullptr) != pdPASS) {
            if (found) (void)files_.eject();
            snapshot_ = {};
            journal_.clear();
            unavailable_ = true;
            // Never fall through to local RAM behind a detected profile.
            if (initial != Job::checked) {
                present_ = true;
                book.offline();
            }
            return false;
        }
        started_ = true;
        if (initial == Job::uncertain) {
            present_ = uncertain_ = removing_ = true;
            book.fail();
        }
        if (found) {
            present_ = true;
            book.open(loaded_, snapshot_, journal_.recovered(), journal_.read_only());
            identity_in();
        }
        return found;
    }
    void stop() { job_.store(Job::stop); }
    // The device is about to be switched off (v0.1.267): what waits for a better
    // moment is written now; settled() says when the card has it all.
    void hurry() {
        book.hurry();
        chats_next_ = 0;
        if (ways_) ways_->hurry();
    }
    bool settled() const {
        if (!present_) return true;
        return job_.load() == Job::idle && !book.unsaved() &&
               !(identity_ && identity_->writing()) &&
               !(ways_ && ways_->card() == places::WayKeeper::Card::behind);
    }
    bool started() const { return started_; }
    bool unavailable() const { return unavailable_; }
    bool present() const { return present_; }
    bool boundary() const { return boundary_; }
    // Storage task entry, also stepped deterministically by host tests.
    void run_one() {
        auto j = job_.load();
        Job done;
        if (j == Job::clear) {
            journal_.clear();
            snapshot_ = {};
            done = Job::checked;
        } else if (j == Job::mount)
            done = probe();
        else if (j == Job::format) {
            Profile unused{};
            const auto id = files_.new_id();
            const bool ok = id != ProfileId{} && Journal::representable(snapshot_) &&
                            journal_.load(unused) == Read::missing && files_.same() &&
                            job_.load() == Job::format && files_.format() &&
                            job_.load() == Job::format && journal_.load(unused) == Read::missing &&
                            journal_.save(snapshot_, &id);
            done = ok ? Job::saved : (files_.same() ? Job::error : detach());
        } else if (j == Job::write)
            done = journal_.save(snapshot_) ? Job::saved : (files_.same() ? Job::error : detach());
        else if (j == Job::id_write) {
            // Generation N goes to copy N % 2; never onto a replacement card.
            const bool ok = files_.same() && files_.write_file(File::identity, id_gen_ & 1u,
                                                               id_buf_.data(), id_len_);
            done = ok ? Job::id_saved : (files_.same() ? Job::id_error : detach());
        } else if (j == Job::chats_write) {
            const bool ok = files_.same() && files_.write_file(File::chats, chats_gen_ & 1u,
                                                               chats_buf_.data(), chats_len_);
            done = ok ? Job::chats_saved : (files_.same() ? Job::chats_error : detach());
        } else if (j == Job::map_draw) {
            const auto from = esp_timer_get_time();
            if constexpr (std::is_base_of_v<map::Files, Disk>) native_maps::work(*viewer_, files_);
            drew_ms_ = static_cast<std::uint32_t>((esp_timer_get_time() - from) / 1000);
            done = Job::map_done;
        } else if (j == Job::share_work) {
            if constexpr (std::is_base_of_v<map::Files, Disk>) native_maps::work(*share_, files_);
            done = Job::share_done;
        } else if (j == Job::street_work) {
            if constexpr (std::is_base_of_v<map::Files, Disk>) native_maps::work(*streets_, files_);
            done = Job::street_done;
        } else if (j == Job::copy_work) {
            if constexpr (std::is_base_of_v<map::Files, Disk>) native_maps::work(*copy_, files_);
            done = Job::copy_done;
        } else if (j == Job::way_work) {
            if constexpr (std::is_base_of_v<map::Files, Disk>) ways_->work(files_);
            done = Job::way_done;
        } else if (j == Job::look_again) {
            read_all();
            done = Job::returned;
        } else if (j == Job::leave_guest) {
            done = detach();
        } else if (j == Job::check) {
            // One failed command is insufficient reason to discard dirty RAM.
            done = (files_.same() || files_.same()) ? Job::checked : detach();
        } else
            return;
        job_.compare_exchange_strong(j, done);
    }
    bool poll(std::uint64_t now) {
        boundary_ = false;
        if (!started_) return false;
        const auto state = job_.load();
        bool redraw = book.expire(now);
        if (log_ && viewer_) log_->step(pass_->mover, *viewer_, now);
        switch (state) {
            case Job::stop:
                identity_out();
                if (!unavailable_) {
                    unavailable_ = true;
                    book.offline();
                    rows = {};
                    return true;
                }
                return false;
            case Job::uncertain:
                if (copying()) {  // a card this device cannot read, or a bad contact
                    checked_ = now;
                    job_.store(Job::idle);
                    return redraw;
                }
                identity_out();
                boundary_ = !uncertain_;
                uncertain_ = present_ = removing_ = true;
                retry_mount_ = false;
                checked_ = now;
                book.fail();
                rows = {};
                job_.store(Job::idle);
                return true;
            case Job::detached:
                if (copying()) {
                    // Expected: the cards are being changed. Everything about
                    // the own one stays as it is until it is back.
                    maps_out();
                    copy_->card_out();
                    away_ = removing_ = true;
                    guest_in_ = false;
                    checked_ = now;
                    job_.store(Job::idle);
                    return true;
                }
                if (copy_) copy_->card_out();
                // Keep the local UI suspended through a rapid profile swap.
                // Require a fresh empty probe before handing input back.
                identity_out();
                boundary_ = true;
                removing_ = true;
                retry_mount_ = false;
                book.check_removal();
                rows = {};
                checked_ = now;
                job_.store(Job::mount);
                return true;
            case Job::inserted:
                boundary_ = true;
                uncertain_ = removing_ = false;
                present_ = true;
                book.open(loaded_, snapshot_, journal_.recovered(), journal_.read_only());
                checked_ = now;
                redraw = true;
                identity_in();
                break;
            case Job::guest:
                // Broken off meanwhile: it has to be taken for what it is.
                if (!copying()) {
                    away_ = false;
                    job_.store(Job::leave_guest);
                    return true;
                }
                removing_ = false;
                checked_ = now;
                redraw = true;
                if (copy_->card_in(guest_)) {
                    away_ = false;
                    job_.store(Job::look_again);
                    return true;
                }
                guest_in_ = true;
                break;
            case Job::returned:
                uncertain_ = removing_ = false;
                present_ = true;
                book.open(loaded_, snapshot_, journal_.recovered(), journal_.read_only());
                checked_ = now;
                redraw = true;
                if (unchanged()) {
                    maps_in();
                } else {
                    boundary_ = true;
                    identity_out();
                    identity_in();
                }
                break;
            case Job::error:
                book.write_failed();
                redraw = true;
                break;
            case Job::saved:
                book.saved();
                redraw = true;
                break;
            case Job::id_saved:
                if (identity_) identity_->written(id_serial_, id_gen_, true);
                break;
            case Job::id_error:
                // Tried again with the same copy after 2 s.
                if (identity_) identity_->written(id_serial_, id_gen_, false);
                id_retry_ = now + 2000;
                break;
            case Job::chats_saved:
            case Job::chats_error:
                if (identity_)
                    identity_->chats_written(chats_serial_, chats_gen_, state == Job::chats_saved);
                chats_next_ = now + (state == Job::chats_saved ? chats_pause_ms : 2000);
                break;
            case Job::map_done:
                viewer_->done();
                if (log_) log_->drew(drew_ms_);
                redraw = true;
                break;
            case Job::share_done:
                share_->done();
                break;
            case Job::street_done:
                streets_->done();
                break;
            case Job::copy_done:
                copy_->done();
                redraw = true;
                break;
            case Job::way_done:
                ways_->done();
                break;
            case Job::checked:
                if (removing_ && copying()) {
                    checked_ = now;  // no card yet
                    break;
                }
                if (removing_) {
                    // A transient filesystem error must not expose local RAM.
                    if (!retry_mount_) {
                        retry_mount_ = true;
                        checked_ = now;
                        job_.store(Job::idle);
                        return false;
                    }
                    identity_out();
                    boundary_ = true;
                    uncertain_ = removing_ = false;
                    present_ = false;
                    book = {};
                    rows = {};
                    checked_ = now;
                    redraw = true;
                }
                break;
            case Job::idle:
                break;
            default:
                return redraw;
        }
        Job next = Job::idle;
        if (copy_ && copy_->take_leaving() && away_) {
            // Given up with another card in, or none. What is in is looked at
            // as if it went in now.
            boundary_ = true;
            const bool guest = guest_in_;
            identity_out();
            if (guest) {
                job_.store(Job::leave_guest);
                return true;
            }
        }
        if (removing_) {
            if (now - checked_ >= (copying() ? 700u : retry_mount_ ? 250u : 1500u))
                next = Job::mount;
        } else if (guest_in_) {
            if (now - checked_ >= 400u) {
                checked_ = now;
                next = Job::check;
            } else if (copy_->take()) {
                next = Job::copy_work;
            }
        } else if (present_ && book.snapshot(now, snapshot_))
            next = book.formatting() ? Job::format : Job::write;
        else if (present_ && identity_ && now >= id_retry_ &&
                 identity_->take_write(id_buf_.data(), id_buf_.size(), id_len_, id_serial_,
                                       id_gen_))
            next = Job::id_write;
        else if (present_ && identity_ && now >= chats_next_ &&
                 identity_->take_chats(chats_buf_.data(), chats_buf_.size(), chats_len_,
                                       chats_serial_, chats_gen_))
            next = Job::chats_write;
        else if (present_ && book.leaving() &&
                 !(identity_ && (identity_->dirty() || identity_->chats_dirty()))) {
            // No open file and no pending operation. Only read CID until
            // removal so the same card cannot immediately reopen itself.
            book.removed();
            maps_out();
            rows = {};
            redraw = true;
            // No disk I/O left. Clear the worker copies without unmounting.
            job_.store(Job::clear);
            return true;
        } else if (now - checked_ >= (present_ ? 400u : 2000u)) {
            checked_ = now;
            next = present_ ? Job::check : Job::mount;
        } else if (present_ && ways_ && ways_->take(now)) {
            next = Job::way_work;  // before pictures: it is to be there after a flat battery
        } else if (present_ && viewer_ && viewer_->take()) {
            next = Job::map_draw;  // when nothing has to be saved
        } else if (present_ && copy_ && copy_->take()) {
            next = Job::copy_work;
        } else if (present_ && share_ && share_->take(now)) {
            next = Job::share_work;  // before the next: it clears up what was left
        } else if (present_ && streets_ && streets_->take(now)) {
            next = Job::street_work;
        }
        if (next != state) job_.store(next);
        return redraw;
    }
};
using Service = CardService<SdFiles>;
}  // namespace meshable::portable
