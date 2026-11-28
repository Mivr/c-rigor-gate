#include "ctest/ctest.h"
#include "hang.h"

/* A second test that reaches the same loop: a mutant that spins for ever spins here too. With `confirm = "crashes"`
 * the schema does not run it here after its first limit (T142, "left_to_v1"); with "survivors" it pays the limit again. */
static void t_down_again(ctest_t *t)
{
    CHECK_EQ_I64(t, (long)hang_count_down(7), 0);
}

CTEST_SUITE("hang_again", { "down_again", t_down_again })
