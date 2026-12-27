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

private:
    const std::vector<std::uint8_t>* open_{};
};

}  // namespace sim
