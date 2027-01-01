#pragma once
#ifdef __cplusplus
extern "C" {
#endif
// 0, or which task of Bluetooth gave no answer for half a minute: 1 the radio's, 2 the
// host's. For the main loop, every time.
int pulse_missing(void);
#ifdef __cplusplus
}
#endif
