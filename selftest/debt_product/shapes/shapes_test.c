#include "ctest/ctest.h"
#include "shapes/steps.h"

static int32_t twice(int32_t value) {
    return value + value;
}

static int32_t first_of(int32_t first, ...) {
    return first;
}


static int32_t t_long_sum(void) {
    int32_t total = 0;
    total += 1;
    total += 2;
    total += 3;
    total += 4;
    total += 5;
    total += 6;
    total += 7;
    total += 8;
    total += 9;
    total += 10;
    total += 11;
    total += 12;
    total += 13;
    total += 14;
    total += 15;
    total += 16;
    total += 17;
    total += 18;
    total += 19;
    total += 20;
    total += 21;
    total += 22;
    return total;
}

static void t_total(ctest_t *t) {
    CHECK_EQ_I64(t, shapes_total(1, 2), 22);
    CHECK_EQ_I64(t, t_long_sum(), 253);
}

static void t_apply(ctest_t *t) {
    CHECK_EQ_I64(t, shapes_apply(twice, 3), 6);
    CHECK_EQ_I64(t, shapes_any(first_of), 4);
}

CTEST_SUITE("shapes", { "total", t_total }, { "apply", t_apply })
