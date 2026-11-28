#include "ctest/ctest.h"
#include "doze.h"

/* About a fifth of a CPU-second in every run, the unmutated one included: the CPU limit of a mutant (20 x the
 * unmutated run) is then far above what a sleeping mutant's test runner uses while it waits, so the sleeping mutant
 * is ended by the wall-clock backstop and by nothing else. */
static void t_busy(ctest_t *t)
{
    volatile unsigned long spins = 0;
    while (spins < 100000000UL) {
        spins += 1;
    }
    CHECK(t, spins != 0);
}

static void t_one(ctest_t *t)
{
    CHECK_EQ_U64(t, doze_ticks(1u), 3u);
}

static void t_two(ctest_t *t)
{
    CHECK_EQ_U64(t, doze_ticks(2u), 4u);
}

static void t_three(ctest_t *t)
{
    CHECK_EQ_U64(t, doze_ticks(3u), 5u);
}

static void t_four(ctest_t *t)
{
    CHECK_EQ_U64(t, doze_ticks(4u), 6u);
}

CTEST_SUITE("doze", { "busy", t_busy }, { "one", t_one }, { "two", t_two }, { "three", t_three }, { "four", t_four })
