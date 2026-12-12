#include "ctest/ctest.h"
#include "selftest/scratch_sanmodes/@PKG@/probe.h"

/* The probe is in a dependency: `real_stack` leaves its compilation alone, so in release its locals are zeroed. */
static void t_left_behind(ctest_t *t) {
    CHECK(t, probe_left_behind() >= 16);
}

CTEST_SUITE("probe_lib", { "left_behind", t_left_behind })
