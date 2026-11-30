#include <stdint.h>
/* Green: every rule at its limit, none over. */
int32_t exact20_entry(int32_t v);
int32_t use_apply(int32_t v);
int32_t exact20(int32_t v)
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
    return v;
}

int32_t four_params(int32_t a, int32_t b, int32_t c, int32_t d)
{
    return a + b + c + d;
}

int32_t nest3(int32_t a, int32_t b, int32_t c)
{
    int r = 0;
    if (a) {
        if (b) {
            if (c) {
                r = 1;
            }
        }
    }
    return r;
}

int32_t decisions10(int32_t v)
{
    int r = 0;
    if (v == 1) { r = 1; }
    if (v == 2) { r = 2; }
    if (v == 3) { r = 3; }
    if (v == 4) { r = 4; }
    if (v == 5) { r = 5; }
    if (v == 6) { r = 6; }
    if (v == 7) { r = 7; }
    if (v == 8) { r = 8; }
    if (v == 9) { r = 9; }
    return r;
}

int32_t statements20(int32_t v)
{
    v+=1;v+=1;v+=1;v+=1;v+=1;v+=1;v+=1;v+=1;v+=1;v+=1;
    v+=1;v+=1;v+=1;v+=1;v+=1;v+=1;v+=1;v+=1;v+=1;
    return v;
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

int32_t exact20_entry(int32_t v)
{
    return exact20(v);
}
