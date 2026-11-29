#include <stdint.h>
/* The address of handler() is taken and run() calls through a pointer; handler() calls run(). */
typedef int (*step_fn)(int);
int32_t run(step_fn fn, int32_t v)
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
