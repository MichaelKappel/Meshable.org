#pragma once
// The crypto worker on the device (v0.1.235): one FreeRTOS task on the
// second core takes jobs from a queue and runs them, so X25519 and Ed25519
// (0.2-0.6 s each at 160 MHz) never hold up the UI loop on the first core,
// whose input checks stop the Pager after a 100 ms gap. One tick of rest
// after each job lets that core's idle task run (task watchdog). If the
// task or queue cannot be made, jobs run inline as before and the boot log
// says so.
#include "meshable/mesh/worker.hpp"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "esp_log.h"

namespace meshable::native_worker {

class IdfWorker final : public mesh::Worker {
public:
    bool start() noexcept {
        if (started_) return true;
        queue_ = xQueueCreate(depth, sizeof(mesh::Job*));
        if (!queue_) {
            ESP_LOGI("meshable", "Crypto worker: %s", "no queue; running inline");
            return false;
        }
        const BaseType_t core = portNUM_PROCESSORS > 1 ? 1 : 0;
        if (xTaskCreatePinnedToCore(&IdfWorker::loop, "mesh_crypto", stack_bytes, this, priority,
                                    nullptr, core) != pdPASS) {
            ESP_LOGI("meshable", "Crypto worker: %s", "no task; running inline");
            queue_ = nullptr;
            return false;
        }
        started_ = true;
        ESP_LOGI("meshable", "Crypto worker: %s", "running on its own core");
        return true;
    }
    bool submit(mesh::Job& job) noexcept override {
        if (!started_) return mesh::Worker::submit(job);
        if (!job.claim()) return false;
        mesh::Job* p = &job;
        if (xQueueSend(queue_, &p, 0) != pdTRUE) {
            job.unclaim();  // full: the owner asks again later
            return false;
        }
        return true;
    }

private:
    static void loop(void* arg) {
        auto* self = static_cast<IdfWorker*>(arg);
        for (;;) {
            mesh::Job* job = nullptr;
            if (xQueueReceive(self->queue_, &job, portMAX_DELAY) == pdTRUE && job) {
                job->run();
                job->finish();
                vTaskDelay(1);
            }
        }
    }
    static constexpr unsigned depth = 8, priority = 1, stack_bytes = 8192;
    QueueHandle_t queue_{};
    bool started_{};
};

}  // namespace meshable::native_worker
