#pragma once
#include <cstdint>
#include <optional>
#include <string_view>
namespace meshable::pager_storage {
// Classification must come from a reviewed media owner, never from a generic
// mount failure or a corrupt Meshable journal. No filesystem calls here.
enum class MediaKind {
    absent,
    unknown,
    io_error,
    supported,
    unformatted,
    unsupported,
    corrupt_state
};
struct MediaObservation {
    MediaKind kind{MediaKind::unknown};
    std::uint64_t lease{};  // nonzero, changed on removal/reinsertion or ownership loss
};
constexpr bool initialization_offered(MediaObservation m) noexcept {
    return m.lease != 0 && (m.kind == MediaKind::unformatted || m.kind == MediaKind::unsupported);
}
class InitializeOffer {
public:
    void observe(MediaObservation m) noexcept {
        if (m.kind != media_.kind || m.lease != media_.lease) armed_ = false;
        media_ = m;
    }
    bool offered() const noexcept { return initialization_offered(media_); }
    bool armed() const noexcept { return armed_; }
    bool review() noexcept {
        armed_ = offered();
        return armed_;
    }
    void cancel() noexcept { armed_ = false; }
    // Separate explicit confirmation; consumes even failed attempts. Caller
    // must be awake and have an exclusive, quiescent media lease. This is a
    // request only, not an authorization to format physical hardware.
    std::optional<std::uint64_t> confirm(std::string_view phrase, MediaObservation current,
                                         bool awake, bool exclusive_ready) noexcept {
        const bool reviewed = armed_;
        armed_ = false;
        const bool same = current.lease == media_.lease && current.kind == media_.kind;
        observe(current);
        if (!reviewed || !same || !offered() || !awake || !exclusive_ready || phrase != "ERASE SD")
            return {};
        return media_.lease;
    }

private:
    MediaObservation media_{};
    bool armed_{};
};
}  // namespace meshable::pager_storage
