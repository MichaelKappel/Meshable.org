#pragma once
// A map from one card to another in a device with one slot (v0.1.258): it is
// held in the device's memory while the user changes the cards. A map larger
// than that goes in several pieces, with a change of cards for each.
//
// The other card is a guest: only the map is written to it. The identity in
// use stays the one it was (native-idf/main/idf_portable.hpp).
#include "shelf.hpp"
#include <algorithm>
#include <memory>
#include <new>

namespace meshable::map {

class Copy {
public:
    enum class Step : std::uint8_t {
        idle,
        reading,
        to_other,  // take this card out, put the other one in
        writing,
        to_own,  // and back
        done,    // the own card is back, too
        failed
    };
    // As much as may be held; the memory decides how much of it there is.
    static constexpr std::uint32_t hold_max = 6 * 1024 * 1024, hold_least = 256 * 1024;

    // ---- the main loop ----------------------------------------------------------
    // How often the other card has to go in, if all of `hold_max` is there.
    static unsigned rounds(std::uint32_t bytes) noexcept {
        return static_cast<unsigned>((bytes + hold_max - 1) / hold_max);
    }
    void begin(const Item& what) noexcept {
        what_ = what;
        step_ = Step::reading;
        trouble_ = Trouble::none;
        at_ = kept_ = held_ = 0;
        own_ = other_ = 0;
        written_ = wrong_ = away_ = leaving_ = false;
        size_ = 0;
        hold_.reset();
    }
    // False: a guest is still in the slot, or on its way there; the card
    // service puts everything back in order (leaving()).
    void stop() noexcept {
        if (step_ == Step::idle) return;
        leaving_ = guests();
        step_ = Step::idle;
        if (!busy_) hold_.reset();
    }
    Step step() const noexcept { return step_; }
    Trouble trouble() const noexcept { return trouble_; }
    const Item& what() const noexcept { return what_; }
    std::uint32_t written() const noexcept { return kept_; }
    bool all_written() const noexcept { return written_; }
    unsigned rounds_left() const noexcept {
        const auto left = what_.bytes - kept_;
        return size_ ? static_cast<unsigned>((left + size_ - 1) / size_) : rounds(left);
    }
    // The card that was put in is neither of the two.
    bool wrong_card() const noexcept { return wrong_; }

    // ---- the card service, in the main loop -------------------------------------
    // While this is true a card that goes in is looked at by nobody else.
    bool guests() const noexcept {
        return step_ == Step::to_other || step_ == Step::writing || step_ == Step::to_own ||
               (step_ == Step::failed && away_);
    }
    // Once after it was broken off with the own card out: everything else about
    // the card that is in, or not in, has to be found out.
    bool take_leaving() noexcept {
        const bool left = leaving_;
        leaving_ = false;
        return left;
    }
    void card_out() noexcept {
        busy_ = false;
        wrong_ = false;
        if (guests()) away_ = true;
        if (step_ == Step::reading || step_ == Step::writing) fail(Trouble::no_card);
    }
    // A card while guests() is true. True: it is the own one, and the copy is
    // over or goes on with it.
    bool card_in(std::uint64_t card) noexcept {
        const bool own = card && card == own_;
        wrong_ = false;
        if (own) {
            away_ = false;
            if (step_ == Step::to_own) step_ = written_ ? Step::done : Step::reading;
            return true;
        }
        if (step_ == Step::to_other && card && (!other_ || other_ == card)) {
            other_ = card;
            step_ = Step::writing;
        } else {
            wrong_ = step_ != Step::failed;
        }
        return false;
    }
    bool take() noexcept {
        if (busy_ || (step_ != Step::reading && step_ != Step::writing)) return false;
        if (step_ == Step::reading && !hold_ && !make_room()) {
            fail(Trouble::no_memory);
            return false;
        }
        busy_ = true;
        return true;
    }
    void done() noexcept {
        busy_ = false;
        if (step_ == Step::idle) return hold_.reset();
        if (result_ != Trouble::none) return fail(result_);
        if (step_ == Step::reading && (held_ == size_ || at_ == what_.bytes)) {
            step_ = Step::to_other;
        } else if (step_ == Step::writing && used_ == held_) {
            held_ = used_ = 0;
            written_ = kept_ == what_.bytes;
            if (written_) hold_.reset();
            step_ = Step::to_own;
        }
    }

    // ---- the card's task ----------------------------------------------------------
    // One piece of the map, small enough for the screen and the radio to go on.
    void work(Files& files) noexcept {
        result_ = Trouble::none;
        if (step_ == Step::reading) {
            if (!own_) own_ = files.card();
            const auto n = std::min<std::uint32_t>({piece, size_ - held_, what_.bytes - at_});
            const bool ok = own_ && files.open(what_.path) && files.size() == what_.bytes &&
                            files.read(at_, hold_.get() + held_, n);
            files.close();
            if (!ok) {
                result_ = Trouble::card_error;
                return;
            }
            held_ += n;
            at_ += n;
            return;
        }
        if (!used_ && !start(files)) return;
        const auto n = std::min<std::uint32_t>(piece, held_ - used_);
        if (!files.append(hold_.get() + used_, n)) {
            files.drop_part();
            result_ = Trouble::card_error;
            return;
        }
        used_ += n;
        kept_ += n;
        if (used_ < held_) return;
        if (kept_ == what_.bytes)
            result_ = settle(files, title_of(what_.path), what_.bytes);
        else if (!files.end_part())
            result_ = Trouble::card_error;
    }

private:
    static constexpr std::uint32_t piece = 48 * 1024;

    // The first of a piece that is held: the file on the other card.
    bool start(Files& files) noexcept {
        if (kept_) {
            if (files.resume_part(kept_)) return true;
            result_ = Trouble::card_error;
            return false;
        }
        std::uint64_t free = 0;
        char path[path_max];
        place_for(title_of(what_.path), 1, path);
        const bool there = files.open(path) && files.size() == what_.bytes;
        files.close();
        result_ = there                                                  ? Trouble::there_already
                  : files.room(free) && free < what_.bytes + 256u * 1024 ? Trouble::no_room
                  : !files.begin_part()                                  ? Trouble::card_error
                                                                         : Trouble::none;
        return result_ == Trouble::none;
    }
    bool make_room() noexcept {
        for (size_ = std::min(hold_max, what_.bytes); size_; size_ = size_ / 4 * 3) {
            hold_.reset(new (std::nothrow) std::uint8_t[size_]);
            if (hold_) return true;
            if (size_ < hold_least) break;
        }
        size_ = 0;
        return false;
    }
    void fail(Trouble why) noexcept {
        step_ = Step::failed;
        trouble_ = why;
        hold_.reset();
    }

    Item what_{};
    Step step_{};
    Trouble trouble_{}, result_{};
    bool busy_{}, leaving_{}, away_{}, wrong_{}, written_{};
    std::uint32_t at_{}, kept_{};             // read from the one, written to the other
    std::uint32_t size_{}, held_{}, used_{};  // of hold_: in all, filled, written on
    std::uint64_t own_{}, other_{};
    std::unique_ptr<std::uint8_t[]> hold_{};
};

}  // namespace meshable::map
