#pragma once
#include "runtime.hpp"
#include <array>
namespace meshable::pager_app {
// A board audio owner must supply a bounded, nonblocking implementation and
// resolve shared codec/amp ownership. No physical sound or timing claim here.
enum class ToneState { playing, finished, failed, uncertain };
class TonePort {
public:
    virtual ~TonePort() = default;
    virtual bool start(dualmesh::Network network) noexcept = 0;  // false: not started
    virtual bool start_timer() noexcept { return false; }        // no session acquired by default
    virtual ToneState
    poll() noexcept = 0;  // finished/failed confirm release; uncertain means release unverified
    virtual bool cancel() noexcept = 0;  // true only if release confirmed
};
class AlertQueue final : public MessageAlert {
public:
    static constexpr std::size_t capacity = 8;
    explicit AlertQueue(TonePort& port) noexcept : port_(port) {}
    bool request(dualmesh::Network n) noexcept override {
        return dualmesh::valid_network(n) && enqueue({false, n});
    }
    bool request_timer() noexcept override { return enqueue({true, {}}); }
    void set_muted(bool value) noexcept override {
        muted_ = value;
        if (value) {
            discard_pending(lifecycle_.muted_discarded);
            if (active_) cancel_pending_ = true;
        }
    }
    void service() noexcept override {
        if (blocked_) return;
        if (cancel_pending_) {
            cancel_pending_ = false;
            active_ = false;
            if (!port_.cancel())
                quarantine();
            else
                increment(lifecycle_.cancelled);
            return;
        }
        if (muted_) return;
        if (active_) {
            auto state = port_.poll();
            if (state == ToneState::playing) return;
            active_ = false;
            if (state == ToneState::failed)
                fail();
            else if (state != ToneState::finished)
                quarantine();
            else
                increment(lifecycle_.finished);
            return;  // one bounded operation per loop; do not spin on failures
        }
        if (!count_) return;
        const auto n = queue_[head_];
        head_ = (head_ + 1) % capacity;
        --count_;
        active_ = n.timer ? port_.start_timer() : port_.start(n.network);
        if (!active_) fail();
    }
    std::optional<AlertLifecycle> lifecycle() const noexcept override {
        auto result = lifecycle_;
        result.pending = count_;
        result.active = active_;
        result.blocked = blocked_;
        return result;
    }
    std::size_t pending() const noexcept { return count_; }
    bool active() const noexcept { return active_; }
    bool blocked() const noexcept { return blocked_; }
    std::uint32_t failures() const noexcept { return failures_; }

private:
    // Discard stale alerts; no new audio operation until external recovery.
    void increment(std::uint32_t& n) noexcept {
        if (n != UINT32_MAX) ++n;
        if (n == UINT32_MAX) lifecycle_.saturated = true;
    }
    void discard_pending(std::uint32_t& counter) noexcept {
        for (std::size_t i = 0; i < count_; ++i)
            increment(counter);
        head_ = 0;
        count_ = 0;
    }
    void quarantine() noexcept {
        blocked_ = true;
        discard_pending(lifecycle_.fault_discarded);
        increment(lifecycle_.uncertain);
        increment(failures_);
    }
    void fail() noexcept {
        increment(lifecycle_.failed);
        increment(failures_);
    }
    struct Item {
        bool timer{};
        dualmesh::Network network{};
    };
    bool enqueue(Item item) noexcept {
        if (muted_ || blocked_ || cancel_pending_ || count_ == capacity) return false;
        queue_[(head_ + count_) % capacity] = item;
        ++count_;
        increment(lifecycle_.accepted);
        return true;
    }
    TonePort& port_;
    std::array<Item, capacity> queue_{};
    std::size_t head_{}, count_{};
    bool active_{}, muted_{}, cancel_pending_{}, blocked_{};
    std::uint32_t failures_{};
    AlertLifecycle lifecycle_{};
};
}  // namespace meshable::pager_app
