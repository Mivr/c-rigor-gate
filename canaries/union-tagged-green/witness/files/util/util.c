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

#include <stdint.h>
enum util_kind { UTIL_FLOAT, UTIL_UINT };
struct util_msg { enum util_kind k; union { float f; uint32_t u; } v; };
int32_t util_msg_get(const struct util_msg *m);
int32_t util_msg_get(const struct util_msg *m) {
    if (m->k == UTIL_UINT) {
        return (int)m->v.u;
    }
    return 0;
}
