#include "ctest/ctest.h"
#include "second.h"

static void t_both_sides(ctest_t *t)
{
    CHECK_EQ_I64(t, second_pick(10), 1);
    CHECK_EQ_I64(t, second_pick(11), 2);
}

CTEST_SUITE("second_c", { "both_sides", t_both_sides })
