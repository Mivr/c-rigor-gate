#include "tpm.h"

int32_t tpm_over(int32_t x)
{
    const int32_t limit = 100;
    return x > limit;
}

int32_t tpm_double(int32_t x)
{
    return x + x;
}
