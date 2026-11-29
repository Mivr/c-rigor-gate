#include <stdint.h>
/* Green: every rule at its limit, none over. */
int32_t exact50_entry(int32_t v);
int32_t use_apply(int32_t v);
int32_t exact50(int32_t v)
{
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    v += 1;
    return v;
}

int32_t six_params(int32_t a, int32_t b, int32_t c, int32_t d, int32_t e, int32_t f)
{
    return a + b + c + d + e + f;
}

int32_t nest4(int32_t a, int32_t b, int32_t c, int32_t d)
{
    int r = 0;
    if (a) {
        if (b) {
            if (c) {
                if (d) {
                    r = 1;
                }
            }
        }
    }
    return r;
}

/* An indirect call, and the address of a function of this module: twice() cannot reach apply(). */
static int apply(int (*fn)(int), int v)
{
    return fn(v);
}

static int twice(int x)
{
    return x * 2;
}

int32_t use_apply(int32_t v)
{
    return apply(twice, v);
}

int32_t exact50_entry(int32_t v)
{
    return exact50(v);
}
