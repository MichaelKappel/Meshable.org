#pragma once
// The tracker as a drive on a computer's USB (v0.1.264): a small FAT16 disk that
// can only be read, with every route as a GPX file, made sector by sector while
// the computer asks. What is on it is what was there when the cable went in.
#include "route_file.hpp"

namespace meshable::tracker {

class RouteDrive {
public:
    static constexpr std::size_t sector = 512, files_max = 200;
    static constexpr std::uint32_t cluster_sectors = 4, clusters = 16000, fat_sectors = 63,
                                   root_entries = 512, root_sectors = root_entries * 32 / sector,
                                   data_from = 1 + 2 * fat_sectors + root_sectors,
                                   sectors = data_from + clusters * cluster_sectors;
    static constexpr const char* readme =
        "This is your Meshable tracker.\r\n\r\n"
        "Every GPX file is a route it has kept, named by the month, day, hour and\r\n"
        "minute it began, in UTC. Open one at https://meshable.org/files, which\r\n"
        "reads it on your computer and sends it nowhere, or in any map program.\r\n\r\n"
        "Nothing can be changed or deleted here. Your Pager or T-Deck Plus can do\r\n"
        "that: Contacts, your tracker, Set it up.\r\n";
    static std::uint32_t readme_size() noexcept {
        return static_cast<std::uint32_t>(std::strlen(readme));
    }

    void open(const PlaceLog& log) noexcept {
        size_ = 0;
        std::uint32_t at = 2 + clusters_of(readme_size());
        routes_of(log, [&](const Route& r, std::size_t first, std::size_t end) noexcept {
            File f{};
            f.first = static_cast<std::uint32_t>(first);
            f.end = static_cast<std::uint32_t>(end);
            f.when = r.id;
            f.cluster = static_cast<std::uint16_t>(at);
            const auto n = clusters_of(text(log, f).bytes());
            if (at + n > clusters + 2) return false;
            at += n;
            files_[size_++] = f;
            return size_ < files_max;
        });
        next_free_ = at;
        log_ = &log;
        oldest_ = log.size() ? log[0].when : 0;
    }
    std::size_t files() const noexcept { return size_; }
    // A full log has let its oldest places go since: what is on the drive has
    // changed, and it must be opened again.
    bool stale() const noexcept { return size_ && (*log_)[0].when != oldest_; }

