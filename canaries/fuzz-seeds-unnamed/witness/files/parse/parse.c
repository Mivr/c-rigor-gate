#include "parse.h"

int32_t parse_run(const uint8_t *data, size_t size)
{
    const uint8_t table[4] = {1, 2, 3, 4};
    const size_t header_size = 5U;
    const size_t tag_at = 4U;
    const unsigned tag_mask = 3U;
    if (size < header_size || data[0] != 'P' || data[1] != 'A') {
        return -1;
    }
    return table[data[tag_at] & tag_mask];
}
