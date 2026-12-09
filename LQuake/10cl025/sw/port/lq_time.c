/* lq_time.c -- LQuake (from LDoom's ldoom_time.c): the time (the machine's microsecond counter, extended to 64 bits) */
#include <stdint.h>
/* the port */
#include "lquake.h"

/* one wrap of the 32-bit counter */
#define WRAP 0x100000000ull

/* the counter's last value and the wraps seen */
static uint32_t g_ui32_last = 0;
static uint64_t g_ui64_high = 0;

/* microseconds since the start (called far more often than every 71 minutes) */
uint64_t time_us(void)
{
/* local variables */
    uint32_t ui32_state;
    uint32_t ui32_now;
    uint64_t ui64_time;

/* start values: the interrupt also asks */
    ui32_state = ints_off();
    ui32_now = IO_REG(R_USEC);
/* a smaller value: the counter wrapped */
    if (ui32_now < g_ui32_last)
    {
        g_ui64_high += WRAP;
    }
    g_ui32_last = ui32_now;
/* the time in 64 bits */
    ui64_time = g_ui64_high + ui32_now;
    ints_restore(ui32_state);
    return ui64_time;
}
