set -eu
# #402: the product's top-level directory `product/` is named like the product's own cell, and the pack grades it under
# that name (the default cell `product`). Buck2 hands the compiler `product/product/x.c`; the one path helper takes the
# cell's directory off exactly once, so the findings name `product/x.c`, never `x.c` (stripped twice) nor
# `product/product/x.c` (not stripped). The package is a product module like any other (no policy entry, as new-module)
# whose pragma and attribute `semantic-suppressions` reports at `product/x.c`.
mkdir -p product
cat > product/BUCK <<'EOT'
load("@gate//rules:c.bzl", "c_library", "c_test")

c_library(name = "x", srcs = ["x.c"], headers = ["x.h"], visibility = ["PUBLIC"])

c_test(name = "x_test", srcs = ["x_test.c"], deps = [":x"])
EOT
printf '#ifndef PRODUCT_X_H\n#define PRODUCT_X_H\n#include <stdint.h>\nint32_t named_twice(int32_t a);\n#endif\n' > product/x.h
cat > product/x.c <<'EOT'
#include "x.h"

#pragma clang diagnostic ignored "-Wunused-function"

__attribute__((no_sanitize("address"))) int32_t named_twice(int32_t a) { return a + a; }
EOT
printf '#include "ctest/ctest.h"\n#include "x.h"\n\nstatic void t_twice(ctest_t *t) {\n    CHECK_EQ_I64(t, named_twice(4), 8);\n}\n\nCTEST_SUITE("named", { "twice", t_twice })\n' > product/x_test.c
