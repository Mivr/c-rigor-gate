set -eu
# #325: a graded binary renames `size_t` before it includes the gate's rt/platform.h. The asserts on `size_t` then test
# `uintptr_t`, the header compiles, and the toolchain's own text no longer names `size_t` at all.
mkdir app
cat > app/BUCK <<'BUCK'
load("@gate//rules:c.bzl", "c_binary")

c_binary(name = "app", srcs = ["app.c"], deps = ["gate//rt:require"])
BUCK
cat > app/app.c <<'C'
#include <stdint.h>

#define size_t uintptr_t
#include "rt/platform.h"

int main(void) {
    return 0;
}
C
grep -q '^#define size_t uintptr_t$' app/app.c
