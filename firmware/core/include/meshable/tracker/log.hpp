#pragma once
// Where a tracker has been (v0.1.264): every place it keeps, in the order of
// their times, in the flash of its chip. The oldest ones make room for new ones.
//
// A record is 16 bytes and is written once. A page has a head with its number,
// so that after any stop, in the middle of a write too, the row is known again:
// a record that was cut off stands for the place before it.
#include "../base/bytes.hpp"
#include "../clock/nmea.hpp"
#include "../contacts/paths.hpp"
#include "../contacts/wire.hpp"
#include "talk.hpp"

namespace meshable::tracker {

// Flash that can be read like memory. Erased is 0xff.
class Pages {
public:
    static constexpr std::size_t page = 4096;
    virtual const std::uint8_t* data() const noexcept = 0;
    virtual std::size_t count() const noexcept = 0;
    virtual bool erase(std::size_t index) noexcept = 0;
    // Whole words at a multiple of four, onto what is erased.
    virtual bool write(std::size_t at, const void* data, std::size_t n) noexcept = 0;

protected:
    ~Pages() = default;
};

class PlaceLog {
public:
    static constexpr std::size_t record = 16, per_page = Pages::page / record - 1;
    enum Mark : std::uint8_t {
        begins = 1,  // a route: it stood still or was off before
        broken = 2   // how it came here is not known
    };
    struct Step {
        places::Point at{};
        std::uint32_t when{};
        std::uint8_t marks{};
    };

