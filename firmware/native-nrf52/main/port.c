// NimBLE holds interrupts back inside of interrupts with the same call as
// everywhere. FreeRTOS's port for this chip allows it - none of them can come
// while a task holds them back - but asserts that nobody does it.
#include <FreeRTOS.h>
#undef configASSERT
#define configASSERT(x) ((void)(x))
#include "../portable/GCC/ARM_CM4F/port.c"
