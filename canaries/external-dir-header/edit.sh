set -eu
# #412: a product package under a top-level directory `external/`. Its source includes a header next to it by a relative
# path, so the compiler names it `product/external/lib/lib_sum.h` and the generator `external/lib/lib_sum.h` (the path
# helper takes the cell's directory off, #402). The function that header defines is the product's code, which no mutant
# reaches: `unmutated-function`, as for the same header in any other directory. A directory name never makes a header
# another tree's; only the cell of the output tree that holds it does.
mkdir -p external/lib
cat > external/lib/BUCK <<'EOT'
load("@gate//rules:c.bzl", "c_library", "c_test")

c_library(name = "lib", srcs = ["lib.c"], headers = ["lib.h", "lib_sum.h"], visibility = ["PUBLIC"])

c_test(name = "lib_test", srcs = ["lib_test.c"], deps = [":lib"])
EOT
printf '#ifndef EXTERNAL_LIB_H\n#define EXTERNAL_LIB_H\n#include <stdint.h>\nint32_t lib_scale(int32_t a);\n#endif\n' > external/lib/lib.h
printf '#ifndef EXTERNAL_LIB_SUM_H\n#define EXTERNAL_LIB_SUM_H\n#include <stdint.h>\nstatic inline int32_t lib_sum(int32_t a, int32_t b) { return a + b; }\n#endif\n' > external/lib/lib_sum.h
cat > external/lib/lib.c <<'EOT'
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
cat > external/lib/lib_test.c <<'EOT'
#include "ctest/ctest.h"
#include "lib.h"

static void t_scale(ctest_t *t)
{
    CHECK_EQ_I64(t, lib_scale(-7), -1);
    CHECK_EQ_I64(t, lib_scale(-1), -1);
    CHECK_EQ_I64(t, lib_scale(0), 0);
    CHECK_EQ_I64(t, lib_scale(3), 6);
}

CTEST_SUITE("extlib", { "scale", t_scale })
EOT
