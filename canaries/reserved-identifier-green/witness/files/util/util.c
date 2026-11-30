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

int32_t count_tags(const int *p, int32_t n);
int32_t count_tags(const int *p, int32_t n) {
    int c = 0;
    for (int i = 0; i < n; i++) {
        if (p[i] > 0) {
            c++;
        }
    }
    return c;
}
