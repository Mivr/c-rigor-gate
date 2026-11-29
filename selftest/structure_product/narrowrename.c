/* T069 impossible: a product macro renames a type the checked helpers use. With `uint16_t` standing for `uint8_t`,
 * conv_size_to_u16 would check against UINT16_MAX and truncate to 8 bits, and its cast is the gate's, not the product's.
 * rt/conv.h refuses it with an #error, so the real build fails before any fact exists. */
#include <stddef.h>
#include <stdint.h>

#define uint16_t uint8_t
#include "rt/conv.h"

uint16_t narrow_rename(size_t len)
{
    uint16_t n = 0;
    if (conv_size_to_u16(len, &n) != CONV_OK) {
        return 0;
    }
    return n;
}
