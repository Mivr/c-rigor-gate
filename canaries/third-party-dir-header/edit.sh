set -eu
# #412: the same package as `external-dir-header`, under a top-level directory `third_party/`. Whatever the product's
# layout says, `third_party/**` never enters a grading tree (`product_layout.ALWAYS_EXCLUDED`; the gate's libraries come
# from gate//third_party), so its header can never be read as another tree's: `buckfiles` reports `ignored-code` and the
# gates that need the layout to pass do not run.
mkdir -p third_party/lib
cat > third_party/lib/BUCK <<'EOT'
load("@gate//rules:c.bzl", "c_library", "c_test")

c_library(name = "lib", srcs = ["lib.c"], headers = ["lib.h", "lib_sum.h"], visibility = ["PUBLIC"])

c_test(name = "lib_test", srcs = ["lib_test.c"], deps = [":lib"])
EOT
printf '#ifndef THIRD_PARTY_LIB_H\n#define THIRD_PARTY_LIB_H\n#include <stdint.h>\nint32_t lib_scale(int32_t a);\n#endif\n' > third_party/lib/lib.h
printf '#ifndef THIRD_PARTY_LIB_SUM_H\n#define THIRD_PARTY_LIB_SUM_H\n#include <stdint.h>\nstatic inline int32_t lib_sum(int32_t a, int32_t b) { return a + b; }\n#endif\n' > third_party/lib/lib_sum.h
cat > third_party/lib/lib.c <<'EOT'
#include "lib.h"
#include "lib_sum.h"

int32_t lib_scale(int32_t a)
{
    if (a < 0) {
        return -1;
    }
    return lib_sum(a, a);
}
EOT
cat > third_party/lib/lib_test.c <<'EOT'
#include "ctest/ctest.h"
#include "lib.h"

static void t_scale(ctest_t *t)
{
    CHECK_EQ_I64(t, lib_scale(-1), -1);
    CHECK_EQ_I64(t, lib_scale(0), 0);
    CHECK_EQ_I64(t, lib_scale(3), 6);
}

CTEST_SUITE("tplib", { "scale", t_scale })
EOT
