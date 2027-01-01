// NimBLE's events under FreeRTOS, with room for all of them. On chips of other
// makers than Espressif it takes a queue of four, and its own task adds to the queue
// that it empties: once full, it waited for itself and Bluetooth was gone until the
// next start (v0.1.265, one pairing in five of the emulated tracker). An event is
// never in the queue twice, so more places than there are events are never used up:
// some 20 of the radio's own, some 35 of the host's with one for each message.
// The folders are the name by which NimBLE asks for it.
#pragma once
#include <FreeRTOS.h>
#include <queue.h>
#define MESHABLE_EVENT_PLACES 48
#undef xQueueCreate
#define xQueueCreate(places, size) \
    xQueueGenericCreate(MESHABLE_EVENT_PLACES + 0 * (places), (size), queueQUEUE_TYPE_BASE)
#include_next "nimble/porting/npl/freertos/include/nimble/nimble_npl_os.h"
#undef xQueueCreate
#define xQueueCreate(places, size) xQueueGenericCreate((places), (size), queueQUEUE_TYPE_BASE)
