#pragma once
// A card with maps on it, for host tests: files and folders in memory, with
// the troubles a real one has.
#include "meshable/map/files.hpp"
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace sim {

class MapCard final : public meshable::map::Files {
public:
    std::map<std::string, std::vector<std::uint8_t>> files;
    std::vector<std::string> read_paths;  // what was opened, in order
    bool broken{};                        // every read fails
    std::size_t break_after{static_cast<std::size_t>(-1)};
    std::size_t reads{};

    template <std::size_t N>
    void put(const std::string& path, const unsigned char (&data)[N]) {
        files[path].assign(data, data + N);
    }
    bool entry(const char* folder, unsigned index, char* name, std::size_t size,
               bool& is_folder) noexcept override {
        const std::string top = *folder ? std::string(folder) + "/" : "";
        std::map<std::string, bool> found;
        for (const auto& f : files) {
            if (f.first.compare(0, top.size(), top) != 0) continue;
            const auto rest = f.first.substr(top.size());
            const auto slash = rest.find('/');
            found[rest.substr(0, slash)] = slash != std::string::npos;
        }
        for (const auto& f : found)
            if (index-- == 0) {
                (void)std::snprintf(name, size, "%s", f.first.c_str());
                is_folder = f.second;
                return true;
            }
        return false;
    }
    bool open(const char* path) noexcept override {
        read_paths.emplace_back(path);
        const auto f = files.find(path);
        open_ = f == files.end() ? nullptr : &f->second;
        return open_ != nullptr;
    }
    std::uint32_t size() noexcept override {
        return open_ ? static_cast<std::uint32_t>(open_->size()) : 0;
    }
    bool read(std::uint32_t at, void* out, std::size_t n) noexcept override {
        if (++reads > break_after) broken = true;
        if (broken || !open_ || at > open_->size() || n > open_->size() - at) return false;
        std::memcpy(out, open_->data() + at, n);
        return true;
    }
    void close() noexcept override { open_ = nullptr; }
    bool closed() const { return !open_; }

    // ---- maps that come in (v0.1.258) ----
    std::uint64_t free{std::uint64_t{1} << 34}, id{77};
    bool knows_room{true}, read_only{};
    std::size_t write_after{static_cast<std::size_t>(-1)};  // then no write works
    std::size_t writes{};
    bool writing() const { return writing_; }
    bool has_part() const { return files.count(meshable::map::part_file) != 0; }

    bool begin_part() noexcept override {
        drop_part();
        if (read_only) return false;
        files[meshable::map::part_file];
        return writing_ = true;
    }
    bool resume_part(std::uint32_t size) noexcept override {
        return writing_ = has_part() && files[meshable::map::part_file].size() == size;
    }
    bool append(const void* data, std::size_t n) noexcept override {
        if (!writing_ || ++writes > write_after || n > free) return false;
        free -= n;
        const auto* b = static_cast<const std::uint8_t*>(data);
        auto& f = files[meshable::map::part_file];
        f.insert(f.end(), b, b + n);
        return true;
    }
    bool end_part() noexcept override {
        const bool ok = writing_;
        writing_ = false;
        return ok;
    }
    bool name_part(const char* path) noexcept override {
        if (!has_part() || files.count(path)) return false;
        files[path] = files[meshable::map::part_file];
        files.erase(meshable::map::part_file);
        return true;
    }
    void drop_part() noexcept override {
        writing_ = false;
        files.erase(meshable::map::part_file);
    }
    bool remove(const char* path) noexcept override { return files.erase(path) != 0; }
    bool room(std::uint64_t& bytes) noexcept override {
        bytes = free;
        return knows_room;
    }
    std::uint64_t card() noexcept override { return id; }

private:
    bool writing_{};
    const std::vector<std::uint8_t>* open_{};
};

}  // namespace sim
