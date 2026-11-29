#include "state.h"
static int32_t g_count;
int32_t state_next(void) { g_count = g_count + 1; return g_count; }
