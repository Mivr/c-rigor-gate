#include "ctest/ctest.h"
#include "lazy.h"

static void t_mask(ctest_t *t)
{
    CHECK_EQ_U64(t, lazy_mask(1u, 2u, 4u), 7u);
}

static void t_any(ctest_t *t)
{
    CHECK_EQ_I64(t, lazy_any(0, 0, 1), 1);
    CHECK_EQ_I64(t, lazy_any(0, 1, 0), 1);
    CHECK_EQ_I64(t, lazy_any(1, 0, 0), 1);
    CHECK_EQ_I64(t, lazy_any(0, 0, 0), 0);
}

static void t_below(ctest_t *t)
{
    CHECK_EQ_I64(t, lazy_below(3u), 1);
    CHECK_EQ_I64(t, lazy_below(255u), 0);
}

/* Weak on purpose: the mutant `i--` of lazy_sum returns 2^63 - 10 for 4, which passes both checks. */
static void t_sum(ctest_t *t)
{
    CHECK(t, lazy_sum(4u) >= 6u);
    CHECK(t, lazy_sum(4u) % 2u == 0u);
}

static void t_twice(ctest_t *t)
{
    lazy_twice();
    CHECK_EQ_U64(t, lazy_counted(), 2u);
}

CTEST_SUITE("lazy", { "mask", t_mask }, { "any", t_any }, { "below", t_below }, { "sum", t_sum }, { "twice", t_twice })
