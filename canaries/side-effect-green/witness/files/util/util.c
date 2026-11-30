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

static int util_next(const int *p) {
    return *p;
}
int32_t util_first(const int *p);
int32_t util_first(const int *p) {
    int n = util_next(p);
    if (n > 0) {
        n++;
    }
    return n;
}
