#pragma once
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#define NRFX_ASSERT(x) ((void)0)
#define NRFX_STATIC_ASSERT(x) _Static_assert(x, "")
#define NRFX_CRITICAL_SECTION_ENTER()
#define NRFX_CRITICAL_SECTION_EXIT()
#define NRFX_DELAY_US(us) nrfx_coredep_delay_us(us)
