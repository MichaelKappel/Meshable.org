#pragma once
#include "idf_clock.hpp"
#include "idf_pager_board.hpp"
#include <optional>

namespace meshable::native_pager {
// The complete prepared-board launch path. Construct in static storage, run
// from one FreeRTOS task and do not share the owner/handles with other tasks.
// Real SDK startup and live application graph; no synthetic test substitution.
// The native stock entry invokes this with software-managed PMIC custody;
// independently inhibited fixture commissioning remains a distinct path.
class IdfPagerSession final {
public:
    enum class State { detached, starting, running, fault, retired };
    explicit IdfPagerSession(BoardCommissioning& authority,
                             contacts::App* bluetooth = nullptr) noexcept
        : board_(authority) {
        board_.attach_bluetooth(bluetooth);
    }
    IdfPagerSession(const IdfPagerSession&) = delete;
    IdfPagerSession& operator=(const IdfPagerSession&) = delete;
    State state() const noexcept { return state_; }
    // The board owner, for the radio and NFC adapters (same task only).
    IdfPagerBoard& board() noexcept { return board_; }
    IdfPagerRuntime::Fault runtime_fault() const noexcept {
        return runtime_ ? runtime_->fault() : IdfPagerRuntime::Fault::none;
    }
    const char* power_detail() const noexcept {
        return runtime_ ? runtime_->power_detail() : "power startup";
    }
    bool visible() const noexcept {
        return runtime_ && state_ == State::running && runtime_->visible();
    }
    // What only this board knows, for the device check (v0.1.254).
    void facts(checks::Report& r, bool clock_chip) noexcept {
        using checks::Part;
        using checks::Result;
        if (!runtime_) return;
        r.measured(Part::light, Result::untried, "%s",
                   runtime_->settings().value().keyboard_light ? "" : "turned off");
        const auto& felt = runtime_->felt();
        if (const auto n = runtime_->keyboard_recoveries())
            r.measured(Part::keys, Result::look, "%u times out of step", n);
        else if (felt.keys)
            r.measured(Part::keys, Result::works, "%u presses felt", felt.keys);
        if (const auto n = runtime_->wheel_recoveries())
            r.measured(Part::roller, Result::look, "%u times out of step", n);
        else if (felt.steps || felt.presses)
            r.measured(Part::roller, Result::works, "%u turns, %u presses felt", felt.steps,
                       felt.presses);
        if (const char* note = board_.power_note())
            r.measured(Part::battery, Result::look, "%s", note);
        const auto& clock = r.measured(Part::clock);
        if (!clock_chip && clock.result == Result::works) {
            const auto from = clock.detail;
            r.measured(Part::clock, Result::look, "%.20s, no clock chip", from.data());
        }
    }
    const pager_app::Frame* frame() const noexcept {
        return runtime_ ? &runtime_->frame() : nullptr;
    }
    bool start() noexcept {
        if (state_ != State::detached) return false;
        state_ = State::starting;
        if (!board_.open()) {
            state_ = State::fault;
            return false;
        }
        runtime_.emplace(board_, board_.handles(), pager_window, pager_base_map(), clock_,
                         strip_budget_us);
        if (!runtime_->start()) {
            board_.latch_recovery();
            state_ = State::fault;
            return false;
        }
        state_ = State::running;
        return true;
    }
    State step() noexcept {
        if (state_ != State::running) return state_;
        if (runtime_->step() == IdfPagerRuntime::State::fault) state_ = State::fault;
        return state_;
    }
    // FreeRTOS foreground loop. The app uses actual boot-relative time;
    // a yield avoids starving the idle task. Fault exits permanently, not
    // a reset/replay. Terminal isolation is limited to the available hardware.
    State run() noexcept {
        if (state_ == State::detached && !start()) return state_;
        while (step() == State::running)
            vTaskDelay(1);
        return state_;
    }
    bool retire() noexcept {
        if (state_ == State::retired) return true;
        if (state_ != State::running) return false;
        if (!runtime_->retire()) {
            state_ = State::fault;
            return false;
        }
        // Deliberately no uncertain rail or SDK teardown. Terminal session
        // remains owned with display dark until qualified recovery.
        state_ = State::retired;
        return true;
    }

private:
    // A card that writes may keep the bus for half a second; a picture then comes
    // later, and nothing else. Only a bus that never comes back is a fault.
    static constexpr std::uint64_t strip_budget_us = 3000000;
    IdfPagerBoard board_;
    native_time::IdfClock clock_;
    std::optional<IdfPagerRuntime> runtime_;
    State state_{State::detached};
};
}  // namespace meshable::native_pager
