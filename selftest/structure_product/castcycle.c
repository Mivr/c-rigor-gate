#include <stdint.h>
/* The cycle of fpcycle.c, hidden: hidden() has another type than the pointer run() calls through, and is
   converted to it by casts through an integer (-Wcast-function-type refuses a cast between function types, so the
   conversion goes through unsigned long). The conversion makes the types untrustworthy. */
typedef int (*step_fn)(int);
int32_t run(step_fn fn, int32_t v)
{
    return fn(v);
}

static long hidden(long v)
{
    return v > 0 ? run((step_fn)(unsigned long)hidden, v > 1 ? 1 : 0) : 0;
}

int32_t start(int32_t v)
{
    return hidden(v) > 0 ? 1 : 0;
}