    // Reads what is there. False: this flash cannot be used.
    bool open(Pages& pages) noexcept {
        pages_ = &pages;
        size_ = 0;
        first_ = 0;
        const auto n = pages.count();
        if (n < 2) return false;
        // The pages in use have numbers one after the other; the highest is the last.
        std::uint32_t number = 0, newest = 0;
        bool any = false;
        for (std::size_t i = 0; i < n; ++i)
            if (head(i, number) && (!any || number > newest)) {
                any = true;
                newest = number;
                last_ = i;
            }
        if (!any) return begin(0, 1);
        number_ = newest;
        std::size_t used = 1;
        while (used < n && head((last_ + n - used) % n, number) && number == newest - used)
            ++used;
        first_ = (last_ + n - used + 1) % n;
        std::size_t slots = per_page;
        while (slots && free(last_, slots - 1))
            --slots;
        size_ = (used - 1) * per_page + slots;
        return true;
    }
    bool ready() const noexcept { return pages_ != nullptr; }
    std::size_t size() const noexcept { return size_; }
    std::size_t room() const noexcept { return pages_ ? pages_->count() * per_page : 0; }
    Step operator[](std::size_t i) const noexcept {
        Step s{};
        // A record that is not whole repeats the one before.
        for (;; --i) {
            if (get(i, s) || !i) return s;
        }
    }
    // False: it could not be written; it is tried at the next place again.
    bool add(const Step& s) noexcept {
        if (!pages_) return false;
        // A page that was begun just before a stop is empty, not full.
        if (size_ && size_ % per_page == 0 && !free(last_, per_page - 1) && !turn()) return false;
        std::uint8_t r[record];
        base::put_little32(r, static_cast<std::uint32_t>(s.at.lat));
        base::put_little32(r + 4, static_cast<std::uint32_t>(s.at.lon));
        base::put_little32(r + 8, s.when);
        r[12] = s.marks;
        r[13] = 0;
        const auto sum = contacts::crc32(r, 14);
        r[14] = static_cast<std::uint8_t>(sum);
        r[15] = static_cast<std::uint8_t>(sum >> 8);
        const auto at = place(size_);
        const bool ok =
            pages_->write(at, r, record) && std::memcmp(pages_->data() + at, r, record) == 0;
        // What was cut off is passed over, never written again.
        if (ok || !free(at / Pages::page, at % Pages::page / record - 1)) ++size_;
        return ok;
    }
    bool clear() noexcept {
        if (!pages_) return false;
        bool ok = true;
        for (std::size_t i = 0; i < pages_->count(); ++i) {
            std::uint32_t n = 0;
            if (head(i, n)) ok = pages_->erase(i) && ok;
        }
        return begin(0, number_ + 1) && ok;
    }
    // The first one that came later than this moment.
    std::size_t behind(std::uint32_t when) const noexcept {
        std::size_t i = 0;
        for (std::size_t n = size_; n;) {
            const auto half = n / 2;
            if ((*this)[i + half].when <= when) {
                i += half + 1;
                n -= half + 1;
            } else {
                n = half;
            }
        }
        return i;
    }
    // Where the route begins that this place belongs to.
    std::size_t begin_of(std::size_t i) const noexcept {
        while (i && !((*this)[i].marks & begins))
            --i;
        return i;
    }

private:
    static constexpr std::uint32_t magic = 0x3150414du;  // "MAP1"
    const std::uint8_t* page_at(std::size_t i) const noexcept {
        return pages_->data() + i * Pages::page;
    }
    bool head(std::size_t i, std::uint32_t& number) const noexcept {
        const auto* p = page_at(i);
        number = base::little32(p + 4);
        return base::little32(p) == magic && base::little32(p + 8) == ~number;
    }
    bool free(std::size_t page, std::size_t slot) const noexcept {
        const auto* p = page_at(page) + (slot + 1) * record;
        for (std::size_t i = 0; i < record; ++i)
            if (p[i] != 0xff) return false;
        return true;
    }
    std::size_t place(std::size_t i) const noexcept {
        const auto page = (first_ + i / per_page) % pages_->count();
        return page * Pages::page + (i % per_page + 1) * record;
    }
    bool get(std::size_t i, Step& s) const noexcept {
        if (i >= size_) return false;
        const auto* r = pages_->data() + place(i);
        const auto sum = contacts::crc32(r, 14);
        if (r[14] != static_cast<std::uint8_t>(sum) || r[15] != static_cast<std::uint8_t>(sum >> 8))
            return false;
        s.at = {static_cast<std::int32_t>(base::little32(r)),
                static_cast<std::int32_t>(base::little32(r + 4))};
        s.when = base::little32(r + 8);
        s.marks = r[12];
        return s.at.valid();
    }
    // A fresh page, erased here whatever was in it.
    bool begin(std::size_t i, std::uint32_t number) noexcept {
        std::uint8_t h[record];
        std::memset(h, 0xff, sizeof h);
        base::put_little32(h, magic);
        base::put_little32(h + 4, number);
        base::put_little32(h + 8, ~number);
        if (!pages_->erase(i) || !pages_->write(i * Pages::page, h, sizeof h)) return false;
        first_ = last_ = i;
        number_ = number;
        size_ = 0;
        return true;
    }
    bool turn() noexcept {
        const auto n = pages_->count(), next = (last_ + 1) % n;
        const auto first = first_, size = size_;
        const bool full = next == first_;
        if (!begin(next, number_ + 1)) {
            // It still is what it was, if the page was free.
            first_ = first;
            size_ = size;
            return false;
        }
        first_ = full ? (first + 1) % n : first;
        size_ = full ? size - per_page : size;
        return true;
    }
    Pages* pages_{};
    std::size_t first_{}, last_{}, size_{};
    std::uint32_t number_{};
};

// Which places to keep of all a receiver tells: corners, and now and then one on
// the straight.
class Thinner {
public:
    static constexpr float off_m = 8, far_m = 150;
    // However straight or slow the way is: a place for every minute (v0.1.269).
    static constexpr std::uint32_t long_s = 60;
    void restart() noexcept { size_ = 0; }
    // A new place. The one to keep now, if there is one: the last before the way
    // left the straight line.
    std::optional<contacts::PathStep> take(const contacts::PathStep& s) noexcept {
        if (!size_) {
            at_[size_++] = s;
            return s;
        }
        const auto& from = at_[0];
        bool bent = size_ == at_.size() || s.when - from.when > long_s ||
                    places::metres(from.at, s.at) > far_m;
        for (std::size_t i = 1; !bent && i < size_; ++i)
            bent = places::beside(at_[i].at, from.at, s.at) > off_m;
        if (!bent || size_ == 1) {
            if (size_ == at_.size()) return {};
            at_[size_++] = s;
            return {};
        }
        const auto keep = at_[size_ - 1];
        at_[0] = keep;
        at_[1] = s;
        size_ = 2;
        return keep;
    }
    // The newest one is kept now, whatever it is: it stops here.
    std::optional<contacts::PathStep> settle() noexcept {
        if (size_ < 2) return {};
        const auto keep = at_[size_ - 1];
        at_[0] = keep;
        size_ = 1;
        return keep;
    }

private:
    std::array<contacts::PathStep, 24> at_{};
    std::size_t size_{};
};

// The places from `first` on, and behind them the one it is at now.
struct LogTrail {
    const PlaceLog& log;
    std::size_t first{};
    const contacts::PathStep* now{};
    std::size_t kept() const noexcept { return log.size() > first ? log.size() - first : 0; }
    std::size_t size() const noexcept {
        const auto n = kept();
        const bool more = now && now->when && (!n || now->when > log[log.size() - 1].when);
        return n + (more ? 1 : 0);
    }
    contacts::PathStep operator[](std::size_t i) const noexcept {
        if (i >= kept()) return *now;
        const auto s = log[first + i];
        return {s.at, s.when, (s.marks & PlaceLog::broken) != 0};
    }
};

// `each(route, first, end)` for every route, the newest first, until it is false.
template <class Each>
void routes_of(const PlaceLog& log, Each&& each) noexcept {
    std::size_t end = log.size();
    while (end) {
        const auto first = log.begin_of(end - 1);
        Route r{};
        r.id = log[first].when;
        r.seconds = log[end - 1].when - r.id;
        r.places = static_cast<std::uint32_t>(end - first);
        float all = 0;
        auto last = log[first].at;
        for (auto i = first + 1; i < end; ++i) {
            const auto at = log[i].at;
            all += places::metres(last, at);
            last = at;
        }
        r.metres = static_cast<std::uint32_t>(all);
        if (!each(r, first, end)) return;
        end = first;
    }
}

}  // namespace meshable::tracker
