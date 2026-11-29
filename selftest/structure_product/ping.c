#include "pp.h"

int32_t ping(int32_t n)
{
    return n <= 0 ? 0 : pong(n - 1);
}
