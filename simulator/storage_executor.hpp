#pragma once
#include "storage/task_handoff.hpp"
#include <condition_variable>
#include <mutex>
#include <thread>
namespace meshable::simulator {
// Lazy persistent host executor. No thread per operation. Coordinator owns
// UI and media access; thread runs only the exact-ticket handoff.
class StorageExecutor final {
public:
    using Ticket = pager_storage::TaskHandoff::Ticket;
    explicit StorageExecutor(pager_storage::StorageWorker& worker) : handoff_(worker) {}
    StorageExecutor(const StorageExecutor&) = delete;
    StorageExecutor& operator=(const StorageExecutor&) = delete;
    ~StorageExecutor() {
        if (outstanding()) (void)wait_and_collect();  // never publish implicitly
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stop_ = true;
        }
        cv_.notify_all();
        if (thread_.joinable()) thread_.join();
    }
    bool launch(Ticket ticket) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (handoff_.outstanding() || stop_) return false;
        if (!thread_.joinable()) thread_ = std::thread([this] { run(); });
        if (!handoff_.offer(ticket)) return false;
        cv_.notify_all();
        return true;
    }
    bool outstanding() const noexcept { return handoff_.outstanding(); }
    bool returned() const noexcept { return handoff_.returned(); }
    std::optional<pager_storage::TaskHandoff::Return> wait_and_collect() {
        std::unique_lock<std::mutex> lock(mutex_);
        if (!handoff_.outstanding()) return {};
        cv_.wait(lock, [this] { return handoff_.returned(); });
        return handoff_.collect();
    }

private:
    void run() {
        std::unique_lock<std::mutex> lock(mutex_);
        for (;;) {
            cv_.wait(lock, [this] { return stop_ || handoff_.offered().has_value(); });
            if (stop_) return;
            const auto ticket = handoff_.offered();
            lock.unlock();
            (void)handoff_.execute(*ticket);
            lock.lock();
            cv_.notify_all();
        }
    }
    pager_storage::TaskHandoff handoff_;
    std::mutex mutex_;
    std::condition_variable cv_;
    std::thread thread_;
    bool stop_{};
};
}  // namespace meshable::simulator
