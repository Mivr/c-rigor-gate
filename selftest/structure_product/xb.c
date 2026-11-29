#include "xa.h"

int32_t xb_fn(int32_t n)
{
    return n <= 0 ? 0 : xa_fn(n - 1);
}
