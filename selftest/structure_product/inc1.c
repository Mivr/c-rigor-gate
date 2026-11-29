#include <stdint.h>
#include "inc2.c"
int32_t inc_ping(int32_t n)
{
    return n <= 0 ? 0 : inc_pong(n - 1);
}
