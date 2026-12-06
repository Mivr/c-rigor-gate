#include "ctest/ctest.h"
#include "shapes/steps.h"

static int32_t twice(int32_t value) {
    return value + value;
}

static int32_t first_of(int32_t first, ...) {
    return first;
}

static void t_total(ctest_t *t) {
    CHECK_EQ_I64(t, shapes_total(1, 2), 22);
}

static void t_apply(ctest_t *t) {
    CHECK_EQ_I64(t, shapes_apply(twice, 3), 6);
    CHECK_EQ_I64(t, shapes_any(first_of), 4);
}

CTEST_SUITE("shapes", { "total", t_total }, { "apply", t_apply })
