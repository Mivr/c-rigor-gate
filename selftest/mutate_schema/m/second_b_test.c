#include "ctest/ctest.h"
#include "second.h"

static void t_boundary(ctest_t *t)
{
    CHECK_EQ_I64(t, second_pick(10), 1);
}

CTEST_SUITE("second_b", { "boundary", t_boundary })
