#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
// Microseconds since the start, in steps of about a millisecond.
int64_t esp_timer_get_time(void);
#ifdef __cplusplus
}
#endif
