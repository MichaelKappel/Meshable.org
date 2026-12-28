#pragma once
// Slow arithmetic off the UI loop (v0.1.235).
//
// On the ESP32-S3 at 160 MHz one X25519 operation takes about 0.2 s, an
// Ed25519 key pair or signature about 0.3-0.4 s and an Ed25519 signature
// check about 0.6 s (measured as instruction counts in ESP-IDF's QEMU for
// esp32s3; see docs/long-term-memory/architecture/meshcore.md#crypto-off-the-ui-loop).
// The Pager runtime treats a gap of more than 100 ms between wheel samples
// as an input fault, and v0.1.234 stopped the Pager four seconds after boot
// for that reason. So every such operation is a Job handed to a Worker:
// on the device a FreeRTOS task on the second core (native-idf/main/idf_worker.hpp),
// on the host the inline Worker below, which runs the job at once.
//
// Rules for a job's owner: fill the job's inputs, submit() it, and touch
// nothing in it until done() is true; then read the outputs and reset().
// A job that belongs to an older state (a new key, a restart) is still
// waited for and its result dropped, by comparing an epoch the owner keeps.
#include <atomic>
#include <cstdint>

namespace meshable::mesh {

class Job {
public:
    Job() = default;
    Job(const Job&) = delete;
    Job& operator=(const Job&) = delete;
    virtual ~Job() = default;
    // Runs on the worker; may take hundreds of milliseconds.
    virtual void run() noexcept = 0;

    bool idle() const noexcept { return state_.load(std::memory_order_acquire) == idle_state; }
    bool busy() const noexcept { return state_.load(std::memory_order_acquire) == queued_state; }
    bool done() const noexcept { return state_.load(std::memory_order_acquire) == done_state; }
    // Owner, after reading the outputs of a done job.
    void reset() noexcept { state_.store(idle_state, std::memory_order_release); }

    // Worker side.
    //
    // Only the owner claims, and only what is idle, so reading and writing are
    // enough. The ESP32-S3 cannot compare and exchange in one step in its outer
    // memory, where the nodes that own these jobs live (v0.1.258).
    bool claim() noexcept {
        if (!idle()) return false;
        state_.store(queued_state, std::memory_order_release);
        return true;
    }
    void unclaim() noexcept { state_.store(idle_state, std::memory_order_release); }
    void finish() noexcept { state_.store(done_state, std::memory_order_release); }

private:
    static constexpr std::uint32_t idle_state = 0, queued_state = 1, done_state = 2;
    std::atomic<std::uint32_t> state_{idle_state};
};

class Worker {
public:
    virtual ~Worker() = default;
    // Takes an idle job. The default runs it at once (host builds and tests);
    // the device's worker queues it for its own task. False if the job was
    // not idle or the queue is full (try again later).
    virtual bool submit(Job& job) noexcept {
        if (!job.claim()) return false;
        job.run();
        job.finish();
        return true;
    }
};

inline Worker& inline_worker() noexcept {
    static Worker w;
    return w;
}

}  // namespace meshable::mesh
