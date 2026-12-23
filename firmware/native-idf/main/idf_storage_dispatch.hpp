#pragma once
#include "storage/task_handoff.hpp"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
namespace meshable::native_storage {
// Detached task-context candidate. External scheduler owns both task lifetimes,
// exclusive use of executor notification slot zero, and a join before graph
// destruction/rebinding. No task creation, deletion, or ISR calls.
class IdfStorageDispatch final {
public:
    using Worker = pager_storage::StorageWorker;
    using Ticket = Worker::Ticket;
    enum class State {
        detached,
        wrong_role,
        idle,
        notified,
        wake_pending,
        waiting,
        collected,
        retired,
        conflict
    };
    struct Step {
        State state;
        std::optional<Worker::Completion> completion{};
        std::optional<pager_storage::TaskHandoff::Return> task_return{};
    };
    enum class Execution { detached, wrong_role, invalid_wait, timeout, stale, returned };
    IdfStorageDispatch(Worker& worker, TaskHandle_t coordinator, TaskHandle_t executor) noexcept
        : worker_(worker), handoff_(worker), coordinator_(coordinator), executor_(executor) {}
    IdfStorageDispatch(const IdfStorageDispatch&) = delete;
    IdfStorageDispatch& operator=(const IdfStorageDispatch&) = delete;
    bool attached() const noexcept {
        return coordinator_ && executor_ && coordinator_ != executor_;
    }
    // One admission or collection per tick; no waiting or synchronous media
    // I/O. The external owner must provide continuous publication evidence.
    Step service(pager_app::Controller& controller) noexcept {
        if (!attached()) return {State::detached};
        if (xTaskGetCurrentTaskHandle() != coordinator_) return {State::wrong_role};
        if (handoff_.outstanding()) {
            if (handoff_.returned()) {
                const auto returned = handoff_.collect();
                if (!returned) return {State::conflict};
                notified_ = false;
                return {State::collected, worker_.publish(controller), returned};
            }
            if (!notified_) {
                if (const auto ticket = handoff_.offered()) return notify(*ticket);
            }
            return {State::waiting};
        }
        if (worker_.retired()) return {State::retired};
        if (worker_.phase() != Worker::Phase::idle) return {State::conflict};
        if (!worker_.require_executor_publication()) return {State::conflict};
        // Retire stale cached authority between requests, without media I/O.
        if (!worker_.guard_idle_publication(controller)) return {State::retired};
        if (!worker_.capture(controller)) return {State::idle};
        if (!worker_.authorize(controller)) return {State::conflict};
        const auto ticket = worker_.authorized_ticket();
        if (!ticket) return {State::collected, worker_.publish(controller)};
        if (!handoff_.offer(*ticket)) return {State::conflict};
        return notify(*ticket);
    }
    // A wake is not authority; exact handoff CAS is. Finite wait does not
    // bound synchronous journal execution duration.
    Execution wait_once(TickType_t ticks) noexcept {
        if (!attached()) return Execution::detached;
        if (xTaskGetCurrentTaskHandle() != executor_) return Execution::wrong_role;
        if (ticks == portMAX_DELAY) return Execution::invalid_wait;
        std::uint32_t value{};
        if (xTaskNotifyWait(0, UINT32_MAX, &value, ticks) != pdTRUE) return Execution::timeout;
        return handoff_.execute(value) ? Execution::returned : Execution::stale;
    }
    // Revoked offers must still return; true does not authorize media removal.
    bool retire(pager_app::Controller& controller) noexcept {
        if (!attached() || xTaskGetCurrentTaskHandle() != coordinator_) return false;
        const bool drained = worker_.retire_media(controller);
        return drained && !handoff_.outstanding();
    }
    bool outstanding() const noexcept { return handoff_.outstanding(); }

private:
    Step notify(Ticket ticket) noexcept {
        // Never overwrite occupied slots; retry the same offer on a later tick.
        notified_ = xTaskNotify(executor_, ticket, eSetValueWithoutOverwrite) == pdPASS;
        return {notified_ ? State::notified : State::wake_pending};
    }
    Worker& worker_;
    pager_storage::TaskHandoff handoff_;
    const TaskHandle_t coordinator_, executor_;
    bool notified_{};
};
}  // namespace meshable::native_storage
