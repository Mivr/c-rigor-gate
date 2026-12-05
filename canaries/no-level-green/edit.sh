set -eu
# #31 green control: a new module that conforms to the one table of limits, has an exports list, a test of its own
# package that kills every mutant, and no `level` key anywhere in the policy.
mkdir -p calc
cat > calc/BUCK <<'EOT'
load("@gate//rules:c.bzl", "c_library", "c_test")

c_library(name = "calc", srcs = ["calc.c"], headers = ["calc.h"], visibility = ["PUBLIC"])

c_test(name = "calc_test", srcs = ["calc_test.c"], deps = [":calc"])
EOT
cat > calc/calc.h <<'EOT'
#ifndef CALC_H
#define CALC_H

#include <stddef.h>
#include <stdint.h>

int32_t calc_score(const int32_t *values, size_t count, int32_t low, int32_t high);

#endif
EOT
cat > calc/calc.c <<'EOT'
#include "calc.h"

int32_t calc_score(const int32_t *values, size_t count, int32_t low, int32_t high)
{
    const int32_t inside = 2;
    const int32_t outside = 5;
    int32_t score = 0;
    for (size_t i = 0; i < count; i++) {
        if (values[i] >= low) {
            if (values[i] <= high) {
                score += inside;
            } else {
                score += outside;
            }
        } else {
            score -= 1;
        }
    }
    return score;
}
EOT
cat > calc/calc_test.c <<'EOT'
#include "calc.h"
#include "ctest/ctest.h"

static void t_bounds(ctest_t *t)
{
    const int32_t values[5] = {3, 2, 9, 10, 100};
    CHECK_EQ_I64(t, calc_score(values, 4U, 3, 9), 8);
    CHECK_EQ_I64(t, calc_score(values, 5U, 3, 9), 13);
    CHECK_EQ_I64(t, calc_score(values, 1U, 3, 9), 2);
}

static void t_below(ctest_t *t)
{
    const int32_t values[2] = {1, 1};
    CHECK_EQ_I64(t, calc_score(values + 1, 1U, 2, 5), -1);
}

CTEST_SUITE("calc", { "below", t_below }, { "bounds", t_bounds })
EOT
