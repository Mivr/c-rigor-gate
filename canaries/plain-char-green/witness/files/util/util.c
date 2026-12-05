#include <stdlib.h>

#include "core/core.h"
#include "util.h"

int32_t util_sum(const int *values, size_t count) {
    int total = 0;
    for (size_t i = 0; i < count; i++) {
        total = core_add(total, values[i]);
    }
    return total;
}

int *util_make_ramp(size_t count) {
    int *ramp = calloc(count, sizeof *ramp);
    int v = 0;
    for (size_t i = 0; ramp != NULL && i != count; i++) {
        ramp[i] = v;
        v++;
    }
    return ramp;
}

#include <stdint.h>
int32_t util_is_high(const uint8_t *s);
int32_t util_is_high(const uint8_t *s) {
    const uint8_t high = 0x80;
    return s[0] >= high;
}
