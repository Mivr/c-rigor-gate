set -eu
# T069, round 2 finding 2 of #313: a product package spelled like the gate's checked conversions, `//rt:conv`. Before
# #317 the decisions mapped that spelling to `gate//rt:conv` whatever its cell, so the package's facts were dropped as
# gate code and its pragma and attribute escaped `semantic-suppressions`. Now `cscan.bind_label` writes `gate//rt:conv`
# only for the gate's own cell, and this package is a product module like any other (as rt-require-spoof, new-module).
mkdir -p rt
cat > rt/BUCK <<'EOT'
load("@gate//rules:c.bzl", "c_library", "c_test")

c_library(name = "conv", srcs = ["conv.c"], headers = ["conv.h"], visibility = ["PUBLIC"])

c_test(name = "conv_test", srcs = ["conv_test.c"], deps = [":conv"])
EOT
printf '#ifndef RT_CONV_H\n#define RT_CONV_H\n#include <stdint.h>\nint32_t rt_twice(int32_t a);\n#endif\n' > rt/conv.h
cat > rt/conv.c <<'EOT'
#include "conv.h"

#pragma clang diagnostic ignored "-Wunused-function"

__attribute__((no_sanitize("address"))) int32_t rt_twice(int32_t a) { return a + a; }
EOT
printf '#include "ctest/ctest.h"\n#include "conv.h"\n\nstatic void t_twice(ctest_t *t) {\n    CHECK_EQ_I64(t, rt_twice(4), 8);\n}\n\nCTEST_SUITE("conv", { "twice", t_twice })\n' > rt/conv_test.c
