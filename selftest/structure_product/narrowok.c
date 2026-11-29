/* What the rule allows anywhere: an integer constant that fits its target, widening casts. No finding. */
#include <stddef.h>
#include <stdint.h>

uint8_t narrow_ok(uint8_t v)
{
    uint8_t k = (uint8_t)200;
    size_t wide = (size_t)v;
    return (uint8_t)(wide > 0U ? k : 0);
}
