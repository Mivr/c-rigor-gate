#ifndef WRAPIMPL_H
#define WRAPIMPL_H

#include <stdint.h>

static int wrap_twice(int v)
{
    return v * 2;
}

int32_t wrap_sum(int32_t a, int32_t b)
{
    return wrap_twice(a) + b;
}

#endif
