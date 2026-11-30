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

struct util_ctx { int32_t n; };
static int util_ctx_cb(void *ctx) {
    struct util_ctx *c = ctx;
    return c->n;
}
int32_t util_ctx_get(int32_t n);
int32_t util_ctx_get(int32_t n) {
    struct util_ctx c = { n };
    void *p = (void *)&c;
    unsigned char *bytes = (unsigned char *)&c;
    return util_ctx_cb(p) + bytes[0];
}
