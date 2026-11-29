/* A bare union in a module that may declare unions: it is not a struct member after an enum tag. One untagged-union finding. */
#include <stdint.h>

union bits {
    float f;
    uint32_t u;
};

uint32_t loose_bits(float x)
{
    union bits b = {0};
    b.f = x;
    return b.u;
}
