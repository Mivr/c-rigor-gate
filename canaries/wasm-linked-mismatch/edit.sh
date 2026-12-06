set -eu
# #578 item 4: two libraries that only a c_wasm links together. util/left.c declares right_read by hand with const on
# the pointee; util/right.c defines it without. Nothing but //util:web reaches both (the test target is not graded), so
# only the c_wasm's structure record makes them linked, and declaration-type-mismatch reports the declaration.
printf '#include <stdint.h>\n\nint32_t left_get(int32_t *value);\n' > util/left.h
printf '#include <stdint.h>\n\nint32_t right_read(int32_t *value);\n' > util/right.h
printf '#include "left.h"\n\nint32_t right_read(const int32_t *value);\n\nint32_t left_get(int32_t *value) {\n    return *value + 1;\n}\n' > util/left.c
printf '#include "right.h"\n\nint32_t right_read(int32_t *value) {\n    return *value;\n}\n' > util/right.c
cat > util/left_test.c <<'EOF'
#include <stdint.h>

#include "ctest/ctest.h"
#include "left.h"
#include "right.h"

static void t_get(ctest_t *t) {
    int32_t value = 7;
    CHECK_EQ_I64(t, left_get(&value), 8);
    CHECK_EQ_I64(t, right_read(&value), 7);
    value = -3;
    CHECK_EQ_I64(t, left_get(&value), -2);
    CHECK_EQ_I64(t, right_read(&value), -3);
}

CTEST_SUITE("left", { "get", t_get })
EOF
sed -i '1s|load("@gate//rules:c.bzl", "c_library", "c_test")|load("@gate//rules:c.bzl", "c_library", "c_test", "c_wasm")|' util/BUCK
grep -q '"c_wasm")$' util/BUCK
cat >> util/BUCK <<'EOF'

c_library(name = "left", srcs = ["left.c"], headers = ["left.h"], visibility = ["PUBLIC"])

c_library(name = "right", srcs = ["right.c"], headers = ["right.h"], visibility = ["PUBLIC"])

c_test(name = "left_test", srcs = ["left_test.c"], deps = [":left", ":right"])

c_wasm(name = "web", deps = [":left", ":right"], exports = ["left_get", "right_read"])
EOF
