/* A silent truncation by explicit cast (NUM-04): a size_t cast to uint16_t. One unchecked-narrowing-cast finding. */
#include <stddef.h>
#include <stdint.h>

uint16_t narrow_len(size_t len)
{
    uint16_t n = (uint16_t)len;
    return n;
}
