/* T069 green: the narrowing goes through the gate's checked helper, whose cast is the gate's. No finding. */
#include <stddef.h>
#include <stdint.h>

#include "rt/conv.h"

uint16_t narrow_conv(size_t len)
{
    uint16_t n = 0;
    if (conv_size_to_u16(len, &n) != CONV_OK) {
        return 0;
    }
    return n;
}
