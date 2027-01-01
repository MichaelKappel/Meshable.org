// TinyUSB's driver for this chip starts and stops the fast crystal as if nobody
// else used it. Bluetooth does: usb.cpp asks for it like everybody.
#include "nrfx_clock.h"
#define nrf_clock_task_trigger(clock, task) ((void)(task))
#include "portable/nordic/nrf5x/dcd_nrf5x.c"
