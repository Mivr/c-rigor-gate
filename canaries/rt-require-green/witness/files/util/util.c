#include <stdlib.h>

#include "core/core.h"
#include "rt/require.h"
#include "util.h"

int32_t util_sum(const int *values, size_t count) {
    rigor_require(count < 65536u);
    int total = 0;
    for (size_t i = 0; i < count; i++) {
        total = core_add(total, values[i]);
    }
    return total;
}

int *util_make_ramp(size_t count) {
    int *ramp = calloc(count, sizeof *ramp);
    if (ramp == NULL) {
        return NULL;
    }
    int v = 0;
    for (size_t i = 0; i != count; i++) {
        ramp[i] = v;
        v++;
    }
    return ramp;
}
