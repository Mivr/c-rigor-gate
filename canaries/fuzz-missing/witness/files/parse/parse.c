#include "parse.h"

int32_t parse_run(const uint8_t *data, size_t size)
{
    const uint8_t table[4] = {1, 2, 3, 4};
    if (size < 5U || data[0] != 'P' || data[1] != 'A') {
        return -1;
    }
    return table[data[4] & 3U];
}
