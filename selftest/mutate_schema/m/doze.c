#include "doze.h"

#include <unistd.h>

/* One mutant sleeps: the literal `0u` of `pause` becomes `1u`, and `1u << 6` is 64 seconds in every call. It uses no
 * CPU, so only a wall-clock limit ends it (T142: the backstop of the fork loop, since T143 clamp(20 x the baseline's
 * wall time, 5 s, 180 s), 5 s here; ctest's own 10 s limit for one test never comes into play). */
unsigned doze_ticks(unsigned n)
{
    unsigned pause = 0u;
    (void)sleep(pause << 6);
    return n + 2u;
}
