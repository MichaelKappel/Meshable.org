// The device's crypto worker (v0.1.242) with real host threads standing in
// for the FreeRTOS task and queue: jobs run off the caller's thread, the job
// states hand results over safely, a full queue refuses and the job can be
// offered again, and when the queue or task cannot be made jobs run inline
// with the boot log saying so.
#include "check.hpp"
#include "../native-idf/main/idf_worker.hpp"
#include <atomic>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

using meshable::mesh::Job;
using meshable::native_worker::IdfWorker;

namespace {
std::vector<std::string> logs;
}
void stub_log(const char*, const char*, const char* msg) {
    logs.emplace_back(msg);
}

namespace {
// A job that records where it ran and can be held at a gate.
struct Probe final : Job {
    std::thread::id ran_on{};
    int result{};
    int input{};
    std::atomic<bool>* gate{};
    std::atomic<int>* started{};
    void run() noexcept override {
        if (started) started->fetch_add(1);
        while (gate && !gate->load())
            std::this_thread::yield();
        ran_on = std::this_thread::get_id();
        result = input * input;  // read by the owner only after done()
    }
};

bool wait_done(const Job& j) {
    for (int i = 0; i < 4000 && !j.done(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    return j.done();
}
}  // namespace

int main() {
    const auto self = std::this_thread::get_id();
    {
        // No queue: inline, logged once.
        sdk_queue_stub::real = true;
        sdk_queue_stub::refuse = true;
        sdk_task_stub::accept_worker = true;
        sdk_task_stub::spawn = true;
        logs.clear();
        IdfWorker w;
        CHECK(!w.start() && logs.size() == 1 && logs[0] == "no queue; running inline");
        Probe p;
        p.input = 7;
        CHECK(w.submit(p) && p.done() && p.result == 49 && p.ran_on == self);
        CHECK(!w.submit(p));  // a done job must be reset before it is offered again
        p.reset();
        CHECK(w.submit(p) && p.done());
        sdk_queue_stub::refuse = false;
    }
    {
        // No task: inline, logged.
        sdk_task_stub::accept_worker = false;
        logs.clear();
        IdfWorker w;
        CHECK(!w.start() && logs.size() == 1 && logs[0] == "no task; running inline");
        Probe p;
        p.input = 3;
        CHECK(w.submit(p) && p.result == 9 && p.ran_on == self);
        sdk_task_stub::accept_worker = true;
    }
    {
        // Running: jobs leave the caller's thread, on the second core.
        logs.clear();
        IdfWorker w;
        CHECK(w.start() && w.start());  // a second start changes nothing
        CHECK(logs.size() == 1 && logs[0] == "running on its own core");
        CHECK(sdk_task_stub::last_core == 1);
        std::vector<Probe> jobs(5);
        for (int i = 0; i < 5; ++i) {
            jobs[i].input = i + 2;
            CHECK(w.submit(jobs[i]));
            CHECK(!w.submit(jobs[i]));  // already queued or running
        }
        for (auto& j : jobs)
            CHECK(wait_done(j));
        for (int i = 0; i < 5; ++i) {
            CHECK(jobs[i].result == (i + 2) * (i + 2));
            CHECK(jobs[i].ran_on != self && jobs[i].ran_on == jobs[0].ran_on);
        }
        // The queue holds 8: with the worker held on one job, 8 more fit,
        // the next is refused and stays idle, then goes once there is room.
        std::atomic<bool> gate{false};
        std::atomic<int> started{0};
        Probe blocker;
        blocker.gate = &gate;
        blocker.started = &started;
        CHECK(w.submit(blocker));
        while (started.load() == 0)
            std::this_thread::yield();
        std::vector<Probe> queued(8);
        for (auto& q : queued)
            CHECK(w.submit(q));
        Probe extra;
        extra.input = 11;
        CHECK(!w.submit(extra) && extra.idle());
        CHECK(blocker.busy() && !blocker.done());
        gate = true;
        CHECK(wait_done(blocker));
        for (auto& q : queued)
            CHECK(wait_done(q));
        CHECK(w.submit(extra) && wait_done(extra) && extra.result == 121);
        // Many owners at once: every job runs exactly once.
        std::vector<Probe> many(64);
        std::vector<std::thread> owners;
        std::atomic<int> refused{0};
        for (int t = 0; t < 4; ++t)
            owners.emplace_back([&, t] {
                for (int i = t; i < 64; i += 4) {
                    many[i].input = i;
                    while (!w.submit(many[i])) {
                        refused.fetch_add(1);
                        std::this_thread::yield();
                    }
                }
            });
        for (auto& o : owners)
            o.join();
        for (int i = 0; i < 64; ++i)
            CHECK(wait_done(many[i]) && many[i].result == i * i);
    }
    sdk_task_stub::spawn = false;
    sdk_task_stub::accept_worker = false;
    sdk_queue_stub::real = false;
    return meshable_test::summary("idf_worker");
}
