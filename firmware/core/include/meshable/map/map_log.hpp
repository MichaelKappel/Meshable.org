#pragma once
// What the map work did, a line at a time for the boot log (v0.1.259), so that a
// report from a device answers with numbers: how long a download took, where it
// stopped, how long a picture takes. Never which place, which map or whose Wi-Fi:
// people paste this log where others read it.
#include "mover.hpp"

namespace meshable::map {

class MapLog {
public:
    // Writes a line down.
    using Say = void (*)(const char* line);
    explicit MapLog(Say say) noexcept : say_(say) {}
    // One job of the card's task that drew.
    void drew(std::uint32_t ms) noexcept {
        ++jobs_;
        work_ += ms;
        longest_ = std::max(longest_, ms);
    }
    // Every loop.
    void step(const Mover& m, const Viewer& v, std::uint64_t now) noexcept {
        pictures(v, now);
        if (m.stage() == stage_) return;
        const auto before = stage_;
        stage_ = m.stage();
        char line[120];
        if (stage_ == Stage::waiting || before == Stage::idle) began_ = now;
        // What has just ended, with how much came and how long it took.
        if (stage_ == Stage::pausing) {
            (void)std::snprintf(line, sizeof line, "Maps: a break while %s: %s, goes on by itself",
                                word(before), word(m.why()));
            say_(line);
        } else if (before == Stage::joining && stage_ != Stage::failed) {
            tell(line, "on the network", now);
            say_(line);
        } else if (before == Stage::getting && m.continent_came()) {
            tell(line, "a map", now, m.taken().bytes);
            say_(line);
        }
        if (before == Stage::streets && stage_ != Stage::idle && stage_ != Stage::pausing) {
            const auto& s = m.streets();
            char what[48];
            (void)std::snprintf(what, sizeof what, "%u of %u pieces of streets", s.at, s.of);
            tell(line, what, now, s.bytes);
            say_(line);
        }
        if (stage_ == Stage::failed) {
            (void)std::snprintf(line, sizeof line, "Maps: stopped while %s: %s, last answer %u",
                                word(before), word(m.why()), m.answered());
            say_(line);
        } else if (stage_ == Stage::done) {
            since_ = began_;
            tell(line, "done", now);
            say_(line);
        } else if (stage_ == Stage::idle && before != Stage::done && before != Stage::failed) {
            say_("Maps: stopped by hand");
        }
        since_ = now;
    }

private:
    using Stage = Mover::Stage;
    using Why = Mover::Why;
    void tell(char (&line)[120], const char* what, std::uint64_t now,
              std::uint32_t bytes = 0) const noexcept {
        const auto took = static_cast<unsigned>(now - since_);
        if (bytes)
            (void)std::snprintf(line, sizeof line, "Maps: %s, %lu kB in %u.%u s", what,
                                static_cast<unsigned long>(bytes / 1000), took / 1000,
                                took / 100 % 10);
        else
            (void)std::snprintf(line, sizeof line, "Maps: %s after %u.%u s", what, took / 1000,
                                took / 100 % 10);
    }
    // The slowest picture of the last seconds: one line for a map that is moved.
    void pictures(const Viewer& v, std::uint64_t now) noexcept {
        if (v.working()) {
            if (!drawing_) {
                from_ = now;
                jobs_ = 0;
                work_ = longest_ = 0;
            }
            drawing_ = true;
        } else if (drawing_) {
            drawing_ = false;
            const auto took = static_cast<std::uint32_t>(now - from_);
            if (jobs_ && took >= slowest_.took) slowest_ = {took, work_, longest_, jobs_};
        }
        if (!slowest_.jobs || now < next_) return;
        char line[120];
        (void)std::snprintf(line, sizeof line,
                            "Map: a picture in %lu ms, %u pieces, %lu ms of work, %lu ms at most",
                            static_cast<unsigned long>(slowest_.took), slowest_.jobs,
                            static_cast<unsigned long>(slowest_.work),
                            static_cast<unsigned long>(slowest_.longest));
        say_(line);
        slowest_ = {};
        next_ = now + 10000;
    }
    static const char* word(Stage s) noexcept {
        switch (s) {
            case Stage::starting:
                return "opening the network";
            case Stage::open:
                return "giving";
            case Stage::joining:
                return "joining the network";
            case Stage::asking:
                return "asking for the list";
            case Stage::getting:
                return "getting a map";
            case Stage::streets:
                return "getting streets";
            default:
                return "waiting";
        }
    }
    static const char* word(Why w) noexcept {
        switch (w) {
            case Why::memory:
                return "not enough memory";
            case Why::not_there:
                return "network not found";
            case Why::key:
                return "password refused";
            case Why::address:
                return "no address";
            case Why::weak:
                return "weak signal";
            case Why::lost:
                return "connection lost";
            case Why::refused:
                return "refused";
            case Why::nothing:
                return "nothing there";
            case Why::room:
                return "card full";
            case Why::card:
                return "card error";
            case Why::no_card:
                return "no card";
            case Why::unsuited:
                return "no map";
            case Why::nobody:
                return "nobody came";
            case Why::none:
                break;
        }
        return "unknown";
    }

    struct Picture {
        std::uint32_t took{}, work{}, longest{};
        unsigned jobs{};
    };
    Say say_;
    Stage stage_{Stage::idle};
    std::uint64_t began_{}, since_{}, from_{}, next_{};
    Picture slowest_{};
    unsigned jobs_{};
    std::uint32_t work_{}, longest_{};
    bool drawing_{};
};

}  // namespace meshable::map
