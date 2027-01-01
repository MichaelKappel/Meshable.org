// Whether Bluetooth's two tasks still work (v0.1.266): each answers a small event of
// ours, over the same queue as everything else it does. Without this a tracker whose
// Bluetooth is stuck runs on, and nobody can reach it until its battery is empty.
#include "FreeRTOS.h"
#include "controller/ble_ll.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "pulse.h"
#include "task.h"

static volatile TickType_t answered[2];
static struct ble_npl_event beat[2];

static void answer(struct ble_npl_event* e) {
    *(volatile TickType_t*)ble_npl_event_get_arg(e) = xTaskGetTickCount();
}

int pulse_missing(void) {
    static TickType_t asked;
    static int started;
    const TickType_t now = xTaskGetTickCount();
    if (!started) {
        if (!nimble_port_freertos_get_ll_hwm()) return 0;  // Bluetooth was not started yet
        started = 1;
        for (int i = 0; i < 2; ++i) {
            ble_npl_event_init(&beat[i], answer, (void*)&answered[i]);
            answered[i] = now;
        }
        asked = now;
    }
    if (now - asked >= pdMS_TO_TICKS(5000)) {
        asked = now;
        ble_ll_event_add(&beat[0]);
        ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &beat[1]);
    }
    for (int i = 0; i < 2; ++i)
        if (now - answered[i] > pdMS_TO_TICKS(30000)) return i + 1;
    return 0;
}
