set -eu
cat > util/util.c <<'C'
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
    if (ramp == NULL) {
        goto cleanup;
    }
    for (size_t i = 0; i != count; i++) {
        ramp[i] = v;
        v++;
    }
cleanup:
    return ramp;
}
C
