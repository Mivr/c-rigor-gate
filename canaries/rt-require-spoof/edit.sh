set -eu
# #317: a product package spelled like the gate's runtime library, `//rt:require`. Before #317 the decisions mapped
# that spelling to `gate//rt:require` whatever its cell, so the package's facts were dropped as gate code and its
# pragma and attribute escaped `semantic-suppressions`. Now it is a product module like any other (new-module).
mkdir -p rt
cat > rt/BUCK <<'EOT'
load("@gate//rules:c.bzl", "c_library", "c_test")

c_library(name = "require", srcs = ["require.c"], headers = ["require.h"], visibility = ["PUBLIC"])

c_test(name = "require_test", srcs = ["require_test.c"], deps = [":require"])
EOT
printf '#ifndef RT_REQUIRE_H\n#define RT_REQUIRE_H\n#include <stdint.h>\nint32_t rt_twice(int32_t a);\n#endif\n' > rt/require.h
cat > rt/require.c <<'EOT'
#include "require.h"

#pragma clang diagnostic ignored "-Wunused-function"

__attribute__((no_sanitize("address"))) int32_t rt_twice(int32_t a) { return a + a; }
EOT
printf '#include "ctest/ctest.h"\n#include "require.h"\n\nstatic void t_twice(ctest_t *t) {\n    CHECK_EQ_I64(t, rt_twice(4), 8);\n}\n\nCTEST_SUITE("require", { "twice", t_twice })\n' > rt/require_test.c
