#include "ctest/ctest.h"
#include "selftest/scratch_mutsch/m/second.h" /* the path the selftest copies this package to */

/* A test of another package: v1 and the schema engine put it in a group of its own (`_test_groups`), after the
 * module's own tests, so it runs in another action that is told what the first group killed. */
static void t_far(ctest_t *t)
{
    CHECK_EQ_I64(t, second_pick(10), 1);
    CHECK_EQ_I64(t, second_far(7), 7);
    CHECK_EQ_I64(t, second_far(99), 99);
    CHECK_EQ_I64(t, second_far(150), 100);
}

CTEST_SUITE("second_far", { "far", t_far })
