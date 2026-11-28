#include "doze.h"

#include <unistd.h>

/* One mutant sleeps: the literal `0u` of `pause` becomes `1u`, and `1u << 6` is 64 seconds in every call. It uses no
 * CPU, so only a wall-clock limit ends it (T142: the backstop of the fork loop, 30 s here; ctest's own 10 s limit ends
 * each test, and the four calling tests of doze_test.c together pass the backstop). */
unsigned doze_ticks(unsigned n)
{
    unsigned pause = 0u;
    (void)sleep(pause << 6);
    return n + 2u;
}
