set -eu
# The green control (T069): a new L3 library converts a size_t to a uint16_t only through the gate's checked helper
# (`gate//rt:conv`, rt/conv.h) and checks its status; its tests pin both outcomes. The cast inside the helper is the
# gate's (read from the gate's own tree), so no unchecked-narrowing-cast; nothing in the policy names the module.
mkdir -p wire
cat > wire/BUCK <<'EOT'
load("@gate//rules:c.bzl", "c_library", "c_test")

c_library(
    name = "wire",
    srcs = ["wire.c"],
    headers = ["wire.h"],
    deps = ["gate//rt:conv"],
    visibility = ["PUBLIC"],
)

c_test(name = "wire_test", srcs = ["wire_test.c"], deps = [":wire"])
EOT
cat > wire/wire.h <<'EOT'
#ifndef WIRE_H
#define WIRE_H

#include <stddef.h>
#include <stdint.h>

/* `len` as a 16-bit length field, or `fallback` when it does not fit. */
uint16_t wire_len16(size_t len, uint16_t fallback);

#endif
EOT
cat > wire/wire.c <<'EOT'
#include "wire.h"

#include "rt/conv.h"

uint16_t wire_len16(size_t len, uint16_t fallback) {
    uint16_t n = fallback;
    if (conv_size_to_u16(len, &n) != CONV_OK) {
        return fallback;
    }
    return n;
}
EOT
cat > wire/wire_test.c <<'EOT'
#include "wire.h"
#include "ctest/ctest.h"

static void t_fits(ctest_t *t) {
    CHECK_EQ_U64(t, wire_len16(5U, 9U), 5U);
    CHECK_EQ_U64(t, wire_len16(0U, 9U), 0U);
    CHECK_EQ_U64(t, wire_len16(65535U, 9U), 65535U);
}

static void t_too_long(ctest_t *t) {
    CHECK_EQ_U64(t, wire_len16(65536U, 9U), 9U);
    CHECK_EQ_U64(t, wire_len16((size_t)-1, 77U), 77U);
}

CTEST_SUITE("wire", { "fits", t_fits }, { "too_long", t_too_long })
EOT
grep -q 'conv_size_to_u16(len, &n) != CONV_OK' wire/wire.c
