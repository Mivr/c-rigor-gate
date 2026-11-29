#include <stdint.h>
/* A function pointer through void *: refused by -Wpedantic -Werror, so it never reaches the gate. */
typedef int (*step_fn)(int);
int32_t run(void *fn, int32_t v)
{
    return ((step_fn)fn)(v);
}

static int handler(int v)
{
    return v > 0 ? run((void *)handler, v - 1) : 0;
}

int32_t start(int32_t v)
{
    return handler(v);
}
