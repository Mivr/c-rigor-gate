set -eu
# The green control: the one cast sits in a module the policy names conv_module, behind a helper that returns a
# status; the caller (the module's own test) checks it. No other module casts.
mkdir -p conv
cat > conv/BUCK <<'EOT'
load("@gate//rules:c.bzl", "c_library", "c_test")

c_library(
    name = "conv",
    srcs = ["conv.c"],
    headers = ["conv.h"],
    visibility = ["PUBLIC"],
)

c_test(name = "conv_test", srcs = ["conv_test.c"], deps = [":conv"])
EOT
cat > conv/conv.h <<'EOT'
#ifndef CONV_H
#define CONV_H

#include <stddef.h>
#include <stdint.h>

enum conv_status { CONV_OK, CONV_RANGE };

enum conv_status conv_size_to_u16(size_t value, uint16_t *out);

#endif
EOT
cat > conv/conv.c <<'EOT'
#include "conv.h"

enum conv_status conv_size_to_u16(size_t value, uint16_t *out) {
    if (value > UINT16_MAX) {
        return CONV_RANGE;
    }
    *out = (uint16_t)value;
    return CONV_OK;
}
EOT
cat > conv/conv_test.c <<'EOT'
#include "conv.h"
#include "ctest/ctest.h"

static void t_fits(ctest_t *t) {
    uint16_t n = 0;
    CHECK(t, conv_size_to_u16(5U, &n) == CONV_OK);
    CHECK_EQ_U64(t, n, 5U);
    CHECK(t, conv_size_to_u16(65535U, &n) == CONV_OK);
    CHECK_EQ_U64(t, n, 65535U);
}

static void t_range(ctest_t *t) {
    uint16_t n = 9;
    CHECK(t, conv_size_to_u16(65536U, &n) == CONV_RANGE);
    CHECK_EQ_U64(t, n, 9U);
}

CTEST_SUITE("conv", { "fits", t_fits }, { "range", t_range })
EOT
grep -q conv_size_to_u16 conv/conv.c
