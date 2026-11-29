#include "pp.h"

int32_t pong(int32_t n)
{
    return n <= 0 ? 0 : ping(n - 1);
}
