#pragma once
#include "storage_worker.hpp"
namespace meshable::pager_storage {
// Single coordinator and serialized executor. No OS task creation or media
// ownership. Exact ticket stays outstanding through executor return and
// coordinator collection; StorageWorker::completed alone is not that boundary.
class TaskHandoff final {
public:
    using Ticket = StorageWorker::Ticket;
    struct Return {
        Ticket ticket;
        bool executed;
    };
    explicit TaskHandoff(StorageWorker& worker) noexcept : worker_(worker) {}
    TaskHandoff(const TaskHandoff&) = delete;
    TaskHandoff& operator=(const TaskHandoff&) = delete;
    bool offer(Ticket ticket) noexcept {
        if (outstanding() || !worker_.reserve_task(ticket)) return false;
        state_.store(pack(ticket, Phase::offered), std::memory_order_release);
        return true;
    }
    bool outstanding() const noexcept { return state_.load(std::memory_order_acquire) != 0; }
    std::optional<Ticket> offered() const noexcept {
        const auto state = state_.load(std::memory_order_acquire);
        if (phase(state) != Phase::offered) return {};
        return state >> 3;
    }
    bool returned() const noexcept {
        const auto p = phase(state_.load(std::memory_order_acquire));
        return p == Phase::executed || p == Phase::revoked;
    }
    // Delayed or duplicate notifications cannot acquire a replacement ticket.
    // Even a revoked worker ticket must return explicitly.
    bool execute(Ticket ticket) noexcept {
        if (!ticket || ticket > StorageWorker::max_ticket) return false;
        auto expected = pack(ticket, Phase::offered);
        if (!state_.compare_exchange_strong(expected, pack(ticket, Phase::running),
                                            std::memory_order_acq_rel))
            return false;
        const bool executed = worker_.execute_task(ticket);
        state_.store(pack(ticket, executed ? Phase::executed : Phase::revoked),
                     std::memory_order_release);
        return true;  // notification consumed, not proof of I/O success
    }
    // Coordinator only. Acquire return before other clients, publication or
    // destruction. Worker publication remains a separate checked operation.
    std::optional<Return> collect() noexcept {
        const auto state = state_.load(std::memory_order_acquire);
        const auto p = phase(state);
        if (p != Phase::executed && p != Phase::revoked) return {};
        if (!worker_.release_task(state >> 3)) return {};
        state_.store(0, std::memory_order_release);
        return Return{state >> 3, p == Phase::executed};
    }

private:
    enum class Phase : std::uint32_t { idle, offered, running, executed, revoked };
    static constexpr std::uint32_t pack(Ticket t, Phase p) noexcept {
        return (t << 3) | static_cast<std::uint32_t>(p);
    }
    static constexpr Phase phase(std::uint32_t state) noexcept {
        return static_cast<Phase>(state & 7u);
    }
    StorageWorker& worker_;
    std::atomic<std::uint32_t> state_{};
};
}  // namespace meshable::pager_storage