    void read(std::uint32_t lba, std::uint8_t (&out)[sector]) const noexcept {
        std::memset(out, 0, sizeof out);
        if (!lba) return boot(out);
        if (lba < 1 + 2 * fat_sectors) return table((lba - 1) % fat_sectors, out);
        if (lba < data_from) return folder(lba - 1 - 2 * fat_sectors, out);
        if (lba < sectors) data(lba - data_from, out);
    }

private:
    struct File {
        std::uint32_t first{}, end{}, when{};
        std::uint16_t cluster{};
    };
    static constexpr std::uint32_t cluster_bytes = cluster_sectors * 512;
    static constexpr std::uint32_t clusters_of(std::uint32_t bytes) noexcept {
        return (bytes + cluster_bytes - 1) / cluster_bytes;
    }
    static RouteText text(const PlaceLog& log, const File& f) noexcept {
        const auto m = clocks::moment_of(f.when);
        char name[32];
        (void)std::snprintf(name, sizeof name, "%04d-%02u-%02u %02u%02u UTC",
                            static_cast<int>(m.date.year % 10000), m.date.month % 100,
                            m.date.day % 100, m.hour % 100, m.minute % 100);
        return RouteText(log, f.first, f.end, name);
    }
    static void put16(std::uint8_t* p, std::uint32_t v) noexcept {
        p[0] = static_cast<std::uint8_t>(v);
        p[1] = static_cast<std::uint8_t>(v >> 8);
    }
    static void boot(std::uint8_t (&b)[sector]) noexcept {
        std::memcpy(b, "\xEB\x3C\x90MESHABLE", 11);
        put16(b + 11, sector);
        b[13] = cluster_sectors;
        put16(b + 14, 1);
        b[16] = 2;
        put16(b + 17, root_entries);
        put16(b + 19, sectors < 65536 ? sectors : 0);
        b[21] = 0xf8;
        put16(b + 22, fat_sectors);
        put16(b + 24, 63);
        put16(b + 26, 255);
        base::put_little32(b + 32, sectors < 65536 ? 0 : sectors);
        b[36] = 0x80;
        b[38] = 0x29;
        base::put_little32(b + 39, 0x4D455348);
        std::memcpy(b + 43, "MESHABLE   FAT16   ", 19);
        b[510] = 0x55;
        b[511] = 0xaa;
    }
    // Each file is one chain, one after the other.
    std::uint32_t follows(std::uint32_t c) const noexcept {
        if (c == 0) return 0xfff8;
        if (c == 1) return 0xffff;
        if (c >= next_free_) return 0;
        // The first file that begins behind it ends the one it is in.
        const auto begins = [&](std::uint32_t at) noexcept {
            std::size_t lo = 0, hi = size_;
            while (lo < hi) {
                const auto mid = (lo + hi) / 2;
                if (files_[mid].cluster < at)
                    lo = mid + 1;
                else
                    hi = mid;
            }
            return lo < size_ && files_[lo].cluster == at;
        };
        return c + 1 == next_free_ || begins(c + 1) ? 0xffff : c + 1;
    }
    void table(std::uint32_t i, std::uint8_t (&b)[sector]) const noexcept {
        for (std::uint32_t k = 0; k < 256; ++k)
            put16(b + k * 2, follows(i * 256 + k));
    }
    static void entry(std::uint8_t* p, const char* name, std::uint8_t kind, std::uint32_t when,
                      std::uint32_t cluster, std::uint32_t bytes) noexcept {
        std::memcpy(p, name, 11);
        p[11] = kind;
        const auto m = clocks::moment_of(when);
        const auto time = m.hour << 11 | m.minute << 5 | m.second / 2,
                   date = static_cast<unsigned>(m.date.year - 1980) << 9 | m.date.month << 5 |
                          m.date.day;
        for (const int at : {14, 22}) {
            put16(p + at, time);
            put16(p + at + 2, date);
        }
        put16(p + 18, date);
        put16(p + 26, cluster);
        base::put_little32(p + 28, bytes);
    }
    void folder(std::uint32_t i, std::uint8_t (&b)[sector]) const noexcept {
        constexpr std::size_t each = sector / 32;
        const std::uint32_t newest = size_ ? files_[0].when : places::path_text::epoch;
        for (std::size_t k = 0; k < each; ++k) {
            const auto n = i * each + k;
            auto* p = b + k * 32;
            if (n == 0) {
                entry(p, "MESHABLE   ", 0x08, newest, 0, 0);
            } else if (n == 1) {
                entry(p, "README  TXT", 0x01, newest, 2, readme_size());
            } else if (n - 2 < size_) {
                const auto& f = files_[n - 2];
                char name[12];
                name_of(n - 2, name);
                entry(p, name, 0x01, f.when, f.cluster, text(*log_, f).bytes());
            }
        }
    }
    // Month, day, hour and minute. Two of one minute, or of another year, differ
    // in the ending: GPX, GP2, ...
    void name_of(std::size_t i, char (&out)[12]) const noexcept {
        const auto key = [](std::uint32_t when) noexcept {
            const auto m = clocks::moment_of(when);
            return ((m.date.month * 100u + m.date.day) * 100u + m.hour) * 100u + m.minute;
        };
        const auto own = key(files_[i].when);
        unsigned same = 0;
        for (std::size_t k = 0; k < i; ++k)
            same += key(files_[k].when) == own;
        (void)std::snprintf(out, sizeof out, "%08lu", static_cast<unsigned long>(own));
        std::memcpy(out + 8, "GPX", 4);
        if (same) out[10] = static_cast<char>('1' + (same < 9 ? same : 9 - 1));
    }
    void data(std::uint32_t at, std::uint8_t (&b)[sector]) const noexcept {
        const auto cluster = at / cluster_sectors + 2;
        const auto within = [&](std::uint32_t from) noexcept {
            return (cluster - from) * cluster_bytes + at % cluster_sectors * 512;
        };
        const auto words = readme_size();
        if (!size_ || cluster < files_[0].cluster) {
            const auto from = within(2);
            if (from < words)
                std::memcpy(b, readme + from, words - from < sector ? words - from : sector);
            return;
        }
        std::size_t lo = 0, hi = size_;
        while (hi - lo > 1) {
            const auto mid = (lo + hi) / 2;
            (files_[mid].cluster <= cluster ? lo : hi) = mid;
        }
        const auto t = text(*log_, files_[lo]);
        const auto from = within(files_[lo].cluster);
        if (from < t.bytes())
            (void)t.read(from, b, t.bytes() - from < sector ? t.bytes() - from : sector);
    }
    const PlaceLog* log_{};
    std::array<File, files_max> files_{};
    std::size_t size_{};
    std::uint32_t next_free_{2}, oldest_{};
};

}  // namespace meshable::tracker
