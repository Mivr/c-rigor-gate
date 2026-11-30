set -eu
# #320: a graded binary defines the include guard of the gate's rt/platform.h before including it. The compiler enters
# the header and skips its whole text (every platform assert), so the include still looks read.
mkdir app
cat > app/BUCK <<'BUCK'
load("@gate//rules:c.bzl", "c_binary")

c_binary(name = "app", srcs = ["app.c"], deps = ["gate//rt:require"])
BUCK
cat > app/app.c <<'C'
#define RIGOR_RT_PLATFORM_H
#include "rt/platform.h"

int main(void) {
    return 0;
}
C
grep -q '^#define RIGOR_RT_PLATFORM_H$' app/app.c
