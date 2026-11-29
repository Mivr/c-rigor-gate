/* Type punning through a union in a module the policy does not list under allow_unions. One union-not-allowed finding. */
#include <stdint.h>

union bits {
    float f;
    uint32_t u;
};

uint32_t bits_of(float x)
{
    union bits b = {0};
    b.f = x;
    return b.u;
}
