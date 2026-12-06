#include "tick.h"

static uint32_t g_started;
static uint32_t g_total;

uint32_t tick_next(void) {
    if (g_started == 0) {
        g_started = 1;
        g_total = 1;
        return 0;
    }
    g_total = g_total * 3U + 1U;
    return g_total;
}
