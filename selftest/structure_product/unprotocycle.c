#include <stdint.h>
/* A cycle through a pointer of an unprototyped type: it may hold a function of any type. */
int32_t run(int32_t (*fn)(), int32_t v)
{
    return fn(v);
}
static int handler(int v)
{
    return v > 0 ? run(handler, v - 1) : 0;
}

int32_t start(int32_t v)
{
    return handler(v);
}
