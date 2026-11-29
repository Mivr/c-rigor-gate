set -eu
# The green control of the enum decoder (T069): a byte read from input becomes an `enum cmd` only through the decoder
# `c_enum` generates (gate/rigor_lib/enum2c.py: one switch, unknown values rejected), never `(enum cmd)byte`; the test
# decodes every known value and rejects unknown ones. The generated code has no cast.
mkdir -p cmd
cat > cmd/BUCK <<'EOT'
load("@gate//rules:c.bzl", "c_enum", "c_test")

c_enum(
    name = "cmd",
    symbol = "cmd",
    values = {"CMD_PING": 1, "CMD_PONG": 2, "CMD_RESET": 7},
    visibility = ["PUBLIC"],
)

c_test(name = "cmd_test", srcs = ["cmd_test.c"], deps = [":cmd"])
EOT
cat > cmd/cmd_test.c <<'EOT'
#include <stdbool.h>
#include <stdint.h>

#include "cmd/cmd.h"
#include "ctest/ctest.h"

static void t_known(ctest_t *t) {
    enum cmd c = CMD_RESET;
    const uint8_t ping = 1U;
    CHECK(t, cmd_decode(ping, &c));
    CHECK(t, c == CMD_PING);
    CHECK(t, cmd_decode(2U, &c));
    CHECK(t, c == CMD_PONG);
    CHECK(t, cmd_decode(7U, &c));
    CHECK(t, c == CMD_RESET);
}

static void t_unknown(ctest_t *t) {
    enum cmd c = CMD_PONG;
    CHECK(t, !cmd_decode(0U, &c));
    CHECK(t, !cmd_decode(3U, &c));
    CHECK(t, !cmd_decode(255U, &c));
    CHECK(t, !cmd_decode(UINT32_MAX, &c));
    CHECK(t, c == CMD_PONG);
}

CTEST_SUITE("cmd", { "known", t_known }, { "unknown", t_unknown })
EOT
grep -q 'c_enum(' cmd/BUCK
