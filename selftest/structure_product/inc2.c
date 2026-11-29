#include <stdint.h>
int32_t inc_ping(int32_t n);
int32_t inc_pong(int32_t n)
{
    return n <= 0 ? 0 : inc_ping(n - 1);
}
