#pragma once
// A place where one thread waits until the test lets it go on (v0.1.262).
#include "check.hpp"
#include <chrono>
#include <condition_variable>
#include <mutex>

namespace meshable_test {

class Gate {
public:
    void arm() {
        std::lock_guard<std::mutex> lock(m_);
        armed_ = true;
        entered_ = released_ = false;
    }
    void visit() {
        std::unique_lock<std::mutex> lock(m_);
        if (!armed_) return;
        armed_ = false;
        entered_ = true;
        cv_.notify_all();
        cv_.wait(lock, [&] { return released_; });
    }
    void wait() {
        std::unique_lock<std::mutex> lock(m_);
        CHECK(cv_.wait_for(lock, std::chrono::seconds(5), [&] { return entered_; }));
    }
    void release() {
        std::lock_guard<std::mutex> lock(m_);
        released_ = true;
        cv_.notify_all();
    }

private:
    std::mutex m_;
    std::condition_variable cv_;
    bool armed_{}, entered_{}, released_{};
};

}  // namespace meshable_test
