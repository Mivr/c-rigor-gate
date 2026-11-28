#include "ctest/ctest.h"
#include "second.h"

static void t_far_apart(ctest_t *t)
{
    CHECK_EQ_I64(t, second_pick(0), 1);
    CHECK_EQ_I64(t, second_pick(20), 2);
    CHECK_EQ_I64(t, second_far(100), 100);
}

CTEST_SUITE("second_a", { "far_apart", t_far_apart })
