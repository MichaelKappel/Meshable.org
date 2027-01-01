#pragma once
// The fast crystal runs while somebody needs it: Bluetooth asks for it here.
#ifdef __cplusplus
extern "C" {
#endif
int nrf52_clock_hfxo_request(void);
int nrf52_clock_hfxo_release(void);
#ifdef __cplusplus
}
#endif
