#pragma once
#include <task.h>
// One core, and stacks in words where ESP-IDF counts bytes.
#define portNUM_PROCESSORS 1
#define xTaskCreatePinnedToCore(run, name, bytes, arg, priority, out, core) \
    ((void)(core), xTaskCreate(run, name, (bytes) / 4, arg, priority, out))
