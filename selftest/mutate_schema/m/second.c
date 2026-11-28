#include "second.h"

/* The stop rule (T142). `x > 10` -> `x >= 10` passes second_a_test (which never asks at the boundary), fails a check
 * in second_b_test and would fail one in second_c_test and in far:second_far_test: after the kill in b, c is not run in
 * the same action, and the far test (another group, so another action) is not run either. */
int second_pick(int x)
{
    return x > 10 ? 2 : 1;
}

/* Only the far test calls this with a value that tells the mutants apart: its kills happen in the second group. */
int second_far(int x)
{
    return x < 100 ? x : 100;
}
